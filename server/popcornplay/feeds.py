"""Channel uploads from YouTube's public RSS feeds (no key, no quota).

Each feed gives the 15 newest uploads with title, channel, publish time and
view count, but no duration. Shorts link to /shorts/<id>, which is how they are
told apart.
"""

from __future__ import annotations

import asyncio
import time
import xml.etree.ElementTree as ET  # for ParseError only

import defusedxml.ElementTree as SafeET
from dataclasses import asdict, dataclass
from datetime import datetime

import httpx

FEED_URL = "https://www.youtube.com/feeds/videos.xml"
NS = {
    "atom": "http://www.w3.org/2005/Atom",
    "yt": "http://www.youtube.com/xml/schemas/2015",
    "media": "http://search.yahoo.com/mrss/",
}
FEED_TTL = 15 * 60

# Shown until the user imports their own subscriptions (milestone 3).
DEMO_CHANNELS = [
    "UCsXVk37bltHxD1rDPwtNM8Q",  # Kurzgesagt
    "UCHnyfMqiRRG1u-2MsSQLbXA",  # Veritasium
    "UCYO_jab_esuFRV4b17AJtAw",  # 3Blue1Brown
    "UCY1kMZp36IQSyNx_9h4mpCg",  # Mark Rober
    "UCLA_DiR1FfKNvjuUpBHmylQ",  # NASA
    "UCBa659QWEk1AI4Tg--mrJ2A",  # Tom Scott
]


@dataclass
class FeedItem:
    id: str
    title: str
    channel: str
    channel_id: str
    published: int
    views: int
    duration: int  # seconds; 0 when unknown (RSS has no duration)
    short: bool

    def to_json(self) -> dict:
        d = asdict(self)
        d.pop("short")
        return d


def parse_feed(xml_text: str) -> list[FeedItem]:
    root = SafeET.fromstring(xml_text)
    items: list[FeedItem] = []
    for entry in root.findall("atom:entry", NS):
        vid = entry.findtext("yt:videoId", default="", namespaces=NS)
        if not vid:
            continue
        link = entry.find("atom:link[@rel='alternate']", NS)
        href = link.get("href", "") if link is not None else ""
        stats = entry.find("media:group/media:community/media:statistics", NS)
        published = entry.findtext("atom:published", default="", namespaces=NS)
        try:
            ts = int(datetime.fromisoformat(published).timestamp())
        except ValueError:
            ts = 0
        items.append(
            FeedItem(
                id=vid,
                title=entry.findtext("atom:title", default="", namespaces=NS).strip(),
                channel=entry.findtext("atom:author/atom:name", default="", namespaces=NS).strip(),
                channel_id=entry.findtext("yt:channelId", default="", namespaces=NS),
                published=ts,
                views=int(stats.get("views", "0")) if stats is not None else 0,
                duration=0,
                short="/shorts/" in href,
            )
        )
    return items


class FeedCache:
    """Per-channel cache with a small concurrency limit, as the brief asks."""

    def __init__(self, ttl: int = FEED_TTL, concurrency: int = 4) -> None:
        self.ttl = ttl
        self._sem = asyncio.Semaphore(concurrency)
        self._cache: dict[str, tuple[float, list[FeedItem]]] = {}

    async def channel(self, client: httpx.AsyncClient, channel_id: str, force: bool = False) -> list[FeedItem]:
        hit = self._cache.get(channel_id)
        if hit and not force and time.time() - hit[0] < self.ttl:
            return hit[1]
        async with self._sem:
            try:
                r = await client.get(FEED_URL, params={"channel_id": channel_id}, timeout=10)
                r.raise_for_status()
                items = parse_feed(r.text)
            except (httpx.HTTPError, ET.ParseError):
                # Keep serving stale data through YouTube's feed hiccups.
                return hit[1] if hit else []
        self._cache[channel_id] = (time.time(), items)
        return items

    def invalidate_merge(self) -> None:
        """Subscriptions changed. Per-channel entries stay valid; merging is cheap."""

    async def merged(self, channel_ids: list[str], hide_shorts: bool = True, force: bool = False) -> list[FeedItem]:
        async with httpx.AsyncClient(headers={"User-Agent": "popcornplay-server"}) as client:
            per = await asyncio.gather(*(self.channel(client, c, force) for c in channel_ids))
        seen: set[str] = set()
        out: list[FeedItem] = []
        for item in sorted((i for lst in per for i in lst), key=lambda i: i.published, reverse=True):
            if item.id in seen or (hide_shorts and item.short):
                continue
            seen.add(item.id)
            out.append(item)
        return out


feed_cache = FeedCache()
