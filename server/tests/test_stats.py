"""The stats the 3DS shows and gives achievements for."""

from datetime import datetime, timedelta

from popcornplay import db, library, stats


def video(i: int, channel: str = "Chan", duration: int = 600) -> dict:
    return {"id": f"vid{i:08d}", "title": f"Video {i}", "channel": channel, "channel_id": "UC" + channel.ljust(22, "x")[:22],
            "duration": duration, "views": 1, "published": 1700000000}  # fmt: skip


def play(v: dict, at: datetime, seconds: float, quality: str = "std", away: bool = False) -> None:
    pid = library.record_play(v, 1, quality, away)
    library.add_watched(pid, seconds)
    with db.connect() as con:
        con.execute("UPDATE plays SET started_at = ? WHERE id = ?", (int(at.timestamp()), pid))


def test_nothing_watched_yet(paired):
    d = paired.get("/stats").json()
    assert d["seconds"] == 0 and d["videos"] == 0 and d["top_video"] is None and d["top_creator"] is None
    assert d["last7"] == [0] * 7


def test_counts(paired):
    now = datetime(2026, 3, 11, 20, 0)
    play(video(1), now - timedelta(days=3), 600)  # to the end
    play(video(1), now - timedelta(days=2), 500)  # again, to the end
    play(video(2), now - timedelta(days=2), 10)  # hardly looked at: not a video watched
    play(video(3, "Other", 4000), now - timedelta(days=1), 3990, "audio", True)
    play(video(4, "Other"), datetime(2026, 3, 11, 1, 30), 300)  # after midnight
    play(video(5, "Third"), datetime(2026, 3, 11, 6, 0), 130)  # before seven
    play(video(6, "Third"), now - timedelta(days=40), 60)
    d = stats.summary(now.timestamp())
    assert d["seconds"] == 600 + 500 + 10 + 3990 + 300 + 130 + 60
    assert d["videos"] == 5 and d["finished"] == 3 and d["longest_s"] == 4000
    assert d["creators"] == 3 and d["fan"] == 2 and d["again"] == 2
    assert d["night"] == 1 and d["early"] == 1
    assert d["audio_s"] == 3990 and d["away_s"] == 3990
    assert d["best_day_s"] == 3990 and d["today_s"] == 430 and d["days"] == 5
    assert d["best_run"] == 4 and d["run"] == 4
    assert d["last7"] == [0, 0, 0, 600, 510, 3990, 430] and d["week_s"] == sum(d["last7"])
    assert d["top_video"]["id"] == video(3)["id"] and d["top_creator"] == {"name": "Other", "seconds": 4290, "videos": 2}


def test_a_run_ends_after_a_day_without(paired):
    now = datetime(2026, 3, 11, 20, 0)
    for k in (5, 4, 3):
        play(video(k), now - timedelta(days=k), 100)
    d = stats.summary(now.timestamp())
    assert d["best_run"] == 3 and d["run"] == 0


def test_clearing_the_history_keeps_the_stats(paired):
    play(video(1), datetime.now(), 600)
    assert paired.post("/history/clear").status_code == 200
    assert paired.get("/stats").json()["videos"] == 1
