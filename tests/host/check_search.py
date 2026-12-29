#!/usr/bin/env python3
"""Search shortcuts with live results and saved queries. Needs make host fixtures."""
from contextlib import closing
from pathlib import Path
import re
import sqlite3
import tempfile

from check_track_swipe import N, Rig, queue


def check_jump(rig, recent):
    # "n" matches Ann, One, Mine and every Song. A recent query closes the keyboard.
    rig.prefs("search.recent=n" if recent else "")
    query = "tapon n" if recent else "tap 336 670"
    out = rig.run("go search", "wait 500", query, "wait 500", "dumpg", "tapon Tracks",
                  "wait 300", "dumpg", "tap 440 84", "wait 300", "dumpg")
    before, jumped, cleared, _ = re.sub(r"#[0-9a-fA-F]{6} |#", "", out).split("dumpg: end")
    assert "tapon: none" not in out and " ARTISTS\n" in before and " Tracks\n" in before, out
    # Album and playlist text clear their artwork, while artists and songs use the margin.
    assert re.search(r"^dumpg: 24 .* Ann$", before, re.M), out
    for title in ("One", "Mine"):
        assert re.search(rf"^dumpg: 106 .* {title}$", before, re.M), out
    first = re.search(r"dumpg: 24 (\d+) .* Song 00$", jumped, re.M)
    assert first and 120 <= int(first[1]) < 200, out
    assert " Tracks\n" not in cleared and " Song 00\n" not in cleared, out
    if recent:
        assert " RECENT\n" in cleared and " Clear\n" in cleared, out


def check_play_from_results(rig):
    rig.prefs()
    out = rig.run("go search", "wait 500", "tap 336 670", "wait 500", "tapon Tracks",
                  "wait 300", "tap 180 260", "wait 400", "queue")
    assert f"play: {N} files from 1" in out and queue(out) == list(range(N)), out


def check_artist_match(rig):
    rig.prefs("search.recent=ann")
    out = rig.run("go search", "wait 500", "tapon ann", "wait 500", "dumpg")
    # A song found by artist should show why it matched.
    assert re.search(r"#[0-9a-fA-F]{6} Ann# · One", out), out


def check_short_jump(rig):
    # With only two tracks the list fits the full screen, but not the keyboard viewport.
    db_path = rig.base / "db/library.db"
    saved = db_path.read_bytes()
    try:
        with closing(sqlite3.connect(db_path)) as db:
            with db:
                db.execute("DELETE FROM tracks WHERE number > 2")
        rig.prefs()
        out = rig.run("go search", "wait 500", "tap 336 670", "wait 500", "tapon Tracks",
                      "wait 300", "dumpg")
    finally:
        db_path.write_bytes(saved)
    plain = re.sub(r"#[0-9a-fA-F]{6} |#", "", out)
    last = re.search(r"dumpg: \d+ (\d+) \d+ (\d+) Song 01$", plain, re.M)
    assert last and int(last[1]) + int(last[2]) <= 470, out


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as base:
        rig = Rig(Path(base))
        for recent in (False, True):
            check_jump(rig, recent)
        check_artist_match(rig)
        check_play_from_results(rig)
        check_short_jump(rig)
    print("Search jumps to tracks with the keyboard up or down and resets on clear")
