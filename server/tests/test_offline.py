"""Downloads for watching with no connection (offline.py, routes/offline.py)."""

import asyncio
import json
import struct

import pytest

VID = "abcdefghijk"


@pytest.fixture()
def quiet_worker(monkeypatch):
    """No converting in the background during these tests (it would look the video up on YouTube)."""
    from popcornplay import offline

    async def idle():
        await asyncio.sleep(3600)

    monkeypatch.setattr(offline, "worker", idle)


def _admin(client):
    from popcornplay.routes.admin import admin_key

    client.cookies.set("popcorn_admin", admin_key())
    return {"x-popcorn": "1"}


def test_request_copy_save_and_remove(quiet_worker, paired):
    from popcornplay import offline

    r = paired.post(f"/offline/{VID}", params={"quality": "ultra", "title": "Trip", "channel": "Me", "duration": 60})
    assert r.status_code == 200 and r.json()["state"] == "queued"
    assert r.json()["estimate"] == offline.estimate_bytes(60, "ultra")
    assert paired.post(f"/offline/{VID}", params={"quality": "ultraplus"}).status_code == 422  # not for downloads

    # Pretend the converter finished.
    d = offline.folder(VID, "ultra")
    d.mkdir(parents=True)
    (d / "video.ctp").write_bytes(b"0123456789")
    (d / "index.bin").write_bytes(struct.pack("<II", 0, 10))
    (d / "info.json").write_text("{}")
    offline._update(VID, "ultra", state="ready", progress=1.0, size=20)

    item = paired.get("/offline", params={"free": 1000, "total": 4000, "used": 20}).json()["items"][0]
    assert item["state"] == "ready" and not item["saved"]
    assert {f["name"] for f in item["files"]} == {"video.ctp", "index.bin", "info.json"}
    part = paired.get(f"/offline/{VID}/ultra/video.ctp", headers={"Range": "bytes=4-"})
    assert part.status_code == 206 and part.content == b"456789"  # a copy can carry on after a drop
    assert paired.get(f"/offline/{VID}/ultra/secrets.txt").status_code == 404

    assert paired.post(f"/offline/{VID}/ultra/saved").status_code == 200
    assert not d.exists()  # the copy on the PC goes once the 3DS has it
    item = paired.get("/offline").json()["items"][0]
    assert item["saved"] and item["state"] == "saved" and not item["remove"]

    # The dashboard removes it: the 3DS is told to delete its copy, then the record goes.
    h = _admin(paired)
    listing = paired.get("/admin/api/offline").json()
    assert listing["items"][0]["saved_on"][0]["name"] == "test 3DS"
    assert listing["devices"][0]["storage"]["free"] == 1000
    assert paired.post(f"/admin/api/offline/{VID}/ultra/remove", headers=h).status_code == 200
    assert paired.get("/offline").json()["items"][0]["remove"] is True
    assert paired.post(f"/offline/{VID}/ultra/removed").status_code == 200
    assert paired.get("/offline").json()["items"] == []


def test_dashboard_adds_from_a_link(quiet_worker, paired):
    h = _admin(paired)
    r = paired.post("/admin/api/offline", json={"video": f"https://youtu.be/{VID}?t=4", "quality": "audio"}, headers=h)
    assert r.status_code == 200 and r.json()["id"] == VID and r.json()["quality"] == "audio"
    assert paired.post("/admin/api/offline", json={"video": "not a link", "quality": "audio"}, headers=h).status_code == 422
    # The 3DS forgets one it asked for before it was saved: gone everywhere.
    assert paired.delete(f"/offline/{VID}/audio").status_code == 200
    assert paired.get("/admin/api/offline").json()["items"] == []


def test_convert_writes_a_pack(quiet_worker, client, monkeypatch):
    from types import SimpleNamespace

    from popcornplay import offline, sponsor, thumbsvc, transcode

    segs = [b"CTS1" + bytes([n]) * 20 for n in range(3)]

    class FakeSession:
        id = "s1"
        segments, duration, vis, fps, audio_lang = 3, 12.0, (400, 224), 30, ""
        profile = SimpleNamespace(maxrate=1_900_000, abr=160)

        def __init__(self, tmp):
            self.dir = tmp

        async def segment(self, n, timeout=30):
            return segs[n] if n < len(segs) else None

    info = {"id": VID, "title": "Trip", "channel": "Me", "channel_id": "UC1", "duration": 12}

    async def fake_open(video_id, profile, lang=""):
        assert profile == "dl-ultra"
        return FakeSession(offline.folder(VID, "tmp")), info

    async def fake_thumb(video_id, w, h, blur):
        return b"CTX2" + bytes(8)

    async def no_skips(video_id):
        return [[1.0, 2.0, "sponsor"]]

    monkeypatch.setattr(transcode, "open_session", fake_open)
    monkeypatch.setattr(transcode, "close", lambda sid: None)
    monkeypatch.setattr(thumbsvc, "get_thumb", fake_thumb)
    monkeypatch.setattr(sponsor, "segments", no_skips)
    offline.request(VID, "ultra")
    asyncio.run(offline._convert(VID, "ultra", 0))

    d = offline.folder(VID, "ultra")
    pack = (d / "video.ctp").read_bytes()
    index = [struct.unpack_from("<II", (d / "index.bin").read_bytes(), i * 8) for i in range(3)]
    assert [pack[o : o + n] for o, n in index] == segs
    answer = json.loads((d / "info.json").read_text(encoding="utf-8"))
    assert answer["offline"] and answer["segments"] == 3 and answer["quality"] == "ultra"
    assert answer["video"]["vis_w"] == 400 and answer["skips"] == [[1.0, 2.0, "sponsor"]]
    assert (d / offline.thumb_name(VID, 320, 180, False)).exists()
    it = offline.get(VID, "ultra")
    assert it["state"] == "ready" and it["title"] == "Trip" and it["size"] > len(pack)


def test_download_profiles_cap_at_ultra():
    from popcornplay import offline, transcode

    assert set(offline.QUALITIES) == {"audio", "low", "std", "high", "ultra"}
    assert transcode.PROFILES["dl-ultra"].src_h == 1080  # from the 1080p version
    assert transcode.PROFILES["dl-ultra"].maxrate <= transcode.PROFILES["ultra"].maxrate  # at Ultra's size
