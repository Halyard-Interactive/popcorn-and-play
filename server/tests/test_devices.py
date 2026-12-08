"""Per-3DS stats and settings, the dashboard key, sponsor segments, soundtrack choice, watch time."""

import time

import pytest

from popcornplay import account as acct
from popcornplay import devices, library, sponsor, transcode, ytinfo

VID = {"id": "abcdefghijk", "title": "A video", "channel": "Chan", "channel_id": "UC" + "x" * 22, "duration": 300,
       "views": 10, "published": 1700000000}  # fmt: skip


def _admin(client):
    from popcornplay.routes.admin import admin_key

    client.get("/admin", params={"key": admin_key()}, follow_redirects=False)
    client.cookies.set("popcorn_admin", admin_key())
    return {"X-Popcorn": "1"}


def test_admin_key_survives_a_restart(client):
    from popcornplay.routes import admin

    first = admin.admin_key()
    admin._key = (None, "")  # as if the server started again
    assert admin.admin_key() == first
    r = client.get("/admin", params={"key": first}, follow_redirects=False)
    assert "max-age" in r.headers["set-cookie"].lower()


def test_device_stats_and_remote_settings(paired):
    did = paired.get("/health").json() and 1
    pid = library.record_play(VID, did)
    library.add_watched(pid, 125.0)
    library.record_play({**VID, "id": "bcdefghijkl", "title": "Another"}, did)
    h = _admin(paired)
    dev = paired.get("/admin/api/status").json()["devices"][0]
    assert dev["plays"] == 2 and dev["watched_s"] == 125
    detail = paired.get(f"/admin/api/devices/{dev['id']}").json()
    assert detail["stats"]["plays"] == 2 and detail["stats"]["recent"][0]["title"] == "Another"
    assert detail["stats"]["top_channels"][0]["channel"] == "Chan"

    # History: one entry per video, newest first, paged and searchable.
    library.add_watched(library.record_play(VID, did), 30.0)  # the first video again
    hist = paired.get(f"/admin/api/devices/{dev['id']}/history", params={"limit": 1}).json()
    assert [i["title"] for i in hist["items"]] == ["A video"] and hist["items"][0]["times"] == 2
    assert hist["items"][0]["watched_s"] == 155 and hist["more"] is True
    page2 = paired.get(f"/admin/api/devices/{dev['id']}/history", params={"limit": 1, "offset": 1}).json()
    assert [i["title"] for i in page2["items"]] == ["Another"] and page2["more"] is False
    found = paired.get(f"/admin/api/devices/{dev['id']}/history", params={"q": "anoth"}).json()
    assert [i["title"] for i in found["items"]] == ["Another"]
    assert paired.get(f"/admin/api/devices/{dev['id']}/history", params={"q": "100%_"}).json()["items"] == []

    # The 3DS reports its settings; the dashboard changes one; the 3DS picks it up once.
    assert paired.post("/device/settings", json={"quality": 2, "sound_on": True, "token": "nope"}).status_code == 200
    r = paired.post(f"/admin/api/devices/{dev['id']}/settings", json={"quality": 9, "audio_lang": "ES", "bogus": 1},
                    headers=h)  # fmt: skip
    view = r.json()["settings"]
    assert view["values"]["quality"] == 6 and view["values"]["audio_lang"] == "es" and "bogus" not in view["values"]
    assert view["pending"] == ["audio_lang", "quality"]
    assert paired.get("/device/settings").json() == {"changes": {"quality": 6, "audio_lang": "es"}}
    assert paired.get("/device/settings").json() == {"changes": None}
    assert paired.post(f"/admin/api/devices/{dev['id']}/rename", json={"name": "Lounge 3DS"}, headers=h).status_code == 200
    assert paired.get(f"/admin/api/devices/{dev['id']}").json()["name"] == "Lounge 3DS"


def test_settings_are_cleaned():
    assert devices.clean({"quality": True, "skip_short": 1, "skip_long": 999, "hide_shorts": 1,
                          "audio_lang": "pt-BR; drop", "accent": 3.7, "dim_secs": -5}) == {
        "skip_short": 5, "skip_long": 120, "audio_lang": "pt-brdrop"[:12], "accent": 3, "dim_secs": 0}  # fmt: skip
    assert devices.clean({"quality": 5, "dim_secs": 120}) == {"quality": 5, "dim_secs": 120}  # Audio only, 2 minutes


def test_watch_time_ignores_seeks():
    s = transcode.Session.__new__(transcode.Session)
    s.last_pos, s.last_at = None, 0.0
    assert s.note_position(10) == 0
    s.last_at -= 15
    assert s.note_position(25) == pytest.approx(15)
    assert s.note_position(400) == 0  # a seek forward isn't watching
    s.last_at -= 10
    assert s.note_position(390) == 0  # nor is a seek back


def test_history_shows_plays_the_account_misses(paired, monkeypatch):
    library.record_play(VID)
    monkeypatch.setattr(acct.Account, "signed_in", property(lambda self: True))

    async def fake_videos(self, browse_id, page):
        return [{**VID, "id": "zzzzzzzzzzz", "title": "From YouTube", "short": False, "position": 0}], False

    monkeypatch.setattr(acct.Account, "videos", fake_videos)
    ids = [i["id"] for i in paired.get("/history").json()["items"]]
    assert ids == [VID["id"], "zzzzzzzzzzz"]
    library.mark_synced(VID["id"])  # YouTube has it now; still shown for a few minutes while it catches up
    assert [i["id"] for i in paired.get("/history").json()["items"]][0] == VID["id"]


def test_sponsor_parse_picks_this_video():
    answer = [
        {"videoID": "other", "segments": [{"segment": [1, 20], "category": "sponsor", "actionType": "skip"}]},
        {"videoID": "abcdefghijk", "segments": [
            {"segment": [60.04, 90.5], "category": "sponsor", "actionType": "skip"},
            {"segment": [5, 5.5], "category": "sponsor", "actionType": "skip"},  # too short to bother
            {"segment": [10, 20], "category": "selfpromo", "actionType": "mute"},
            {"segment": [200, 215], "category": "interaction", "actionType": "skip"},
        ]},
    ]  # fmt: skip
    assert sponsor.parse(answer, "abcdefghijk") == [[60.0, 90.5, "sponsor"], [200.0, 215.0, "interaction"]]
    assert sponsor.parse({"not": "a list"}, "x") == []


def _fmt(fid, lang, note, pref=-1, abr=130):
    return {"format_id": fid, "url": "http://x", "protocol": "https", "vcodec": "none", "acodec": "mp4a.40.2",
            "abr": abr, "language": lang, "format_note": note, "language_preference": pref}  # fmt: skip


def test_soundtrack_follows_the_language_setting():
    d = {"formats": [
        {"format_id": "v", "url": "http://x", "protocol": "https", "vcodec": "avc1", "acodec": "none", "height": 360,
         "width": 640, "fps": 30},
        _fmt("ko", "ko", "Korean, medium"),
        _fmt("en", "en", "English original (default), medium", 10),
        _fmt("es", "es-US", "Spanish, medium"),
    ]}  # fmt: skip
    assert ytinfo.choose(d).audio["format_id"] == "en"  # the original, not a dub
    assert ytinfo.choose(d, lang="es").audio["format_id"] == "es"
    assert ytinfo.choose(d, lang="fr").audio["format_id"] == "en"
    assert ytinfo.choose(d, lang="ko").audio["format_id"] == "ko"


def test_chapters():
    d = {"chapters": [{"start_time": 0, "title": "Intro"}, {"start_time": 61.5, "title": "x" * 99}]}
    assert ytinfo.chapters(d) == [{"t": 0, "title": "Intro"}, {"t": 61, "title": "x" * 60}]
    assert ytinfo.chapters({"chapters": [{"start_time": 0, "title": "Only one"}]}) == []


def test_video_state_reads_the_owner_button():
    a = acct.Account()
    reply = {"contents": {"owner": {"videoOwnerRenderer": {"subscribeButton": {"subscribeButtonRenderer": {
        "subscribed": True, "channelId": "UC" + "y" * 22}}}}},
        "related": [{"subscribeButtonRenderer": {"subscribed": False}}],
        "controls": [{"likeButtonRenderer": {"target": {"videoId": "other"}, "likeStatus": "DISLIKE"}},
                     {"likeButtonRenderer": {"target": {"videoId": "abcdefghijk"}, "likeStatus": "LIKE"}}]}  # fmt: skip

    async def fake_call(endpoint, body, keep=True):
        assert endpoint == "next" and body == {"videoId": "abcdefghijk"}
        return reply

    a.call = fake_call
    import asyncio

    st = asyncio.run(a.video_state("abcdefghijk"))
    assert st == {"subscribed": True, "like": "LIKE", "channel_id": "UC" + "y" * 22}
    a.forget_state(channel_id="UC" + "y" * 22)
    assert "abcdefghijk" not in a._state
    assert time.time() > 0


def test_thumbnails_and_lists_are_compressed_but_segments_are_not(paired):
    r = paired.get("/thumbs", params={"items": "test.96.54.0,test.288.162.0"}, headers={"Accept-Encoding": "gzip"})
    assert r.status_code == 200 and r.headers.get("content-encoding") == "gzip"
    assert r.content[:1] == b"\0"  # httpx unpacked it: the batch format starts with a status byte
    r = paired.get("/health", headers={"Accept-Encoding": "gzip"})
    assert r.headers.get("content-encoding") is None


def test_search_reply_parsing():
    reply = {"contents": [{"videoRenderer": {
        "videoId": "abcdefghijk", "title": {"runs": [{"text": "A title"}]},
        "ownerText": {"runs": [{"text": "Chan", "navigationEndpoint": {"browseEndpoint": {"browseId": "UC" + "x" * 22}}}]},
        "lengthText": {"simpleText": "12:34"}, "viewCountText": {"simpleText": "1,234 views"},
        "publishedTimeText": {"simpleText": "3 days ago"}}},
        {"videoRenderer": {"videoId": "bcdefghijkl", "title": {"runs": [{"text": "Short"}]},
                           "badges": [{"metadataBadgeRenderer": {"label": "SHORTS"}}]}}],
        "x": {"continuationCommand": {"token": "NEXT"}}}  # fmt: skip
    items, token = ytinfo.parse_search(reply)
    assert token == "NEXT" and len(items) == 2
    a = items[0]
    assert (a["title"], a["channel"], a["duration"], a["views"], a["short"]) == ("A title", "Chan", 754, 1234, False)
    assert a["channel_id"].startswith("UC") and a["published"] > 0 and items[1]["short"]


def test_ultra_profile_sharpens_and_keeps_60fps(tmp_path):
    from popcornplay.transcode import PROFILES, ffmpeg_args, out_fps

    p = PROFILES["ultra"]
    args = ffmpeg_args("v", "a", 0, tmp_path, 1, p, (400, 224), out_fps(59.94, p.fps_cap))
    vf = args[args.index("-vf") + 1]
    assert "unsharp" in vf and "fps=60" in vf and p.src_h == 720
    assert "unsharp" not in ffmpeg_args("v", "a", 0, tmp_path, 1, PROFILES["std"], (400, 224), 30)[
        args.index("-vf") + 1]
    assert out_fps(59.94, PROFILES["std"].fps_cap) == 30


def test_bot_check_holds_anonymous_lookups(monkeypatch):
    import asyncio

    monkeypatch.setattr(ytinfo, "_bot_hold_until", time.time() + 120)
    monkeypatch.setattr(acct.Account, "signed_in", property(lambda self: False))
    monkeypatch.setattr(ytinfo, "_extract", lambda vid: pytest.fail("asked YouTube during the hold"))
    with pytest.raises(ytinfo.YtError, match="Sign in to YouTube"):
        asyncio.run(ytinfo.info("zzzzzzzzzzz"))


def test_bot_check_falls_back_to_the_signed_in_account(monkeypatch):
    import asyncio

    def bot(vid):
        raise ytinfo.BotCheck("YouTube is double-checking this PC")

    async def token(self):
        return "TOKEN"

    seen = {}

    def signed_in(vid, tok):
        seen["call"] = (vid, tok)
        return {"id": vid, "title": "ok"}

    monkeypatch.setattr(ytinfo, "_bot_hold_until", 0.0)
    monkeypatch.setattr(ytinfo, "_extract", bot)
    monkeypatch.setattr(ytinfo, "_extract_signed_in", signed_in)
    monkeypatch.setattr(acct.Account, "signed_in", property(lambda self: True))
    monkeypatch.setattr(acct.Account, "_token", token)
    assert asyncio.run(ytinfo.info("yyyyyyyyyyy", fresh=True))["title"] == "ok"
    assert seen["call"] == ("yyyyyyyyyyy", "TOKEN")


def test_choose_uses_a_combined_file_when_that_is_all_there_is():
    d = {"formats": [{"format_id": "18", "url": "http://x", "protocol": "https", "vcodec": "avc1.42001E",
                      "acodec": "mp4a.40.2", "height": 360, "width": 640, "fps": 30}]}  # fmt: skip
    c = ytinfo.choose(d)
    assert c.video["format_id"] == c.audio["format_id"] == "18" and c.height == 360


def test_signed_in_playback_can_be_switched_off(client, monkeypatch):
    import asyncio

    from popcornplay import db

    db.kv_set("signed_in_playback", "0")
    monkeypatch.setattr(ytinfo, "_bot_hold_until", time.time() + 120)
    monkeypatch.setattr(acct.Account, "signed_in", property(lambda self: True))
    monkeypatch.setattr(ytinfo, "_extract_signed_in", lambda vid, tok: pytest.fail("used the account"))
    with pytest.raises(ytinfo.YtError, match="Try again in"):
        asyncio.run(ytinfo.info("xxxxxxxxxxx"))


def formats(expire: int) -> list[dict]:
    return [{"url": f"https://x/videoplayback?expire={expire}&a=1", "protocol": "https", "vcodec": "avc1", "acodec": "none", "height": 720},
            {"url": f"https://x/videoplayback?expire={expire}&b=1", "protocol": "https", "vcodec": "none", "acodec": "opus"}]  # fmt: skip


def test_a_lookup_is_kept_as_long_as_its_addresses_are_good():
    now = time.time()
    assert ytinfo._good(now - 4 * 3600, {"formats": formats(int(now) + 2 * 3600)})
    assert not ytinfo._good(now, {"formats": formats(int(now) + 600)})
    assert ytinfo._good(now - 1800, {"formats": [{"url": "https://x/no-date"}]})
    assert not ytinfo._good(now - 2 * 3600, {"formats": []})


class FakeYdl:
    def __init__(self, answer):
        self.answer, self.calls = answer, 0

    def extract_info(self, url, download):
        self.calls += 1
        if isinstance(self.answer, Exception):
            raise self.answer
        return self.answer

    def sanitize_info(self, d):
        return d


def test_the_quick_lookup_first_and_the_full_one_when_it_fails(monkeypatch):
    full = FakeYdl({"id": "full", "formats": formats(2_000_000_000)})
    quick = FakeYdl({"id": "quick", "formats": formats(2_000_000_000)})
    monkeypatch.setattr(ytinfo, "_ydl", lambda kind: quick if kind == "quick" else full)
    monkeypatch.setattr(ytinfo, "_quick_off_until", 0.0)
    monkeypatch.setattr(ytinfo, "_quick_misses", 0)
    assert ytinfo._extract("aaaaaaaaaaa")["id"] == "quick" and full.calls == 0
    quick.answer = {"id": "quick", "formats": formats(2_000_000_000)[:1]}  # no sound
    assert ytinfo._extract("aaaaaaaaaaa")["id"] == "full"
    quick.answer = RuntimeError("changed")
    for _ in range(4):
        assert ytinfo._extract("aaaaaaaaaaa")["id"] == "full"
    assert quick.calls == 4  # after three misses in a row it's left alone
