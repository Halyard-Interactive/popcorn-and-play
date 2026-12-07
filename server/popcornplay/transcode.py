"""Playback sessions: ffmpeg turns the source into 4-second segments the 3DS can play.

  video  H.264 baseline, one slice, no B-frames, one reference frame; fitted
         inside 400x240 and padded to a 512x256 frame (the size of the GPU
         texture it ends up in, so the 3DS copies frames without reshaping);
         a keyframe exactly every 4 s, so every segment starts on one.
  audio  MP3, stereo, 32 kHz (the 3DS mixes at about 32.7 kHz anyway).
  "audio" profile: sound only. Only the soundtrack is downloaded and nothing
         is encoded but MP3, so it starts sooner and needs about a sixth of the data.

Segment n always covers media time [4n, 4n + 4), whichever ffmpeg run made it,
so a seek just starts a new run at the segment wanted ("epoch") and every
segment already on disk stays valid. Finished segments stay in the cache
(size-capped, least recently used goes first).

Steps: when the 3DS's connection slows down, it asks for the next segments in a
lower quality (/stream/...?q=std) and goes back up later. They're made from the
source the session already has, and every segment starts on a keyframe at the
same media time, so the 3DS plays them one after the other without a break.
"""

from __future__ import annotations

import asyncio
import math
import re
import secrets
import shutil
import subprocess
import sys
import time
from dataclasses import dataclass
from pathlib import Path

from . import download, repack, tools, ytinfo
from .config import settings

SEG = 4
CODED_W, CODED_H = 512, 256
SCREEN_W, SCREEN_H = 400, 240
AUDIO_RATE = 32000
IDLE_TIMEOUT = 180
STEPS = ("low", "std", "high", "ultra", "ultraplus")  # from the least data to the most
STEP_IDLE = 25  # a step nobody asked for in this long stops converting (what it made stays)
KEEP_SENT = 4  # segments kept as they were sent, so a broken-off download can be carried on


@dataclass(frozen=True)
class Profile:
    crf: int
    maxrate: int  # bits/s
    fps_cap: int
    abr: int  # kbps
    src_h: int = 360  # smallest source picked: more lines in means a sharper 240-line picture
    sharpen: float = 0.0  # unsharp-mask amount after scaling (crisper on the 3DS screen)
    preset: str = "veryfast"  # x264 speed: slower finds a better picture for the same bits
    audio_only: bool = False  # no picture at all (the 3DS shows the thumbnail)


PROFILES = {
    "low": Profile(crf=30, maxrate=380_000, fps_cap=24, abr=96),
    "std": Profile(crf=26, maxrate=700_000, fps_cap=30, abr=128),
    "high": Profile(crf=21, maxrate=1_400_000, fps_cap=30, abr=160, src_h=720, sharpen=0.45, preset="faster"),
    # As far as the 3DS goes: 60 fps when the video has it, from the 720p version, sharpened.
    "ultra": Profile(crf=19, maxrate=2_200_000, fps_cap=60, abr=160, src_h=720, sharpen=0.6, preset="medium"),
    # From the 1080p version: about five source pixels for every one on the 3DS screen, so edges and
    # text come out as clean as the screen can show; 60 fps when the video has it.
    "ultraplus": Profile(crf=18, maxrate=2_600_000, fps_cap=60, abr=160, src_h=1080, sharpen=0.5, preset="medium"),
    "audio": Profile(crf=0, maxrate=0, fps_cap=0, abr=128, audio_only=True),
    # Downloads (offline.py): converted once with no one waiting, so a slower preset gets a better
    # picture for the same size. Ultra comes from the 1080p version (as Ultra+ does when streaming)
    # at Ultra's size: as sharp as the screen shows, without Ultra+'s bigger files.
    "dl-audio": Profile(crf=0, maxrate=0, fps_cap=0, abr=128, audio_only=True),
    "dl-low": Profile(crf=29, maxrate=380_000, fps_cap=24, abr=96, preset="slow"),
    "dl-std": Profile(crf=25, maxrate=700_000, fps_cap=30, abr=128, preset="slow"),
    "dl-high": Profile(crf=21, maxrate=1_300_000, fps_cap=30, abr=160, src_h=720, sharpen=0.45, preset="slow"),
    "dl-ultra": Profile(crf=20, maxrate=1_900_000, fps_cap=60, abr=160, src_h=1080, sharpen=0.5, preset="slow"),
}


def fit(w: int, h: int) -> tuple[int, int]:
    """Largest even size with w:h's shape inside 400x240."""
    if w <= 0 or h <= 0:
        return SCREEN_W, SCREEN_H
    s = min(SCREEN_W / w, SCREEN_H / h)
    return max(2, int(w * s / 2) * 2), max(2, int(h * s / 2) * 2)


def out_fps(src: float, cap: int) -> int:
    if src <= 0:
        return cap
    if src > cap + 0.5:
        half = src / 2  # 60 -> 30 and 50 -> 25 keep an even cadence
        return round(half) if 20 <= half <= cap + 0.5 else cap
    return max(10, round(src))


def ffmpeg_args(video_in: str, audio_in: str, start_seg: int, out_dir: Path, epoch: int, profile: Profile,
                vis: tuple[int, int], fps: int) -> list[str]:  # fmt: skip
    t = start_seg * SEG
    if profile.audio_only:
        return audio_args(audio_in, start_seg, out_dir, epoch, profile)
    sharpen = f"unsharp=5:5:{profile.sharpen:.2f}:5:5:0," if profile.sharpen > 0 else ""
    vf = (f"scale={vis[0]}:{vis[1]}:flags=lanczos,setsar=1,{sharpen}fps={fps},"
          f"pad={CODED_W}:{CODED_H}:0:0:black,format=yuv420p")  # fmt: skip
    seek = ["-ss", str(t)] if t else []
    return [
        tools.find("ffmpeg") or "ffmpeg", "-hide_banner", "-nostdin", "-loglevel", "warning",
        "-rw_timeout", "60000000", *seek, "-i", video_in,
        "-rw_timeout", "60000000", *seek, "-i", audio_in,
        "-map", "0:v:0", "-map", "1:a:0", "-vf", vf,
        "-c:v", "libx264", "-profile:v", "baseline", "-level:v", "3.0", "-preset", profile.preset,
        "-crf", str(profile.crf), "-maxrate", str(profile.maxrate), "-bufsize", str(profile.maxrate * 2),
        "-x264-params", "ref=1:bframes=0:sliced-threads=0:slices=1:scenecut=0:keyint=600:min-keyint=1:rc-lookahead=12",
        "-force_key_frames", f"expr:gte(t,n_forced*{SEG})",
        # No bit reservoir: every MP3 frame stands on its own, so the sound can go on from another step.
        "-c:a", "libmp3lame", "-reservoir", "0", "-b:a", f"{profile.abr}k", "-ar", str(AUDIO_RATE), "-ac", "2",
        "-f", "hls", "-hls_time", str(SEG), "-hls_list_size", "0", "-hls_segment_type", "mpegts",
        "-hls_flags", "independent_segments+temp_file", "-start_number", str(start_seg),
        "-hls_segment_filename", str(out_dir / "seg_%05d.ts"), str(out_dir / f"run{epoch}.m3u8"),
    ]  # fmt: skip


def audio_args(audio_in: str, start_seg: int, out_dir: Path, epoch: int, profile: Profile) -> list[str]:
    """Sound only. Timestamps are media time from 0 (no mux delay, offset by the seek), so segments
    from different runs line up without a video keyframe to anchor them."""
    t = start_seg * SEG
    seek = ["-ss", str(t)] if t else []
    return [
        tools.find("ffmpeg") or "ffmpeg", "-hide_banner", "-nostdin", "-loglevel", "warning",
        "-rw_timeout", "60000000", *seek, "-i", audio_in, "-map", "0:a:0", "-vn",
        "-c:a", "libmp3lame", "-b:a", f"{profile.abr}k", "-ar", str(AUDIO_RATE), "-ac", "2",
        "-output_ts_offset", str(t), "-muxdelay", "0", "-muxpreload", "0",
        "-f", "hls", "-hls_time", str(SEG), "-hls_list_size", "0", "-hls_segment_type", "mpegts",
        "-hls_flags", "independent_segments+temp_file", "-start_number", str(start_seg),
        "-hls_segment_filename", str(out_dir / "seg_%05d.ts"), str(out_dir / f"run{epoch}.m3u8"),
    ]  # fmt: skip


class Run:
    """One ffmpeg process making segments from start onwards."""

    def __init__(self, session: "Session", start: int, epoch: int) -> None:
        self.session = session
        self.start = start
        self.epoch = epoch
        self.made = start - 1  # highest contiguous segment on disk
        log = open(session.dir / f"run{epoch}.log", "wb")
        args = ffmpeg_args(session.video_in, session.audio_in, start, session.dir, epoch, session.profile,
                           session.vis, session.fps)  # fmt: skip
        flags = subprocess.CREATE_NO_WINDOW if sys.platform == "win32" else 0
        self.proc = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=log, creationflags=flags)
        log.close()
        self.started = time.time()

    def produced(self) -> int:
        while self.session.seg_path(self.made + 1).exists():
            self.made += 1
        return self.made

    @property
    def alive(self) -> bool:
        return self.proc.poll() is None

    def stop(self) -> None:
        if self.alive:
            self.proc.kill()
            try:
                self.proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                pass


class Session:
    def __init__(self, video_id: str, profile_name: str, duration: float, video_in: str | None, audio_in: str,
                 vis: tuple[int, int], fps: int, downloads: list[download.Download], audio_key: str = "") -> None:  # fmt: skip
        self.id = secrets.token_urlsafe(9)
        self.video_id = video_id
        self.profile_name = profile_name
        self.profile = PROFILES[profile_name]
        self.duration = duration
        self.segments = max(1, math.ceil(duration / SEG)) if duration > 0 else 1
        self.video_in, self.audio_in = video_in, audio_in
        self.vis, self.fps = vis, fps
        self.downloads = downloads
        # One cache folder per soundtrack too: a dubbed track is a different transcode.
        self.dir = settings.cache_dir / (f"{video_id}_{profile_name}" + (f"_{audio_key}" if audio_key else ""))
        self.dir.mkdir(parents=True, exist_ok=True)
        self.epoch = 0
        self.run: Run | None = None
        self.lock = asyncio.Lock()
        self.touched = time.time()
        self.served = 0
        if self.profile.audio_only:
            self.meta = repack.VideoMeta(0, 0, 0, 0, 1, 1)  # no picture (fps 1/1 keeps the 3DS's parser happy)
        else:
            self.meta = repack.VideoMeta(CODED_W, CODED_H, vis[0], vis[1], fps, 1)
        self.play_id = 0  # the play this session counts its watch time to
        self.last_pos: float | None = None
        self.last_at = 0.0
        self.reported_at = 0.0
        self.audio_lang = ""
        self.audio_key = audio_key
        self.src_fps = float(fps)
        self.asked = time.time()
        self.lower: dict[str, Session] = {}  # the other steps, made when first asked for
        self.sent: dict[tuple[str, int], bytes] = {}

    def note_position(self, pos: float) -> float:
        """Seconds watched since the last report (seeks and pauses don't count)."""
        now = time.time()
        gained = 0.0
        if self.last_pos is not None:
            d = pos - self.last_pos
            if 0 < d <= (now - self.last_at) * 1.25 + 2:
                gained = d
        self.last_pos, self.last_at = pos, now
        return gained

    def seg_path(self, n: int) -> Path:
        return self.dir / f"seg_{n:05d}.ts"

    def touch(self) -> None:
        self.touched = time.time()
        try:
            self.dir.touch()
        except OSError:
            pass

    @property
    def steps(self) -> list[str]:
        """The qualities its segments can be had in: its own and the ones below."""
        if self.profile_name not in STEPS:
            return []
        return list(STEPS[: STEPS.index(self.profile_name) + 1])

    def step(self, name: str) -> "Session":
        """This video in another quality, from the same source (its own for a name it doesn't have)."""
        if not name or name == self.profile_name or name not in self.steps:
            return self
        s = self.lower.get(name)
        if s is None:
            fps = out_fps(self.src_fps, PROFILES[name].fps_cap)
            s = Session(self.video_id, name, self.duration, self.video_in, self.audio_in, self.vis, fps, [], self.audio_key)
            self.lower[name] = s
        return s

    def rest(self, but: "Session") -> None:
        """Stop converting in the steps that aren't being watched."""
        now = time.time()
        for s in (self, *self.lower.values()):
            if s is not but and s.run and s.run.alive and now - s.asked > STEP_IDLE:
                s.run.stop()
                print(f"[play] {self.video_id}: {s.profile_name} not needed for now", flush=True)

    async def packed(self, name: str, n: int) -> bytes | None:
        """Segment n in the step asked for. The latest ones are kept as they were sent."""
        s = self.step(name)
        key = (s.profile_name, n)
        self.touch()
        s.asked = time.time()
        self.rest(s)
        data = self.sent.get(key)
        if data is None:
            data = await s.segment(n)
            if data is not None:
                self.sent[key] = data
                while len(self.sent) > KEEP_SENT:
                    self.sent.pop(next(iter(self.sent)))
        return data

    async def _ensure_run(self, n: int) -> None:
        async with self.lock:
            r = self.run
            if r and r.alive and r.start <= n <= r.produced() + 3:
                return
            if r:
                r.stop()
            self.epoch += 1
            self.run = Run(self, n, self.epoch)
            print(f"[play] {self.video_id}: {self.profile_name} from segment {n} (run {self.epoch})", flush=True)

    async def segment(self, n: int, timeout: float = 30) -> bytes | None:
        """The CTS1 segment n, or None past the end."""
        self.touch()
        if n < 0 or n >= self.segments + 1:
            return None
        path = self.seg_path(n)
        if not path.exists():
            await self._ensure_run(n)
            deadline = time.time() + timeout
            while not path.exists():
                r = self.run
                if r and not r.alive and not path.exists():
                    r.produced()
                    if r.proc.returncode == 0 and n > r.made:
                        return None  # the video ended before this segment
                    if r.proc.returncode != 0:
                        raise RuntimeError(f"transcode failed (ffmpeg exit {r.proc.returncode})")
                if time.time() > deadline:
                    raise TimeoutError("segment not ready")
                await asyncio.sleep(0.08)
        data = await asyncio.get_running_loop().run_in_executor(None, path.read_bytes)
        r = self.run
        last = n >= self.segments - 1
        if r and not r.alive and r.proc.returncode == 0 and n == r.produced() and r.start <= n:
            last = True
        epoch = self.epoch if r and r.start <= n else 0
        self.served += 1
        # Repacking is pure Python byte work: off the main loop, so other requests keep flowing.
        return await asyncio.get_running_loop().run_in_executor(None, repack.repack, data, n, epoch, SEG * 1000, self.meta, last)

    def stop(self) -> None:
        for s in self.lower.values():
            s.stop()
        self.sent.clear()
        if self.run:
            self.run.stop()
        for d in self.downloads:
            download.release(d)
        self.downloads = []


_sessions: dict[str, Session] = {}
_sources: dict[str, download.Download] = {}  # loopback key -> download


def source_url(d: download.Download) -> str:
    key = secrets.token_urlsafe(12)
    _sources[key] = d
    return f"http://127.0.0.1:{settings.port}/internal/src/{key}"


def source(key: str) -> download.Download | None:
    return _sources.get(key)


def session(sid: str) -> Session | None:
    s = _sessions.get(sid)
    if s:
        s.touch()
    return s


async def open_session(video_id: str, profile_name: str, lang: str = "") -> tuple[Session, dict]:
    """Resolve the video, start downloading its streams, and make a session.
    lang: the soundtrack language wanted ("" = the video's original)."""
    d = await ytinfo.info(video_id)
    prof = PROFILES.get(profile_name, PROFILES["std"])
    choice = ytinfo.choose(d, min_height=prof.src_h, lang=lang)
    duration = float(d.get("duration") or 0)
    src_dir = settings.cache_dir / "src"
    dls = []
    # Sound only: just the soundtrack (unless the video only comes with picture and sound together).
    wanted = (choice.audio,) if prof.audio_only else (choice.video, choice.audio)
    for f in wanted:
        ext = f.get("ext") or "bin"
        path = src_dir / f"{video_id}_{f.get('format_id')}.{ext}"
        dl = download.get(f["url"], f.get("http_headers") or {}, path, f.get("filesize"))
        dl.users += 1
        dls.append(dl)
    fps = 0 if prof.audio_only else out_fps(choice.fps, prof.fps_cap)
    vis = (0, 0) if prof.audio_only else fit(choice.width, choice.height)
    akey = re.sub(r"[^\w-]", "", str(choice.audio.get("format_id") or ""))[:16]
    video_in = None if prof.audio_only else source_url(dls[0])
    s = Session(video_id, profile_name if profile_name in PROFILES else "std", duration,
                video_in, source_url(dls[-1]), vis, fps, dls, akey)  # fmt: skip
    s.audio_lang = (choice.audio.get("language") or "").lower()
    s.src_fps = float(choice.fps or 0)
    _sessions[s.id] = s
    return s, d


def close(sid: str) -> None:
    s = _sessions.pop(sid, None)
    if s:
        s.stop()


# ---- getting ready before Play ------------------------------------------------------------------
# When the 3DS rests on a video, the server opens its session and starts the transcode, so the
# first segments are ready when Play is pressed. Only the latest one is kept, for a minute.

WARM_KEEP = 60
_warm: dict[tuple, tuple[float, "asyncio.Future[Session]"]] = {}


def _drop_warm(keep: tuple | None = None) -> None:
    for key, (_t, fut) in list(_warm.items()):
        if key == keep:
            continue
        _warm.pop(key, None)
        if fut.done() and not fut.cancelled() and fut.exception() is None:
            close(fut.result().id)


async def prewarm(video_id: str, profile_name: str, lang: str, start_seg: int, first: str = "") -> None:
    key = (video_id, profile_name, lang)
    if key in _warm:
        return
    _drop_warm()
    fut: asyncio.Future[Session] = asyncio.get_running_loop().create_future()
    _warm[key] = (time.time(), fut)
    try:
        s, _d = await open_session(video_id, profile_name, lang)
    except Exception as e:  # noqa: BLE001 - Play will try again and show the reason
        fut.set_exception(e)
        fut.exception()
        _warm.pop(key, None)
        return
    fut.set_result(s)
    if _warm.get(key, (0, None))[1] is not fut:  # replaced while it opened
        close(s.id)
        return
    await s.step(first)._ensure_run(start_seg)
    print(f"[play] {video_id}: ready ahead of Play", flush=True)


async def claim(video_id: str, profile_name: str, lang: str) -> Session | None:
    """The session made ahead of Play for this video, if there is one."""
    hit = _warm.pop((video_id, profile_name, lang), None)
    if not hit:
        return None
    try:
        s = await asyncio.wait_for(asyncio.shield(hit[1]), timeout=20)
    except Exception:  # noqa: BLE001
        return None
    return s if s.id in _sessions else None


def _expire_warm() -> None:
    now = time.time()
    for key, (t, fut) in list(_warm.items()):
        if now - t > WARM_KEEP:
            _warm.pop(key, None)
            if fut.done() and not fut.cancelled() and fut.exception() is None:
                close(fut.result().id)


def stop_all() -> None:
    for sid in list(_sessions):
        close(sid)


def prune_cache() -> None:
    """Trim the cache to its cap, oldest first (runs on a worker thread; sessions are closed
    on the event loop by close_idle)."""
    busy = {d.dir for s in list(_sessions.values()) for d in (s, *list(s.lower.values()))}
    root = settings.cache_dir
    if not root.exists():
        return
    entries = []
    total = 0
    for p in root.iterdir():
        if p.is_dir() and p not in busy and p.name != "src":
            size = sum(f.stat().st_size for f in p.glob("*") if f.is_file())
            entries.append((p.stat().st_mtime, size, p))
            total += size
    src = root / "src"
    active_src = {d.path for s in _sessions.values() for d in s.downloads}
    if src.exists():
        for f in src.iterdir():
            if f.is_file() and f not in active_src:
                st = f.stat()
                entries.append((st.st_mtime, st.st_size, f))
                total += st.st_size
    entries.sort()
    for _mtime, size, p in entries:
        if total <= settings.cache_cap_bytes:
            break
        if p.is_dir():
            shutil.rmtree(p, ignore_errors=True)
        else:
            p.unlink(missing_ok=True)
        total -= size


def close_idle() -> None:
    """Sessions nobody has asked for in a while, and unclaimed ones made ahead of Play."""
    now = time.time()
    _expire_warm()
    for sid, s in list(_sessions.items()):
        if now - s.touched > IDLE_TIMEOUT:
            print(f"[play] closing idle session for {s.video_id}", flush=True)
            close(sid)


async def janitor() -> None:
    while True:
        await asyncio.sleep(30)
        try:
            close_idle()
            await asyncio.get_running_loop().run_in_executor(None, prune_cache)
        except Exception as e:  # noqa: BLE001
            print(f"[play] cache cleanup failed: {e!r}", flush=True)
