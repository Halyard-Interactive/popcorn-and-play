"""The PC app's updates from GitHub releases (selfupdate.py)."""

import hashlib
import json
import time

import httpx
import pytest

EXE = b"MZ" + b"new program" * 5000


@pytest.fixture
def github(client, monkeypatch, tmp_path):
    """Stands in for GitHub. Change g["info"] and g["exe"] to change what it serves."""
    from popcornplay import selfupdate
    from popcornplay.config import settings

    g = {"exe": EXE, "asked": [], "info": {
        "version": "99.1.0", "tag": "v99.1.0", "notes": "Better.",
        "app": {"file": "PopcornPlay.cia", "build": 1, "size": 1, "sha256": "0" * 64},
        "server": {"file": "PopcornPlayServer.exe", "size": len(EXE), "sha256": hashlib.sha256(EXE).hexdigest()}}}  # fmt: skip

    def answer(request: httpx.Request) -> httpx.Response:
        url = str(request.url)
        g["asked"].append(url)
        if url == selfupdate.LATEST:
            return httpx.Response(200, content=json.dumps(g["info"]))
        if url == f"{selfupdate.RELEASES}/download/{g['info']['tag']}/{g['info']['server']['file']}":
            return httpx.Response(200, content=g["exe"])
        return httpx.Response(404)

    monkeypatch.setattr(selfupdate, "_client", lambda: httpx.Client(transport=httpx.MockTransport(answer)))
    monkeypatch.setattr(selfupdate, "FROZEN", True)
    monkeypatch.setattr(settings, "data_dir", tmp_path)
    monkeypatch.setattr(selfupdate, "swap", None)
    selfupdate.status.update(state="idle", version="", notes="", error="", progress=0.0)
    return g


def test_versions_compare_as_numbers():
    from popcornplay.selfupdate import newer

    assert newer("1.10.0", "1.9.2") and newer("2.0", "1.99.9")
    assert not newer("1.0.0", "1.0.0") and not newer("0.13.0", "1.0.0")


def test_fetches_checks_and_swaps(github, monkeypatch):
    from popcornplay import selfupdate

    swapped = []
    monkeypatch.setattr(selfupdate, "swap", lambda path, version: swapped.append((path.read_bytes(), version)))
    monkeypatch.setattr(selfupdate, "in_use", lambda: False)
    selfupdate.run(install=False)
    assert swapped == [(EXE, "99.1.0")] and selfupdate.status["state"] == "restarting"


def test_waits_while_a_3ds_is_on(github, monkeypatch, paired):
    from popcornplay import db, selfupdate

    swapped = []
    monkeypatch.setattr(selfupdate, "swap", lambda *a: swapped.append(a))
    with db.connect() as con:
        con.execute("UPDATE devices SET last_seen = ?", (int(time.time()),))
    selfupdate.run(install=False)
    assert not swapped and selfupdate.status["state"] == "ready"  # fetched, for a quiet moment
    selfupdate.run(install=True)  # the dashboard's button doesn't wait
    assert len(swapped) == 1
    assert sum(u.endswith(".exe") for u in github["asked"]) == 1  # and doesn't download it twice


def test_damaged_or_odd_files_are_refused(github, monkeypatch, tmp_path):
    from popcornplay import selfupdate

    swapped = []
    monkeypatch.setattr(selfupdate, "swap", lambda *a: swapped.append(a))
    github["exe"] = EXE[:-1] + b"X"
    selfupdate.run(install=True)
    assert selfupdate.status["state"] == "failed" and "damaged" in selfupdate.status["error"]
    assert not list((tmp_path / "update").iterdir())
    github["exe"] = EXE
    for bad in ("../../other/repo/evil.exe", "https://example.com/evil.exe", "a b.exe", ".exe"):
        github["info"]["server"]["file"] = bad
        selfupdate.run(install=True)
        assert selfupdate.status["state"] == "failed"
    assert not swapped and all(u.startswith(selfupdate.RELEASES) for u in github["asked"])


def test_same_version_and_off_do_nothing(github, monkeypatch):
    from popcornplay import __version__, db, selfupdate

    db.kv_set("self_update", "0")
    selfupdate.run(install=False)
    assert selfupdate.status["state"] == "available"  # only offered
    github["info"]["version"] = __version__
    selfupdate.run(install=True)
    assert selfupdate.status["state"] == "current"
    db.kv_set("self_update", "1")


def test_a_new_version_that_wont_start_is_reported(github, monkeypatch):
    from popcornplay import selfupdate

    def broken(*a):
        raise RuntimeError("no answer")

    monkeypatch.setattr(selfupdate, "swap", broken)
    selfupdate.run(install=True)
    assert selfupdate.status["state"] == "failed" and "carries on" in selfupdate.status["error"]
