"""YouTube account: reading TV-app lists, the feed without an account, and sign-in routes."""

from popcornplay import account as acct


def tile(vid, title, channel, views, age, dur, ctype="TILE_CONTENT_TYPE_VIDEO", watched=None):
    overlays = [{"thumbnailOverlayTimeStatusRenderer": {"text": {"simpleText": dur}}}]
    if watched is not None:
        overlays.append({"thumbnailOverlayResumePlaybackRenderer": {"percentDurationWatched": watched}})
    return {"tileRenderer": {
        "contentId": vid, "contentType": ctype,
        "header": {"tileHeaderRenderer": {"thumbnailOverlays": overlays}},
        "metadata": {"tileMetadataRenderer": {"title": {"simpleText": title}, "lines": [
            {"lineRenderer": {"items": [{"lineItemRenderer": {"text": {"runs": [{"text": channel}]}}}]}},
            {"lineRenderer": {"items": [
                {"lineItemRenderer": {"text": {"simpleText": views}}},
                {"lineItemRenderer": {"text": {"simpleText": "•"}}},
                {"lineItemRenderer": {"text": {"simpleText": age}}}]}}]}},
        "onSelectCommand": {"watchEndpoint": {"videoId": vid}},
        "menu": {"browseEndpoint": {"browseId": "UC" + "a" * 22}},
    }}  # fmt: skip


def test_parse_tiles():
    data = {"contents": {"tvBrowseRenderer": {"content": {"gridRenderer": {
        "items": [tile("aaaaaaaaaaa", "First", "Chan A", "1.2M views", "3 days ago", "12:34", watched=50),
                  tile("bbbbbbbbbbb", "Short", "Chan B", "4K views", "1 hour ago", "0:45", ctype="TILE_CONTENT_TYPE_SHORTS"),
                  tile("aaaaaaaaaaa", "Duplicate", "Chan A", "1 view", "1 day ago", "1:00")],
        "continuations": [{"nextContinuationData": {"continuation": "NEXT"}}]}}}}}  # fmt: skip
    items, token = acct.parse_tiles(data, now=1_000_000)
    assert token == "NEXT"
    assert [i["id"] for i in items] == ["aaaaaaaaaaa", "bbbbbbbbbbb"]
    a = items[0]
    assert a["title"] == "First" and a["channel"] == "Chan A" and a["channel_id"].startswith("UC")
    assert a["views"] == 1_200_000 and a["published"] == 1_000_000 - 3 * 86400
    assert a["duration"] == 754 and a["position"] == 377 and not a["short"]
    assert items[1]["short"]


def test_feed_without_account_or_channels_asks_for_setup(paired):
    r = paired.get("/feed/subscriptions").json()
    assert r["items"] == [] and r["setup"] is True


def test_account_routes(paired, monkeypatch):
    assert paired.get("/account").json()["state"] == "signed_out"

    async def fake_start():
        acct.account.state = "waiting"
        acct.account.user_code = "ABC-DEF-GHI"
        acct.account.expires_at = 9e12
        return acct.account.status()

    monkeypatch.setattr(acct.account, "start", fake_start)
    st = paired.post("/account/signin").json()
    assert st["code"] == "ABC-DEF-GHI" and st["url"].endswith("/device")
    assert paired.post("/account/signout").json()["state"] == "signed_out"
    assert paired.get("/account", headers={"Authorization": "Bearer nope"}).status_code == 401
