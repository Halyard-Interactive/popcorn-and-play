import pytest
from fastapi.testclient import TestClient


@pytest.fixture()
def client(tmp_path, monkeypatch):
    from ctrtube.config import settings

    monkeypatch.setattr(settings, "data_dir", tmp_path)
    from ctrtube.app import create_app

    with TestClient(create_app()) as c:
        yield c


@pytest.fixture()
def paired(client):
    from ctrtube import pairing

    code = pairing.new_code()
    r = client.post("/pair", json={"code": code, "name": "test 3DS"})
    assert r.status_code == 200
    token = r.json()["token"]
    client.headers["Authorization"] = f"Bearer {token}"
    return client
