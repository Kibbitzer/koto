#!/usr/bin/env python3
"""Change sort and filters in one pop-up, then clear only the filters."""
from pathlib import Path
import sqlite3
import tempfile

from check_favourites import FAV_ALBUMS, FAV_TRACKS, Rig


def check_menu(rig, page, label, key):
    opened = [f"go {page}", "wait 500", "tap 444 86", "wait 400"]
    rig.ini.write_text("setup.done=1\n")
    out = rig.run(*opened, "sheettap Reset", f"sheettap {label}", "wait 300",
                  "sheettap Favourites only", "wait 300", "sheettap Reset", "wait 500")
    assert [line for line in out.splitlines() if line.startswith("sheettap:")] == [
        "sheettap: none", "sheettap: ok", "sheettap: ok", "sheettap: ok"], out
    saved = rig.ini.read_text().splitlines()
    assert f"{page}.sort={key}" in saved and f"{page}.favourites=0" in saved, saved

    rig.ini.write_text(f"setup.done=1\n{page}.genre=rock\n{page}.sort={key}\n")
    out = rig.run(*opened, "sheettap Reset", "wait 500")
    assert "sheettap: ok" in out, out
    saved = rig.ini.read_text().splitlines()
    assert f"{page}.sort={key}" in saved and f"{page}.genre=rock" not in saved, saved


def check_stays_open(rig):
    """Playlists' sort and Files' switch take a second tap in the same opening."""
    for page, taps, saved in (("playlists", ("Recently played", "Recently changed"), "playlists.sort=changed"),
                              ("files", ("Show hidden files",) * 2, "files.hidden=0")):
        rig.ini.write_text("setup.done=1\n")
        out = rig.run(f"go {page}", "wait 500", "tap 444 86", "wait 400",
                      *[line for t in taps for line in (f"sheettap {t}", "wait 500")])
        assert out.count("sheettap: ok") == 2, f"{page}: {out}"
        assert saved in rig.ini.read_text().splitlines(), f"{page}: {rig.ini.read_text()}"


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as base:
        rig = Rig(Path(base))
        rig.favourites(FAV_TRACKS, FAV_ALBUMS)
        with sqlite3.connect(rig.db) as db:
            db.execute("UPDATE tracks SET genre = 'Rock', genre_key = 'rock' WHERE album_id = 1")
            db.execute("INSERT INTO genres VALUES('rock', 'Rock', 1)")
        check_menu(rig, "tracks", "Recently added", "recent")
        check_menu(rig, "albums", "Year", "year")
        check_menu(rig, "artists", "Most albums", "albums")
        check_stays_open(rig)
    print("sort and filters: ok")
