"""yt-dlp's updates in the Windows app: wheels from PyPI in <data>/pylib (installer.py)."""

import hashlib
import sys
import time

import httpx
import pytest


@pytest.fixture
def pypi(client, monkeypatch):
    """Stands in for PyPI, with yt-dlp 2026.9.30 and the yt-dlp-ejs it asks for."""
    from popcornplay import installer

    g = {"yt-dlp": "2026.9.30", "pin": "0.8.0", "damaged": False, "asked": []}

    def wheel(name: str, version: str) -> dict:
        file = f"{name.replace('-', '_')}-{version}-py3-none-any.whl"
        sha = hashlib.sha256(file.encode()).hexdigest()
        return {"filename": file, "url": f"https://files.example/{file}", "digests": {"sha256": sha}}

    def answer(request: httpx.Request) -> httpx.Response:
        url = str(request.url)
        g["asked"].append(url)
        if url == "https://pypi.org/pypi/yt-dlp/json":
            info = {"version": g["yt-dlp"], "requires_dist": ["brotli; extra == 'default'", f"yt-dlp-ejs=={g['pin']}; extra == 'default'"]}
            return httpx.Response(200, json={"info": info, "urls": [wheel("yt-dlp", g["yt-dlp"])]})
        if url == f"https://pypi.org/pypi/yt-dlp-ejs/{g['pin']}/json":
            return httpx.Response(200, json={"info": {"version": g["pin"]}, "urls": [wheel("yt-dlp-ejs", g["pin"])]})
        if url.startswith("https://files.example/"):
            return httpx.Response(200, content=b"half" if g["damaged"] else url.rsplit("/", 1)[1].encode())
        return httpx.Response(404)

    real = httpx.Client
    monkeypatch.setattr(installer.httpx, "Client", lambda **kw: real(transport=httpx.MockTransport(answer), **kw))
    monkeypatch.setattr(sys, "path", list(sys.path))
    d = installer.pylib_dir()
    for f in d.glob("*") if d.exists() else []:
        f.unlink()
    return g


def names(d) -> list[str]:
    return sorted(f.name for f in d.glob("*.whl"))


def test_a_newer_one_arrives_while_the_old_one_is_in_use(pypi, monkeypatch):
    from popcornplay import installer

    d = installer.pylib_dir()
    assert "2026.9.30" in installer.update_pylib()
    installer.activate_pylib()
    assert installer.waiting_ytdlp() == "" and installer.update_pylib() == "yt-dlp is up to date"

    pypi.update({"yt-dlp": "2026.10.2", "pin": "0.9.0"})
    with (d / "yt_dlp-2026.9.30-py3-none-any.whl").open("rb"):  # Windows won't delete or replace it now
        assert "2026.10.2" in installer.update_pylib()
        installer.tidy_pylib()
    assert installer.waiting_ytdlp() == "yt_dlp-2026.10.2-py3-none-any.whl"
    assert len(names(d)) == 4  # what's in use stays until the next start

    monkeypatch.setattr(sys, "path", [p for p in sys.path if not p.endswith(".whl")])
    installer.activate_pylib()
    installer.tidy_pylib()
    assert installer.waiting_ytdlp() == ""
    assert names(d) == ["yt_dlp-2026.10.2-py3-none-any.whl", "yt_dlp_ejs-0.9.0-py3-none-any.whl"]


def test_takes_over_wheels_from_before_there_was_a_list(pypi):
    from popcornplay import installer

    d = installer.pylib_dir()
    d.mkdir(parents=True, exist_ok=True)
    for f in ("yt_dlp-2026.9.30-py3-none-any.whl", "yt_dlp-2026.10.2-py3-none-any.whl", "yt_dlp_ejs-0.8.0-py3-none-any.whl",
              "yt_dlp-2026.10.9-py3-none-any.tmp"):  # fmt: skip
        (d / f).write_bytes(b"x")
    installer.activate_pylib()
    installer.tidy_pylib()
    assert [p.rsplit("-", 4)[1] for p in sys.path if "yt_dlp-" in p] and sorted(f.name for f in d.iterdir()) == [
        "yt_dlp-2026.10.2-py3-none-any.whl", "yt_dlp_ejs-0.8.0-py3-none-any.whl"]  # fmt: skip


def test_a_damaged_download_changes_nothing(pypi):
    from popcornplay import installer

    pypi["damaged"] = True
    with pytest.raises(ValueError):
        installer.update_pylib()
    assert not names(installer.pylib_dir()) and not installer.waiting_ytdlp()


def test_restarts_for_it_only_when_no_3ds_is_on(pypi, paired, monkeypatch):
    from popcornplay import db, installer, selfupdate

    restarts = []
    monkeypatch.setattr(selfupdate, "restart", lambda: restarts.append(1))
    monkeypatch.setattr(selfupdate, "_refused", set())
    selfupdate.use_new_ytdlp()
    assert not restarts  # nothing new
    installer.update_pylib()
    with db.connect() as con:
        con.execute("UPDATE devices SET last_seen = ?", (time.time(),))
    selfupdate.use_new_ytdlp()
    assert not restarts
    with db.connect() as con:
        con.execute("UPDATE devices SET last_seen = ?", (time.time() - 3600,))
    selfupdate.use_new_ytdlp()
    assert len(restarts) == 1

    def broken() -> None:
        restarts.append(1)
        raise RuntimeError("it didn't answer")

    monkeypatch.setattr(selfupdate, "restart", broken)
    selfupdate.use_new_ytdlp()
    selfupdate.use_new_ytdlp()
    assert len(restarts) == 2  # it isn't tried over and over
