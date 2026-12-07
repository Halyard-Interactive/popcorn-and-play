import pytest
from fastapi.testclient import TestClient


@pytest.fixture(autouse=True)
def no_real_tunnels(monkeypatch):
    """Tests never start a real cloudflared (it would reach the live server on this PC)."""
    from popcornplay import remote

    monkeypatch.setattr(remote, "cloudflared_exe", lambda: None)


@pytest.fixture()
def client(tmp_path, monkeypatch):
    from popcornplay.config import settings

    monkeypatch.setattr(settings, "data_dir", tmp_path)
    from popcornplay.app import create_app

    from popcornplay import remote

    # Starting up looks at the tunnels in a thread of its own, which would race with the tests about them.
    with monkeypatch.context() as m:
        m.setattr(remote.remote, "apply", lambda *a, **k: None)
        c = TestClient(create_app())
        c.__enter__()
    try:
        yield c
    finally:
        c.__exit__(None, None, None)


@pytest.fixture()
def paired(client):
    from popcornplay import pairing

    code = pairing.new_code()
    r = client.post("/pair", json={"code": code, "name": "test 3DS"})
    assert r.status_code == 200
    token = r.json()["token"]
    client.headers["Authorization"] = f"Bearer {token}"
    return client
