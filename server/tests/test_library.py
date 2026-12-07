"""Library (history, Watch Later, subscriptions), the dashboard's guard, tunnels, and the segment repacker."""

import shutil
import subprocess

import pytest

from popcornplay import library, repack, tools

VID = {"id": "abcdefghijk", "title": "A video", "channel": "Chan", "channel_id": "UC" + "x" * 22, "duration": 300,
       "views": 10, "published": 1700000000}  # fmt: skip


def test_history_records_and_resumes(paired):
    library.record_play(VID)
    library.save_position(VID["id"], 123.4, 300)
    assert library.position(VID["id"]) == pytest.approx(123.4)
    items = paired.get("/history").json()["items"]
    assert items[0]["id"] == VID["id"] and items[0]["position"] == 123
    assert paired.post(f"/history/{VID['id']}/remove").status_code == 200
    assert paired.get("/history").json()["items"] == []


def test_watch_later_and_subscriptions(paired):
    library.save(VID)
    assert paired.get("/later").json()["items"][0]["id"] == VID["id"]
    assert paired.post(f"/later/{VID['id']}/remove").json() == {"saved": False}
    assert paired.get("/later").json()["items"] == []
    cid = VID["channel_id"]
    assert paired.post(f"/subscriptions/{cid}", params={"name": "Chan"}).json() == {"subscribed": True}
    assert paired.get("/subscriptions").json()["channels"] == [{"channel_id": cid, "name": "Chan"}]
    assert paired.post("/subscriptions/not-a-channel").status_code == 422
    assert paired.post(f"/subscriptions/{cid}/remove").json() == {"subscribed": False}


def test_takeout_import(client):
    csv_text = ("﻿Channel Id,Channel Url,Channel Title\n"
                "UCsXVk37bltHxD1rDPwtNM8Q,http://www.youtube.com/channel/UCsXVk37bltHxD1rDPwtNM8Q,Kurzgesagt\n"
                "bad,row,here\n")  # fmt: skip
    assert library.import_takeout(csv_text) == 1
    assert library.channel_ids() == ["UCsXVk37bltHxD1rDPwtNM8Q"]


def test_library_needs_a_token(client):
    for path in ("/history", "/later", "/search?q=x", "/subscriptions"):
        assert client.get(path).status_code == 401, path


def test_debug_posts_over_a_tunnel_need_a_token(client):
    assert client.post("/debug/log", content=b"hi", headers={"Cf-Connecting-Ip": "1.2.3.4"}).status_code == 401
    assert client.post("/debug/log", content=b"hi").status_code == 200


def test_dashboard_needs_the_key(client):
    from popcornplay.routes.admin import admin_key

    ADMIN_KEY = admin_key()
    assert client.get("/admin/api/status").status_code == 403
    assert client.get("/admin", params={"key": "wrong"}).status_code == 403
    r = client.get("/admin", params={"key": ADMIN_KEY}, follow_redirects=False)
    assert r.status_code == 303
    client.cookies.set("popcorn_admin", ADMIN_KEY)
    st = client.get("/admin/api/status").json()
    assert "devices" in st and "remote" in st
    # Changes need the header (a page elsewhere can't post here)...
    assert client.post("/admin/api/pair").status_code == 403
    code = client.post("/admin/api/pair", headers={"X-Popcorn": "1"}).json()["code"]
    assert len(code) == 6
    # ...and nothing works through a tunnel, key or not.
    assert client.get("/admin/api/status", headers={"X-Forwarded-For": "1.2.3.4"}).status_code == 403


def test_health_tells_only_paired_devices_the_remote_address(client):
    from popcornplay.remote import remote

    remote.state, remote.url = "on", "https://pc.example.ts.net"
    try:
        assert client.get("/health").json()["remote"] == ""
        from popcornplay import pairing

        token = client.post("/pair", json={"code": pairing.new_code(), "name": "x"}).json()["token"]
        assert client.get("/health", headers={"Authorization": f"Bearer {token}"}).json()["remote"] == remote.url
    finally:
        remote.state, remote.url = "off", ""


@pytest.mark.skipif(not tools.find("ffmpeg"), reason="needs ffmpeg")
def test_repack_real_segment(tmp_path):
    """ffmpeg's own test sources through the real encoder settings, then repacked."""
    from popcornplay import transcode

    out = tmp_path / "seg"
    out.mkdir()
    args = transcode.ffmpeg_args("testsrc2=size=640x360:rate=30", "sine=frequency=440:sample_rate=44100", 0, out, 1,
                                 transcode.PROFILES["std"], (400, 224), 30)  # fmt: skip
    while "-rw_timeout" in args:  # a network option; these inputs are generated
        k = args.index("-rw_timeout")
        del args[k : k + 2]
    i = args.index("-i")
    args[i:i + 2] = ["-f", "lavfi", "-t", "9", "-i", args[i + 1]]
    j = args.index("-i", i + 6)
    args[j:j + 2] = ["-f", "lavfi", "-t", "9", "-i", args[j + 1]]
    subprocess.run(args, check=True, timeout=120)
    segs = sorted(out.glob("seg_*.ts"))
    assert len(segs) == 3  # 4 + 4 + 1 seconds
    meta = repack.VideoMeta(512, 256, 400, 224, 30, 1)
    for n, path in enumerate(segs):
        u = repack.unpack(repack.repack(path.read_bytes(), n, 1, 4000, meta, n == 2))
        assert u["key_start"] and u["video"][0]["key"]
        assert u["video"][0]["pts"] == n * 4000
        assert sum(f["key"] for f in u["video"]) == 1  # exactly one keyframe per segment
        gaps = {b["pts"] - a["pts"] for a, b in zip(u["video"], u["video"][1:])}
        assert gaps <= {33, 34}
        assert all(nal[:3] == b"\0\0\1" for f in u["video"] for nal in f["nals"])
        assert u["rate"] == 32000 and u["channels"] == 2 and len(u["audio"]) > 20
    shutil.rmtree(out)
