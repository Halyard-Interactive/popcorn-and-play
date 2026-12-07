"""Remote access: watch away from home through a tunnel to this PC.

  tailscale   Tailscale Funnel gives this PC a fixed https://<pc>.<tailnet>.ts.net
              address. Needs Tailscale installed and signed in, with Funnel
              allowed for the tailnet (one click in Tailscale's admin page).
  cf_quick    A Cloudflare quick tunnel: no account, but a new random
              https://<words>.trycloudflare.com address every time it starts.
  cf_token    Your own Cloudflare tunnel (a token from the Cloudflare
              dashboard) with a fixed address you choose.

The 3DS learns the address from /health while it is at home, and switches to
it by itself when the home address doesn't answer. Everything except /health,
/pair and the app download needs the 3DS's pairing token, so the server is
not open to strangers.
"""

from __future__ import annotations

import json
import re
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

from . import beacon, db
from .config import settings

KINDS = ("off", "tailscale", "cf_quick", "cf_token")
RETRY_FIRST, RETRY_MAX = 120, 3600  # seconds: after a failure, try again after 2 min, then 4, 8 ... at most an hour
NO_WINDOW = subprocess.CREATE_NO_WINDOW if sys.platform == "win32" else 0


def _find(name: str, extra: list[Path]) -> str | None:
    found = shutil.which(name)
    if found:
        return found
    for p in extra:
        if p.exists():
            return str(p)
    return None


def tailscale_exe() -> str | None:
    return _find("tailscale", [Path(r"C:\Program Files\Tailscale\tailscale.exe")])


def _tailscale_signed_in() -> bool:
    exe = tailscale_exe()
    if not exe:
        return False
    try:
        st = subprocess.run([exe, "status", "--json"], capture_output=True, text=True, timeout=20,
                            creationflags=NO_WINDOW)  # fmt: skip
        return json.loads(st.stdout or "{}").get("BackendState") == "Running"
    except (OSError, ValueError, subprocess.TimeoutExpired):
        return False


def _cloudflared_alive(pid: int) -> bool:
    """Is process `pid` still running, and is it cloudflared (never act on some other process)?"""
    if pid <= 0:
        return False
    try:
        out = subprocess.run(["tasklist", "/FI", f"PID eq {pid}", "/FO", "CSV", "/NH"], capture_output=True, text=True,
                             timeout=10, creationflags=NO_WINDOW)  # fmt: skip
    except (OSError, subprocess.TimeoutExpired):
        return False
    return "cloudflared" in (out.stdout or "").lower()


def _quick_tunnel_pids(port: int) -> list[int]:
    """cloudflared processes running a quick tunnel to this server's port (a server from before 0.12.1
    didn't record its tunnel's pid, and its tunnel can outlive it)."""
    if sys.platform != "win32":
        return []
    ps = ("Get-CimInstance Win32_Process -Filter \"Name='cloudflared.exe'\" | "
          "ForEach-Object { \"$($_.ProcessId)`t$($_.CommandLine)\" }")  # fmt: skip
    try:
        out = subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-Command", ps], capture_output=True,
                             text=True, timeout=30, creationflags=NO_WINDOW)  # fmt: skip
    except (OSError, subprocess.TimeoutExpired):
        return []
    pids = []
    for line in (out.stdout or "").splitlines():
        pid, _, cmd = line.partition("\t")
        if pid.strip().isdigit() and re.search(rf"--url\s+http://(localhost|127\.0\.0\.1):{port}(\s|$)", cmd):
            pids.append(int(pid))
    return pids


def _answers(url: str) -> bool:
    """Does the tunnel at `url` reach this server?"""
    import urllib.request

    try:
        with urllib.request.urlopen(f"{url}/health", timeout=10) as r:
            return b'"ctrtube"' in r.read(200)  # (any version)
    except Exception:  # noqa: BLE001 - any failure: no
        return False


def _still_answers(url: str, tries: int = 8, pause: float = 4) -> bool:
    """The same, asked for half a minute before giving up. A new tunnel means a new address, and a 3DS that's
    away from home only knows the old one: one slow or lost answer isn't a reason to make it look again."""
    for i in range(tries):
        if _answers(url):
            return True
        if i + 1 < tries:
            time.sleep(pause)
    return False


def cloudflared_exe() -> str | None:
    return _find("cloudflared", [settings.data_dir / "tools" / "cloudflared.exe",
                                 Path(r"C:\Program Files (x86)\cloudflared\cloudflared.exe")])  # fmt: skip


class Remote:
    def __init__(self) -> None:
        self.kind = "off"
        self.state = "off"  # off | starting | on | error
        self.url = ""
        self.error = ""
        self.step = ""  # what the one-click setup is doing, for the dashboard
        self._proc: subprocess.Popen | None = None
        self._lock = threading.Lock()
        self._retry: threading.Timer | None = None
        self._wait = RETRY_FIRST
        self._gen = 0  # bumps on every (re)start: a stale watcher or retry does nothing
        self._pid = 0  # a quick tunnel running on its own (outlives the server)

    # -- settings, kept in the database ----------------------------------------------------------

    def saved(self) -> dict:
        return {
            "kind": db.kv_get("remote_kind", "off") or "off",
            "cf_token": db.kv_get("remote_cf_token", "") or "",
            "cf_host": db.kv_get("remote_cf_host", "") or "",
        }

    def status(self) -> dict:
        return {"kind": self.kind, "state": self.state, "url": self.url, "error": self.error, "step": self.step,
                "tailscale": bool(tailscale_exe()), "cloudflared": bool(cloudflared_exe()),
                **{k: v for k, v in self.saved().items() if k != "cf_token"},
                "has_token": bool(self.saved()["cf_token"])}  # fmt: skip

    def configure(self, kind: str, cf_token: str | None = None, cf_host: str | None = None) -> dict:
        if kind not in KINDS:
            raise ValueError("unknown kind")
        db.kv_set("remote_kind", kind)
        if cf_token is not None:
            db.kv_set("remote_cf_token", cf_token.strip())
        if cf_host is not None:
            host = cf_host.strip().removeprefix("https://").removeprefix("http://").strip("/")
            db.kv_set("remote_cf_host", host)
        self.apply()
        return self.status()

    # -- one click --------------------------------------------------------------------------------

    def quick(self) -> dict:
        """Turn remote access on with no questions: Tailscale Funnel if Tailscale is signed in on
        this PC (a fixed address), else a Cloudflare quick tunnel (cloudflared is fetched if needed)."""
        if self.state != "starting":
            self.state, self.error, self.step = "starting", "", "Checking this PC"
            threading.Thread(target=self._quick, daemon=True).start()
        return self.status()

    def _quick(self) -> None:
        try:
            if _tailscale_signed_in():
                self.step = "Turning on Tailscale Funnel"
                db.kv_set("remote_kind", "tailscale")
                self._apply()
                if self.state == "on":
                    return
                print(f"[remote] Tailscale Funnel didn't start ({self.error}); using Cloudflare", flush=True)
            if not cloudflared_exe():
                self.step = "Getting cloudflared from Cloudflare's GitHub page"
                from . import installer

                installer.progress["cloudflared"] = {"state": "running", "done": 0, "total": 0, "error": ""}
                installer._install("cloudflared")
                if installer.progress["cloudflared"]["state"] != "done":
                    raise RuntimeError("Couldn't download cloudflared: " + installer.progress["cloudflared"]["error"])
            self.step = "Starting the Cloudflare tunnel"
            db.kv_set("remote_kind", "cf_quick")
            self._apply()
        except Exception as e:  # noqa: BLE001 - shown on the dashboard
            self.state, self.error = "error", str(e)
        finally:
            self.step = ""

    # -- running -------------------------------------------------------------------------------------

    def apply(self) -> None:
        """Start whatever is saved (called at start-up and after a change)."""
        threading.Thread(target=self._apply, daemon=True).start()

    def _apply(self) -> None:
        with self._lock:
            self._gen += 1
            gen = self._gen
            if self._retry:
                self._retry.cancel()
                self._retry = None
            self._stop_locked()
            cfg = self.saved()
            self.kind = cfg["kind"]
            self.url = ""
            self.error = ""
            if self.kind == "off":
                self.state = "off"
                return
            self.state = "starting"
            try:
                if self.kind == "tailscale":
                    self._start_tailscale()
                elif self.kind == "cf_quick":
                    self._start_quick()
                else:
                    if not cfg["cf_token"]:
                        raise RuntimeError("Paste the tunnel token from the Cloudflare dashboard first")
                    self._start_cloudflared(["tunnel", "--no-autoupdate", "run", "--token", cfg["cf_token"]])
                    self.url = f"https://{cfg['cf_host']}" if cfg["cf_host"] else ""
                    if not self.url:
                        self.error = "Enter the address you gave the tunnel in Cloudflare"
                if self.url:
                    self.state = "on"
                    self._wait = RETRY_FIRST
                    db.kv_set("remote_url", self.url)
                    beacon.publish(self.url)  # a 3DS away from home finds the new address there
                    if self._proc:
                        threading.Thread(target=self._watch, args=(self._proc, gen), daemon=True).start()
                    elif self._pid:
                        threading.Thread(target=self._watch_pid, args=(self._pid, gen), daemon=True).start()
            except Exception as e:  # noqa: BLE001 - shown to the user as is
                self.state = "error"
                self.error = str(e)
                print(f"[remote] {self.kind}: {e}", flush=True)
                self._schedule_retry_locked(gen)

    def _schedule_retry_locked(self, gen: int) -> None:
        """Try again later, waiting longer each time (Cloudflare turns quick tunnels away for a while
        when asked too often)."""
        if self.kind == "off":
            return
        wait = self._wait
        self._wait = min(RETRY_MAX, self._wait * 2)
        self.error = f"{self.error} (trying again in {max(1, wait // 60)} min)"
        print(f"[remote] trying again in {wait // 60} min", flush=True)

        def again() -> None:
            if gen == self._gen:
                self._apply()

        self._retry = threading.Timer(wait, again)
        self._retry.daemon = True
        self._retry.start()

    def _start_quick(self) -> None:
        """A quick tunnel that keeps running when the server restarts: reuse the one already running if it
        still reaches this server, else start one on its own (not a child that dies with the server)."""
        pid = int(db.kv_get("remote_pid", "0") or 0)
        url = db.kv_get("remote_url", "") or ""
        if url.endswith(".trycloudflare.com") and _cloudflared_alive(pid) and _still_answers(url):
            self.url, self._pid = url, pid
            print(f"[remote] the tunnel from before is still up ({url})", flush=True)
            return
        if url.endswith(".trycloudflare.com") and not _cloudflared_alive(pid):
            found = _quick_tunnel_pids(settings.port)
            if len(found) == 1 and _still_answers(url):  # one left by an older server, still reaching us: keep it
                self.url, self._pid = url, found[0]
                db.kv_set("remote_pid", str(found[0]))
                print(f"[remote] took over the running tunnel ({url})", flush=True)
                return
        if _cloudflared_alive(pid):  # ours, but no longer reaching us: replace it
            subprocess.run(["taskkill", "/PID", str(pid), "/F"], capture_output=True, timeout=10, creationflags=NO_WINDOW)
        exe = cloudflared_exe()
        if not exe:
            raise RuntimeError("cloudflared isn't installed. Use 'Get cloudflared' on this page")
        log_path = settings.logs_dir / "cloudflared.log"
        log_path.parent.mkdir(parents=True, exist_ok=True)
        args = [exe, "tunnel", "--no-autoupdate", "--url", f"http://localhost:{settings.port}"]
        flags = 0
        if sys.platform == "win32":  # its own process: no console, own group, outside the server's job
            flags = subprocess.DETACHED_PROCESS | subprocess.CREATE_NEW_PROCESS_GROUP
        with open(log_path, "w", encoding="utf-8", errors="replace") as log:
            try:
                proc = subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=log,
                                        creationflags=flags | getattr(subprocess, "CREATE_BREAKAWAY_FROM_JOB", 0))  # fmt: skip
            except OSError:  # the job doesn't allow leaving it: the tunnel then ends with the server
                proc = subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=log,
                                        creationflags=flags)  # fmt: skip
        db.kv_set("remote_pid", str(proc.pid))
        deadline = time.time() + 45
        while time.time() < deadline:
            time.sleep(0.4)
            text = log_path.read_text(encoding="utf-8", errors="replace")
            m = re.search(r"https://[\w-]+\.trycloudflare\.com", text)
            if m:
                self.url, self._pid = m.group(0), proc.pid
                return
            if proc.poll() is not None:
                busy = "429" in text or "Tunnelstore" in text
                raise RuntimeError("Cloudflare is turning new tunnels away for a while" if busy
                                   else "cloudflared stopped. Is this PC online?")
        proc.kill()
        raise RuntimeError("Cloudflare didn't give an address in time")

    def _watch_pid(self, pid: int, gen: int) -> None:
        """Like _watch, for a tunnel running on its own (checked every 20 s)."""
        while gen == self._gen and _cloudflared_alive(pid):
            time.sleep(20)
        if gen != self._gen or self.kind == "off":
            return
        print("[remote] the tunnel stopped; starting it again", flush=True)
        with self._lock:
            if gen != self._gen:
                return
            self.state, self.error, self.url = "error", "The tunnel stopped", ""
            db.kv_set("remote_pid", "0")
            self._schedule_retry_locked(gen)

    def _watch(self, proc: subprocess.Popen, gen: int) -> None:
        """A tunnel that stops (the network dropped, Cloudflare restarted it) is started again."""
        proc.wait()
        if gen != self._gen or self.kind == "off":
            return
        print("[remote] the tunnel stopped; starting it again", flush=True)
        with self._lock:
            if gen != self._gen:
                return
            self.state, self.error, self.url = "error", "The tunnel stopped", ""
            self._schedule_retry_locked(gen)

    def _start_tailscale(self) -> None:
        exe = tailscale_exe()
        if not exe:
            raise RuntimeError("Tailscale isn't installed. Get it from tailscale.com/download, sign in, then try again")
        out = subprocess.run([exe, "funnel", "--bg", "--yes", str(settings.port)], capture_output=True, text=True,
                             timeout=60, creationflags=NO_WINDOW)  # fmt: skip
        text = (out.stdout or "") + (out.stderr or "")
        if out.returncode != 0:
            m = re.search(r"https://login\.tailscale\.com/\S+", text)
            if m:
                raise RuntimeError(f"Allow Funnel for your tailnet first: {m.group(0)}")
            raise RuntimeError(text.strip().splitlines()[-1] if text.strip() else "tailscale funnel failed")
        m = re.search(r"https://[\w.-]+\.ts\.net", text)
        if not m:
            st = subprocess.run([exe, "status", "--json"], capture_output=True, text=True, timeout=20,
                                creationflags=NO_WINDOW)  # fmt: skip
            name = json.loads(st.stdout or "{}").get("Self", {}).get("DNSName", "").rstrip(".")
            if not name:
                raise RuntimeError("Tailscale is not signed in")
            self.url = f"https://{name}"
        else:
            self.url = m.group(0)

    def _start_cloudflared(self, args: list[str]) -> None:
        exe = cloudflared_exe()
        if not exe:
            raise RuntimeError("cloudflared isn't installed. Use 'Get cloudflared' on this page")
        self._proc = subprocess.Popen([exe, *args], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True,
                                      creationflags=NO_WINDOW)  # fmt: skip
        if "--url" not in args:
            threading.Thread(target=self._drain, args=(self._proc,), daemon=True).start()
            return
        deadline = time.time() + 40
        assert self._proc.stderr is not None
        busy = False
        while time.time() < deadline:
            line = self._proc.stderr.readline()
            if "429" in line or "Tunnelstore" in line:
                busy = True
            if not line:
                if self._proc.poll() is not None:
                    raise RuntimeError("Cloudflare is turning new tunnels away for a while" if busy
                                       else "cloudflared stopped. Is this PC online?")
                continue
            m = re.search(r"https://[\w-]+\.trycloudflare\.com", line)
            if m:
                self.url = m.group(0)
                threading.Thread(target=self._drain, args=(self._proc,), daemon=True).start()
                return
        raise RuntimeError("Cloudflare didn't give an address in time")

    @staticmethod
    def _drain(proc: subprocess.Popen) -> None:
        if proc.stderr:
            for _ in proc.stderr:
                pass

    def _stop_tunnel_process(self) -> None:
        """Stop our own quick tunnel (by the process recorded for it, checked to be cloudflared)."""
        pid = self._pid or int(db.kv_get("remote_pid", "0") or 0)
        if _cloudflared_alive(pid):
            subprocess.run(["taskkill", "/PID", str(pid), "/F"], capture_output=True, timeout=10, creationflags=NO_WINDOW)
        self._pid = 0
        db.kv_set("remote_pid", "0")

    def _stop_locked(self) -> None:
        if self.saved()["kind"] != "cf_quick" and (self._pid or db.kv_get("remote_pid", "0") not in ("", "0")):
            self._stop_tunnel_process()  # remote access changed away from the quick tunnel
        if self._proc and self._proc.poll() is None:
            self._proc.terminate()
            try:
                self._proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self._proc.kill()
        self._proc = None
        if self.kind == "tailscale" and self.state == "on":
            exe = tailscale_exe()
            if exe:
                subprocess.run([exe, "funnel", "--https=443", "off"], capture_output=True, timeout=30,
                               creationflags=NO_WINDOW)  # fmt: skip

    def stop(self) -> None:
        with self._lock:
            self._gen += 1
            if self._retry:
                self._retry.cancel()
                self._retry = None
            self._stop_locked()
            self.state = "off"


remote = Remote()
