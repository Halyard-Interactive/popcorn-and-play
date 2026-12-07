from popcornplay.feeds import parse_feed

SAMPLE = """<?xml version="1.0" encoding="UTF-8"?>
<feed xmlns:yt="http://www.youtube.com/xml/schemas/2015" xmlns:media="http://search.yahoo.com/mrss/" xmlns="http://www.w3.org/2005/Atom">
 <title>Chan</title>
 <entry>
  <yt:videoId>aaaaaaaaaaa</yt:videoId>
  <yt:channelId>UCxxxxxxxxxxxxxxxxxxxxxx</yt:channelId>
  <title>Long video</title>
  <link rel="alternate" href="https://www.youtube.com/watch?v=aaaaaaaaaaa"/>
  <author><name>Chan</name></author>
  <published>2026-12-03T15:00:01+00:00</published>
  <media:group><media:community><media:statistics views="1234"/></media:community></media:group>
 </entry>
 <entry>
  <yt:videoId>bbbbbbbbbbb</yt:videoId>
  <yt:channelId>UCxxxxxxxxxxxxxxxxxxxxxx</yt:channelId>
  <title>A short</title>
  <link rel="alternate" href="https://www.youtube.com/shorts/bbbbbbbbbbb"/>
  <author><name>Chan</name></author>
  <published>2026-12-02T15:00:01+00:00</published>
 </entry>
</feed>"""


def test_parse_feed():
    items = parse_feed(SAMPLE)
    assert [i.id for i in items] == ["aaaaaaaaaaa", "bbbbbbbbbbb"]
    assert items[0].views == 1234 and items[0].channel == "Chan" and not items[0].short
    assert items[0].published == 1796310001  # 2026-12-03T15:00:01Z
    assert items[1].short is True
    assert "short" not in items[0].to_json()
