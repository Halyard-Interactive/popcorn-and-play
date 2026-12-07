"""Away from home: the address gist, retries, and the other games' updates (beacon.py, remote.py, routes/games.py)."""

import hashlib
import json


def test_health_tells_a_paired_3ds_where_to_look(paired, client):
    from popcornplay import db

    db.kv_set("beacon_gist", "a" * 32)
    db.kv_set("beacon_user", "someone")
    body = paired.get("/health").json()
    assert body["beacon"] == "https://gist.githubusercontent.com/someone/" + "a" * 32 + "/raw/softtube.json"


def test_beacon_writes_only_the_address(client, monkeypatch, tmp_path):
    from popcornplay import beacon, db

    calls = []

    class Done:
        returncode, stdout, stderr = 0, "", ""

    monkeypatch.setattr(beacon, "GH", tmp_path / "gh.exe")
    (tmp_path / "gh.exe").write_text("")
    monkeypatch.setattr(beacon, "_gh", lambda *a, **k: calls.append(a) or Done())

    class Now:  # run the background write here
        def __init__(self, target, daemon=None):
            self.target = target

        def start(self):
            self.target()

    monkeypatch.setattr(beacon.threading, "Thread", Now)
    beacon._last = ""
    assert beacon.publish("https://x.trycloudflare.com") is False  # no gist yet
    db.kv_set("beacon_gist", "b" * 32)
    assert beacon.publish("https://x.trycloudflare.com") is True
    args = calls[0]
    assert args[:4] == ("api", "-X", "PATCH", "gists/" + "b" * 32)
    content = json.loads(args[-1].split("=", 1)[1])
    assert set(content) == {"softtube", "at"} and content["softtube"] == "https://x.trycloudflare.com"
    beacon.publish("https://x.trycloudflare.com")
    assert len(calls) == 1  # the same address isn't written twice


def test_remote_retries_with_growing_pauses(client, monkeypatch):
    from popcornplay import db, remote as remote_mod

    r = remote_mod.Remote()
    started = []

    class FakeTimer:
        def __init__(self, wait, fn):
            started.append(wait)
            self.daemon = False

        def start(self):
            pass

        def cancel(self):
            pass

    monkeypatch.setattr(remote_mod.threading, "Timer", FakeTimer)

    def busy():
        raise RuntimeError("Cloudflare is turning new tunnels away for a while")

    monkeypatch.setattr(r, "_start_quick", busy)
    db.kv_set("remote_kind", "cf_quick")
    for _ in range(3):
        r._apply()
    assert started == [120, 240, 480]
    assert r.state == "error" and "trying again" in r.error
    db.kv_set("remote_kind", "off")
    r._apply()
    assert r.state == "off"


def test_games_own_updaters_have_a_second_address(paired, monkeypatch, tmp_path):
    from popcornplay.routes import games

    monkeypatch.setattr(games.Path, "home", lambda: tmp_path)
    pub = tmp_path / ".deedsdice" / "publish"
    pub.mkdir(parents=True)
    cia = b"CIA!" * 1000
    (pub / "ceasedesist.cia").write_bytes(cia)
    (pub / "latest.json").write_text(json.dumps({"build": 2612051110, "version": "0.1.0", "size": len(cia),
                                                  "sha256": hashlib.sha256(cia).hexdigest(), "url": "/ceasedesist.cia"}))
    assert paired.get("/games").status_code == 404  # the app updates only itself: no list of games
    del paired.headers["Authorization"]  # the games have no pairing token
    latest = paired.get("/games/deedsdice/latest.json").json()
    assert latest == {"build": 2612051110, "version": "0.1.0", "sha256": hashlib.sha256(cia).hexdigest(),
                      "size": len(cia), "url": "/games/deedsdice/file"}  # fmt: skip
    part = paired.get(latest["url"], headers={"Range": "bytes=4-7"})
    assert part.status_code == 206 and part.content == b"CIA!"
    assert paired.get("/games/deedsdice/file").content == cia
    (pub / "latest.json").write_text(json.dumps({"build": 1, "size": 5, "sha256": "0" * 64, "url": "/ceasedesist.cia"}))
    assert paired.get("/games/deedsdice/latest.json").status_code == 404  # a size that doesn't match: being published
    assert paired.get("/games/other/file").status_code == 404


def test_new_server_keeps_the_tunnel_an_older_one_left(client, monkeypatch):
    from popcornplay import db, remote as remote_mod

    db.kv_set("remote_url", "https://kept.trycloudflare.com")
    monkeypatch.setattr(remote_mod, "_cloudflared_alive", lambda pid: False)
    monkeypatch.setattr(remote_mod, "_quick_tunnel_pids", lambda port: [4321])
    monkeypatch.setattr(remote_mod, "_answers", lambda url: url == "https://kept.trycloudflare.com")
    r = remote_mod.Remote()
    r._start_quick()
    assert r.url == "https://kept.trycloudflare.com" and r._pid == 4321
    assert db.kv_get("remote_pid", "") == "4321"


def test_a_lost_answer_does_not_cost_the_tunnel(client, monkeypatch):
    from popcornplay import db, remote as remote_mod

    db.kv_set("remote_url", "https://kept.trycloudflare.com")
    db.kv_set("remote_pid", "77")
    said = iter([False, False, True])
    monkeypatch.setattr(remote_mod.time, "sleep", lambda s: None)
    monkeypatch.setattr(remote_mod, "_cloudflared_alive", lambda pid: pid == 77)
    monkeypatch.setattr(remote_mod, "_answers", lambda url: next(said))
    r = remote_mod.Remote()
    r._start_quick()
    assert r.url == "https://kept.trycloudflare.com" and r._pid == 77
    monkeypatch.setattr(remote_mod, "_answers", lambda url: False)
    assert not remote_mod._still_answers("https://gone.trycloudflare.com")
