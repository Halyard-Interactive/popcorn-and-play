"""Data made under the app's earlier name (SoftTube) carries on under the new one."""

import sqlite3


def test_old_database_is_taken_over(tmp_path):
    from popcornplay import db

    before = db._db_path
    old = sqlite3.connect(tmp_path / "ctrtube.db")
    old.execute("PRAGMA journal_mode=WAL")
    db_file = tmp_path / "popcornplay.db"
    try:
        for i, sql in enumerate(db.MIGRATIONS, start=1):
            old.executescript(sql)
            old.execute(f"PRAGMA user_version = {i}")
        old.execute("INSERT INTO devices(token, name, created_at) VALUES('t', 'My 3DS', 1)")
        old.commit()
        old.close()
        db.init(db_file)
        with db.connect() as con:
            assert con.execute("SELECT name FROM devices").fetchone()["name"] == "My 3DS"
        assert not (tmp_path / "ctrtube.db").exists()
        # A later start leaves the new one alone, even if an old one shows up again.
        (tmp_path / "ctrtube.db").write_bytes(b"not a database")
        db.init(db_file)
        with db.connect() as con:
            assert con.execute("SELECT COUNT(*) FROM devices").fetchone()[0] == 1
    finally:
        db._db_path = before


def test_old_install_codes_still_work(client, monkeypatch, tmp_path):
    from popcornplay.routes import dl

    (tmp_path / "popcornplay.cia").write_bytes(b"CIA")
    monkeypatch.setattr(dl, "client_dir", lambda: tmp_path)
    assert client.get("/dl/ctrtube.cia").content == b"CIA"
    assert client.get("/dl/popcornplay.cia").content == b"CIA"
