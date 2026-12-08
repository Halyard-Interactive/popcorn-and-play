from popcornplay import pairing


def test_health_is_open_and_reports_versions(client):
    r = client.get("/health")
    assert r.status_code == 200
    body = r.json()
    assert body["app"] == "popcornplay" and body["name"] == "ctrtube"  # older 3DS apps look for the second
    assert body["api"] == 1
    assert body["paired"] is False
    assert "ytdlp" in body and "ffmpeg" in body and "deno" in body


def test_health_says_paired_with_token(paired):
    assert paired.get("/health").json()["paired"] is True


def test_protected_routes_need_a_token(client):
    assert client.get("/feed/subscriptions").status_code == 401
    assert client.get("/thumb/test").status_code == 401
    client.headers["Authorization"] = "Bearer nope"
    assert client.get("/thumb/test").status_code == 401


def test_pair_rejects_wrong_code_and_locks_after_five(client):
    code = pairing.new_code()
    wrong = f"{(int(code) + 1) % 1_000_000:06d}"
    for _ in range(pairing.MAX_ATTEMPTS):
        assert client.post("/pair", json={"code": wrong}).status_code == 403
    # The right code no longer works once the limit is hit.
    assert client.post("/pair", json={"code": code}).status_code == 403


def test_pair_code_is_single_use(client):
    code = pairing.new_code()
    assert client.post("/pair", json={"code": code}).status_code == 200
    assert client.post("/pair", json={"code": code}).status_code == 403


def test_pair_validates_shape(client):
    assert client.post("/pair", json={"code": "12ab56"}).status_code == 422


def test_debug_endpoints_accept_posts_without_token(client, tmp_path):
    assert client.post("/debug/log", content=b"hello\nworld\n").status_code == 200
    assert client.post("/debug/stats", json={"fps": 60, "hist": [1, 2]}).status_code == 200
    assert client.post("/debug/report", json={"cpu_mhz": 804}).status_code == 200
    assert (tmp_path / "logs" / "device.log").read_text().count("\n") == 2
    assert client.post("/debug/stats", content=b"{not json").status_code == 400
    assert client.post("/debug/log", content=b"x" * (65 * 1024)).status_code == 413


def test_debug_tail_needs_token(client):
    assert client.get("/debug/tail").status_code == 401


def test_thumb_test_pattern(paired):
    from popcornplay import thumbs

    r = paired.get("/thumb/test", params={"w": 96, "h": 54})
    assert r.status_code == 200
    blob = r.content
    assert blob[:4] == b"CTX2"
    img = thumbs.unbake(blob)
    assert img.size == (96, 54)
    # red top-left, white bottom-right survive the round trip
    assert img.getpixel((6, 1))[0] > 240 and img.getpixel((6, 1))[1] < 10
    assert min(img.getpixel((94, 52))) > 240


def test_thumb_rejects_bad_id(paired):
    assert paired.get("/thumb/not-an-id").status_code == 400


def test_dl_serves_only_known_files(client):
    assert client.get("/dl/popcornplay.db").status_code == 404
    assert client.get("/dl/..%2Fserver%2Fdata%2Fpopcornplay.db").status_code == 404
    r = client.get("/dl/popcornplay.3dsx")
    assert r.status_code in (200, 404)  # 404 until the client is built


def test_thumbs_batch(paired):
    import struct

    r = paired.get("/thumbs", params={"items": "test.96.54.0,test.64.36.1"})
    assert r.status_code == 200
    body, pos, got = r.content, 0, []
    while pos < len(body):
        status, vid, n = struct.unpack_from("<B11sI", body, pos)
        pos += 16
        got.append((status, vid.rstrip(b"\0"), body[pos : pos + 4]))
        pos += n
    assert got == [(0, b"test", b"CTX2"), (0, b"test", b"CTX2")]


def test_thumbs_batch_validates(paired):
    assert paired.get("/thumbs", params={"items": "bad"}).status_code == 400
    assert paired.get("/thumbs", params={"items": ",".join(["test.96.54.0"] * 25)}).status_code == 400
    assert paired.get("/thumbs", params={"items": "test.9999.54.0"}).status_code == 400


def test_screenshot_flow(client, tmp_path):
    import struct

    # Asked for from this machine, the next stats reply carries the command once.
    assert client.post("/debug/want-shot").status_code == 200
    assert client.post("/debug/stats", json={"fps": 60}).json().get("cmd") == "shot"
    assert "cmd" not in client.post("/debug/stats", json={"fps": 60}).json()
    # A 240x400 + 240x320 RGBA8 upload becomes one 400x480 PNG (top over bottom).
    top = bytes(240 * 400 * 4)
    bot = bytes(240 * 320 * 4)
    body = b"SHT1" + struct.pack("<HHHH", 240, 400, 240, 320) + top + bot
    r = client.post("/debug/shot", content=body)
    assert r.status_code == 200
    from PIL import Image

    img = Image.open(tmp_path / "logs" / "shots" / "latest.png")
    assert img.size == (400, 480)
    assert client.post("/debug/shot", content=b"SHT1" + bytes(8)).status_code == 400


def test_update_needs_token(client):
    assert client.get("/update").status_code == 401
    assert client.get("/update/cia").status_code == 401


def test_video_extras_arrive_after_play(paired, monkeypatch):
    """Play no longer waits long for the account's view and SponsorBlock; the 3DS asks for them after."""
    from popcornplay.routes import play as play_routes

    async def fake_extras(video_id, skips):
        return None, [[20.0, 32.0, "sponsor"]] if skips else []

    monkeypatch.setattr(play_routes, "_extras", fake_extras)
    play_routes._extras_tasks.clear()
    r = paired.get("/video/abcdefghijk/extras", params={"sb": 1})
    assert r.status_code == 200
    body = r.json()
    assert body["skips"] == [[20.0, 32.0, "sponsor"]] and body["like"] == "" and body["saved"] is False
    assert paired.get("/video/abcdefghijk/extras", params={"sb": 0}).json()["skips"] == []
    assert play_routes.EXTRAS_WAIT < 0.5


def test_prepare_counts_nothing_until_start(paired, monkeypatch):
    """Playback+ gets a video ready before Play: no history entry until /play/{sid}/start."""
    from types import SimpleNamespace

    from popcornplay import library, transcode, ytinfo
    from popcornplay.routes import play as play_routes

    info = {"id": "abcdefghijk", "title": "Ready", "duration": 60, "channel": "C", "channel_id": "UC1"}

    class FakeSession:
        id = "sess1"
        video_id = "abcdefghijk"
        duration, segments, profile_name, vis, fps, audio_lang = 60.0, 15, "std", (400, 225), 30, ""
        profile = SimpleNamespace(maxrate=700_000, abr=128)
        play_id = 0

        def note_position(self, pos):
            return 0.0

        steps = ["low", "std"]

        def step(self, name):
            return self

        async def _ensure_run(self, seg):
            return None

    fake = FakeSession()

    async def fake_open(video_id, quality, lang=""):
        return fake, info

    async def no_claim(*a):
        return None

    async def fake_info(video_id):
        return info

    async def fake_extras(video_id, skips):
        return None, []

    plays = []
    monkeypatch.setattr(transcode, "claim", no_claim)
    monkeypatch.setattr(transcode, "open_session", fake_open)
    monkeypatch.setattr(transcode, "session", lambda sid: fake if sid == "sess1" else None)
    monkeypatch.setattr(ytinfo, "info", fake_info)
    monkeypatch.setattr(ytinfo, "cached", lambda vid: info)
    monkeypatch.setattr(play_routes, "_extras", fake_extras)
    monkeypatch.setattr(library, "record_play", lambda det, device=0, quality="", away=False: plays.append(det["id"]) or 7)
    warmed = []
    monkeypatch.setattr(ytinfo, "warm", warmed.append)
    play_routes._extras_tasks.clear()

    r = paired.post("/play/abcdefghijk", params={"quality": "std", "prepare": 1, "next": "bbbbbbbbbbb"})
    assert r.status_code == 200 and r.json()["session"] == "sess1"
    assert warmed == ["bbbbbbbbbbb"]  # the one after it in the list is looked up too
    assert plays == [] and fake.play_id == 0
    assert paired.post("/play/sess1/start", params={"position": 12}).status_code == 200
    assert plays == ["abcdefghijk"] and fake.play_id == 7
    assert paired.post("/play/sess1/start", params={"position": 12}).status_code == 200
    assert plays == ["abcdefghijk"]  # counted once
    assert paired.post("/play/gone/start").status_code == 410
