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

from . import db
from .config import settings

KINDS = ("off", "tailscale", "cf_quick", "cf_token")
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
                    self._start_cloudflared(["tunnel", "--no-autoupdate", "--url", f"http://localhost:{settings.port}"])
                else:
                    if not cfg["cf_token"]:
                        raise RuntimeError("Paste the tunnel token from the Cloudflare dashboard first")
                    self._start_cloudflared(["tunnel", "--no-autoupdate", "run", "--token", cfg["cf_token"]])
                    self.url = f"https://{cfg['cf_host']}" if cfg["cf_host"] else ""
                    if not self.url:
                        self.error = "Enter the address you gave the tunnel in Cloudflare"
                if self.url:
                    self.state = "on"
                    db.kv_set("remote_url", self.url)
            except Exception as e:  # noqa: BLE001 - shown to the user as is
                self.state = "error"
                self.error = str(e)
                print(f"[remote] {self.kind}: {e}", flush=True)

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
        while time.time() < deadline:
            line = self._proc.stderr.readline()
            if not line:
                if self._proc.poll() is not None:
                    raise RuntimeError("cloudflared stopped. Is this PC online?")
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

    def _stop_locked(self) -> None:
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
            self._stop_locked()
            self.state = "off"


remote = Remote()
