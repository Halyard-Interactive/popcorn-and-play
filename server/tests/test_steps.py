"""Steps: the same video in several qualities at once, for a connection that slows down.
Real ffmpeg on a made-up clip (no YouTube), then the segments as the 3DS gets them."""

import asyncio
import subprocess

import pytest

from popcornplay import repack, tools, transcode
from popcornplay.config import settings

FFMPEG = tools.find("ffmpeg")
pytestmark = pytest.mark.skipif(not FFMPEG, reason="ffmpeg not installed")


@pytest.fixture(scope="module")
def clip(tmp_path_factory):
    d = tmp_path_factory.mktemp("clip")
    src = d / "clip.mp4"
    subprocess.run([FFMPEG, "-hide_banner", "-y", "-f", "lavfi", "-i", "testsrc2=s=1280x720:r=60:d=26", "-f", "lavfi",
                    "-i", "sine=f=440:d=26", "-ac", "2", "-c:v", "libx264", "-preset", "ultrafast", "-c:a", "aac", str(src)],
                   check=True, capture_output=True, timeout=120)  # fmt: skip
    return src


@pytest.fixture()
def ultra(clip, tmp_path, monkeypatch):
    monkeypatch.setattr(settings, "data_dir", tmp_path)
    s = transcode.Session("abcdefghijk", "ultra", 26.0, str(clip), str(clip), transcode.fit(1280, 720), 60, [], "140")
    transcode._sessions[s.id] = s
    yield s
    transcode.close(s.id)


def test_steps_follow_each_other_without_a_gap(ultra):
    async def go():
        return [repack.unpack(await ultra.packed(q, n)) for n, q in enumerate(["ultra", "", "std", "std", "low", "ultra"])]

    segs = asyncio.run(go())
    assert [s["fps"][0] for s in segs] == [60, 60, 30, 30, 24, 60]
    assert {s["visible"] for s in segs} == {ultra.vis}  # the 3DS draws them all the same size
    for n, s in enumerate(segs):
        assert s["video"][0]["key"] and abs(s["video"][0]["pts"] - n * 4000) <= 2
        assert s["video"][-1]["pts"] < (n + 1) * 4000
    for a, b in zip(segs, segs[1:]):
        assert b["video"][0]["pts"] - a["video"][-1]["pts"] <= 45
        end, start = a["audio"][-1]["pts"] + 36, b["audio"][0]["pts"]
        assert -90 <= start - end <= 10, "the sound overlaps a little or meets, so nothing goes missing"


def test_steps_only_go_down_and_audio_has_none(ultra, tmp_path):
    assert ultra.steps == ["low", "std", "high", "ultra"]
    assert ultra.step("ultraplus") is ultra and ultra.step("") is ultra and ultra.step("nonsense") is ultra
    assert ultra.step("high") is ultra.step("high") is not ultra
    audio = transcode.Session("abcdefghijk", "audio", 26.0, None, "x", (0, 0), 0, [], "140")
    assert audio.steps == [] and audio.step("low") is audio


def test_a_step_not_watched_stops_converting(ultra, monkeypatch):
    async def go():
        await ultra.packed("ultra", 0)
        first = ultra.run
        ultra.asked -= transcode.STEP_IDLE + 1
        await ultra.packed("low", 1)
        assert not first.alive
        assert await ultra.packed("ultra", 3)  # and back up: it goes on from there

    asyncio.run(go())


def test_a_broken_off_segment_is_carried_on(paired, ultra):
    whole = paired.get(f"/stream/{ultra.id}/1", params={"q": "std"})
    assert whole.status_code == 200 and whole.content[:4] == b"CTS1"
    size, half = len(whole.content), len(whole.content) // 2
    rest = paired.get(f"/stream/{ultra.id}/1", params={"q": "std", "from": half, "of": size})
    assert rest.status_code == 206 and whole.content[:half] + rest.content == whole.content
    other = paired.get(f"/stream/{ultra.id}/1", params={"q": "std", "from": half, "of": size + 1})
    assert other.status_code == 200 and other.content == whole.content  # not the same segment: all of it
    assert paired.get(f"/stream/{ultra.id}/1", params={"q": "best"}).status_code == 422
    assert paired.get("/stream/gone/1", params={"q": "std"}).status_code == 410
