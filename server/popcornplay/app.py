"""FastAPI application."""

from __future__ import annotations

import asyncio
from contextlib import asynccontextmanager

from fastapi import FastAPI
from starlette.middleware.gzip import GZipMiddleware

from . import db, offline, transcode
from .remote import remote
from .config import settings
from .routes import account, admin, core, debug, device, dl, feed, games, library, offline as offline_routes, play, thumb, update


@asynccontextmanager
async def lifespan(app: FastAPI):
    settings.ensure_dirs()
    db.init(settings.db_path)
    cap = db.kv_get("cache_gb")
    if cap:
        settings.cache_cap_bytes = int(float(cap) * 1024**3)
    remote.apply()
    janitor = asyncio.ensure_future(transcode.janitor())
    converter = asyncio.ensure_future(offline.worker())
    yield
    converter.cancel()
    janitor.cancel()
    transcode.stop_all()
    remote.stop()


class ListGZip:
    """Compress thumbnails and lists for the 3DS (about half the bytes over its Wi-Fi), but not
    video segments or downloads, which don't shrink and would only cost time."""

    PATHS = ("/thumb", "/feed", "/search", "/history", "/later", "/channel", "/subscriptions")

    def __init__(self, app) -> None:
        self.app = app
        self.gzip = GZipMiddleware(app, minimum_size=1024, compresslevel=5)

    async def __call__(self, scope, receive, send) -> None:
        if scope["type"] == "http" and scope["path"].startswith(self.PATHS):
            await self.gzip(scope, receive, send)
        else:
            await self.app(scope, receive, send)


def create_app() -> FastAPI:
    # No interactive API docs: with remote access on, this server faces the internet.
    app = FastAPI(title="Popcorn & Play Server", lifespan=lifespan, docs_url=None, redoc_url=None, openapi_url=None)
    for module in (account, admin, core, debug, device, dl, feed, games, library, offline_routes, play, thumb, update):
        app.include_router(module.router)
    app.add_middleware(ListGZip)
    return app


app = create_app()
