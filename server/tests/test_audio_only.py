"""The sound-only profile: real ffmpeg on a generated tone (no YouTube), then the 3DS's segment format."""

import subprocess

import pytest

from popcornplay import repack, tools, transcode

FFMPEG = tools.find("ffmpeg")
pytestmark = pytest.mark.skipif(not FFMPEG, reason="ffmpeg not installed")


def _run(args: list[str]) -> None:
    subprocess.run(args, check=True, capture_output=True, timeout=60)


@pytest.fixture(scope="module")
def tone(tmp_path_factory):
    d = tmp_path_factory.mktemp("tone")
    src = d / "tone.webm"
    _run([FFMPEG, "-hide_banner", "-y", "-f", "lavfi", "-i", "sine=f=440:d=14", "-ac", "2", "-c:a", "libopus",
          "-b:a", "96k", str(src)])  # fmt: skip
    return d, src


def _segments(d, src, start: int, epoch: int) -> dict[int, dict]:
    out = d / f"run{start}"
    out.mkdir(exist_ok=True)
    prof = transcode.PROFILES["audio"]
    args = transcode.ffmpeg_args("unused", str(src), start, out, epoch, prof, (0, 0), 0)
    assert "-vn" in args and "libx264" not in args and args.count("-i") == 1
    _run(args)
    meta = repack.VideoMeta(0, 0, 0, 0, 1, 1)
    segs = {}
    for f in sorted(out.glob("seg_*.ts")):
        n = int(f.stem.split("_")[1])
        segs[n] = repack.unpack(repack.repack(f.read_bytes(), n, epoch, transcode.SEG * 1000, meta, False))
    return segs


def test_audio_profile_makes_sound_only_segments(tone):
    d, src = tone
    segs = _segments(d, src, 0, 1)
    assert sorted(segs) == [0, 1, 2, 3]
    for n, s in segs.items():
        assert s["video"] == [] and s["visible"] == (0, 0) and s["fps"] == (1, 1)
        assert s["start_ms"] == n * 4000
        assert s["rate"] == transcode.AUDIO_RATE and s["channels"] == 2
        assert len(s["audio"]) > 50
        # Each segment covers about its own 4 seconds of media time.
        assert abs(s["audio"][0]["pts"] - n * 4000) <= 60
    # Within one run the sound is continuous across segment boundaries (36 ms MP3 frames).
    pts = [a["pts"] for n in sorted(segs) for a in segs[n]["audio"]]
    gaps = {b - a for a, b in zip(pts, pts[1:])}
    assert gaps <= {35, 36, 37}


def test_audio_seek_run_lines_up_with_the_first(tone):
    d, src = tone
    first = _segments(d, src, 0, 1)
    seek = _segments(d, src, 2, 2)
    assert sorted(seek) == [2, 3]
    # A run started at segment 2 (a seek) lands on the same media time as the first run did.
    assert abs(seek[2]["audio"][0]["pts"] - 8000) <= 60
    assert abs(seek[3]["audio"][0]["pts"] - first[3]["audio"][0]["pts"]) <= 60


def test_video_profiles_unchanged():
    args = transcode.ffmpeg_args("v", "a", 0, transcode.Path("."), 1, transcode.PROFILES["std"], (400, 224), 30)
    assert "libx264" in args and args.count("-i") == 2
    assert not transcode.PROFILES["std"].audio_only and transcode.PROFILES["audio"].audio_only
