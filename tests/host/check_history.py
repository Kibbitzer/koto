#!/usr/bin/env python3
"""Playing From returns to the History list that started playback."""
from pathlib import Path
import sqlite3
import tempfile

from check_track_swipe import Rig


def check_history(rig, title, song):
    out = rig.run("go library", "wait 500", "tap 367 155", "wait 450", f"tapon {title}",
                  "wait 600", f"tapon {song}", "wait 500", "go library", "wait 500",
                  "np", "wait 650", "dumpg", "tap 240 40", "wait 800", "dumpg")
    playing, history, _ = out.split("dumpg: end")
    assert "tapon: none" not in out and "play: 7 files from 0" in playing, out
    assert " PLAYING FROM\n" in playing and f" {title}\n" in playing, out
    assert " PLAYING FROM\n" not in history and f" {title}\n" in history, out
    assert all(f" Song {i:02}\n" in history for i in range(7)), out


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as base:
        rig = Rig(Path(base))
        with sqlite3.connect(rig.base / "db/user.db") as db:
            db.executemany("INSERT INTO plays(path, count, last) VALUES(?, ?, ?)",
                           [(f"m/{i:02}.flac", i + 1, 1000 - i) for i in range(7)])
        check_history(rig, "Recent tracks", "Song 00")
        check_history(rig, "Most played tracks", "Song 06")
    print("Playing From opens Recent tracks and Most played tracks")
