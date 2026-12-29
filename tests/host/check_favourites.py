#!/usr/bin/env python3
"""The Favourites page's two sides (needs `make host fixtures`): the tabs that are its title, what the bar says, which side a visit and Back show, what Play
and Shuffle queue from each, and what an empty side says."""
import os
from pathlib import Path
import re
import sqlite3
import subprocess
import tempfile

REPO = Path(__file__).resolve().parents[2]
BIN = REPO / "build/host/koto"
SONG = REPO / "build/fixtures/album_1.flac"
HEART = "tap 300 155"  # in Library's bar
ALBUMS, PER = 20, 3
PLAY_Y = 118  # wallhdr.c with no covers: the tabs at 8, the line under them, the buttons
UNDO = (430, 664)  # the button, in the toast over the mini player
FAV_ALBUMS = [3, 1, 4]  # newest first, as the songs
FAV_TRACKS = [(2, 1), (5, 2)]  # album, number: newest first


class Rig:
    def __init__(self, base):
        self.base, self.lib, self.db = base, base / "lib", base / "db/library.db"
        self.lib.mkdir()
        (base / "state").mkdir()
        self.ini = base / "state/settings.ini"
        self.ini.write_text("setup.done=1\n")
        self.env = {k: v for k, v in os.environ.items() if not k.startswith("R1_")}
        self.env.update(SDL_VIDEODRIVER="dummy", R1_PCM="null", R1_KEYS="/nonexistent", R1_NO_AUTOSCAN="1",
                        R1_NO_REEXEC="1", R1_STATE_DIR=str(base / "state"), R1_LIBRARY_ROOT=str(self.lib),
                        R1_LIBRARY_DB=str(self.db), R1_VERIFY=str(base / "verify.txt"))
        self.run("wait 100")  # makes the databases
        con = sqlite3.connect(self.db)
        con.execute("INSERT INTO artists(id, name, name_key, tracks, albums) VALUES(1, 'Ann', 'ann', ?, ?)", (ALBUMS * PER, ALBUMS))
        for a in range(1, ALBUMS + 1):
            (self.lib / f"a{a}").mkdir()
            con.execute("INSERT INTO albums(id, identity, title, title_key, artist, artist_key, artist_id, tracks)"
                        " VALUES(?1, 'id' || ?1, 'Album ' || ?1, 'album ' || ?1, 'Ann', 'ann', 1, ?2)", (a, PER))
            for n in range(1, PER + 1):
                (self.lib / f"a{a}/{n}.flac").symlink_to(SONG)
                con.execute("INSERT INTO tracks(path, folder, mtime, size, title, artist, album_artist, album, genre, disc,"
                            " number, year, duration_ms, rate, bits, channels, codec, kbps, is_book, cover_offset,"
                            " cover_length, cover_mime, title_key, album_id, artist_id, seen)"
                            " VALUES(?1, ?2, 1, 1, ?3, 'Ann', 'Ann', ?4, '', 1, ?5, 2000, 60000, 44100, 16, 2, 'FLAC', 900,"
                            " 0, 0, 0, '', ?3, ?6, 1, 1)", (f"a{a}/{n}.flac", f"a{a}", f"Song {a}-{n}", f"Album {a}", n, a))
        con.commit()
        con.close()

    def favourites(self, tracks, albums):
        con = sqlite3.connect(self.db.parent / "user.db")
        con.execute("DELETE FROM favourites")
        con.execute("DELETE FROM favourite_albums")
        con.executemany("INSERT INTO favourites(path, added) VALUES(?, ?)", [(f"a{a}/{n}.flac", 100 - i) for i, (a, n) in enumerate(tracks)])
        con.executemany("INSERT INTO favourite_albums(identity, added) VALUES(?, ?)", [(f"id{a}", 100 - i) for i, a in enumerate(albums)])
        con.commit()
        con.close()

    def run(self, *lines):
        (self.base / "verify.txt").write_text("\n".join(["wait 300", *lines, "quit"]) + "\n")
        r = subprocess.run([str(BIN)], env=self.env, text=True, capture_output=True, timeout=60)
        out = r.stdout + r.stderr
        assert r.returncode == 0, out[-3000:]
        return out


OPEN = ["go library", "wait 400", HEART, "wait 900"]
DUMP = ["dump", "depth"]


def dumps(out):
    parts = re.split(r"^depth: .*$", out, flags=re.M)[:-1]
    return [set(re.findall(r"^dump: -?\d+ (.*)$", p, re.M)) for p in parts]


def queued(out):
    return [tuple(map(int, m)) for m in re.findall(r"^queued: \d+ .*/a(\d+)/(\d+)\.flac$", out, re.M)]


def main():
    with tempfile.TemporaryDirectory(prefix="r1fav-") as tmp:
        rig = Rig(Path(tmp))
        rig.favourites(FAV_TRACKS, FAV_ALBUMS)
        whole = [(a, n) for a in FAV_ALBUMS for n in range(1, PER + 1)]

        tracks, albums, album, back = dumps(rig.run(
            *OPEN, *DUMP, "tapon Albums", "wait 500", *DUMP, "tapon Album 4", "wait 1000", *DUMP, "back", "wait 1000", *DUMP))
        assert {"Song 2-1", "Song 5-2"} <= tracks and "Album 1" not in tracks, tracks
        assert any(t.startswith("2 tracks") for t in tracks), tracks
        assert {"Album 1", "Album 3", "3 albums"} <= albums and not {"Album 2", "Song 2-1"} & albums, albums
        assert "Song 4-1" in album, album
        assert {"Album 4", "Favourite albums"} <= back and "Song 2-1" not in back, back  # scrolled as it was left
        print("ok: the heart opens the tracks; the switch shows the albums, and Back from one of them does too")

        assert "favourites.side=albums" in rig.ini.read_text()
        first, second = dumps(rig.run(*OPEN, *DUMP, "tapon Tracks", "wait 500", *DUMP))
        assert "3 albums" in first and "Song 2-1" in second and "Album 1" not in second, (first, second)
        print("ok: the side used last is the one it opens on")

        out = rig.run(*OPEN, "tapon Play", "wait 600", "queue", *DUMP, "tapon Albums", "wait 500", *DUMP)
        on, off = dumps(out)
        assert queued(out) == FAV_TRACKS, queued(out)
        assert {"Pause", "Resume"} & on and "Play" in off, (on, off)
        out = rig.run(*OPEN, "tapon Play", "wait 600", "queue", *DUMP, "tapon Tracks", "wait 500", *DUMP)
        on, off = dumps(out)
        assert queued(out) == whole, queued(out)
        assert {"Pause", "Resume"} & on and "Play" in off, (on, off)
        print("ok: Play plays the side that shows, and is Pause on that side only")

        out = rig.run(*OPEN, "tapon Albums", "wait 500", f"tap 424 {122 + PLAY_Y + 32}", "wait 600", "queue")
        got = queued(out)
        assert sorted(got) == sorted(whole) and all([n for _, n in got[i:i + PER]] == [1, 2, 3] for i in range(0, len(got), PER)), got
        print("ok: Shuffle on the albums keeps each one whole and in its order")

        rig.favourites(FAV_TRACKS, range(1, ALBUMS + 1))
        with rig.ini.open("a") as ini:
            ini.write("ui.fastscroll=1\n")  # Column: always there, and a list's rows make room for it
        out = rig.run(*OPEN, "tapon Albums", "wait 500", "fsbar", "drag 240 640 240 140 200", "wait 900", "fsbar",
                      "drag 470 200 470 125 300", "wait 500", "fsbar", "drag 470 200 470 700 300", "wait 500", "fsbar")
        bars = [tuple(map(int, m)) for m in re.findall(
            r"^fsbar: shown (\d) overlay (\d) .* y (\d+) w .* thumb (\d+) \d+ scroll (\d+) max (\d+) rows_w (\d+)", out, re.M)]
        assert len(bars) == 4 and all(b[1] == 0 and b[6] == 480 for b in bars), bars  # the covers keep their size
        assert bars[0][0] == 0 and all(b[0] == 1 for b in bars[1:]), bars  # none over the covers
        assert bars[2][3] == bars[2][2] + 8 and bars[2][4] == PLAY_Y, bars  # its top is where Play meets the bar
        assert bars[3][4] == bars[3][5], bars
        print("ok: the scroll bar keeps off the covers and runs to the last row")

        top, down = dumps(rig.run(*OPEN, "tapon Albums", "wait 500", *DUMP, "drag 240 640 240 140 200", "wait 900", *DUMP))
        assert "Favourites" in top and "Favourite albums" not in top, top
        assert "Favourite albums" in down and "Favourites" not in down, down
        out, = dumps(rig.run(*OPEN, "tapon Albums", "wait 500", "drag 240 640 240 140 200", "wait 900", "tap 120 400", "wait 1000", *DUMP))
        assert "Favourites" in out and "Favourite albums" not in out, out  # Back's label is the page's name
        print("ok: the bar has the page's name, then the side's once the tabs are gone")

        for side, row, titles, listed, wanted in (
                ("Tracks", "drag 240 {y} 240 {y} 900", ["Song 2-1", "Song 5-2"], "favourites", ["a2/1.flac", "a5/2.flac"]),
                ("Albums", "drag 120 400 120 400 900", ["Album 3", "Album 1", "Album 4"], "favourite_albums", ["id3", "id1", "id4"])):
            rig.favourites(FAV_TRACKS, FAV_ALBUMS)
            out = rig.run(*OPEN, f"tapon {side}", "wait 500", row.format(y=122 + PLAY_Y + 64 + 20 + 40), "wait 500", "tapon Remove from Favourites",
                          "wait 700", *DUMP, f"tap {UNDO[0]} {UNDO[1]}", "wait 700", *DUMP)
            gone, back = dumps(out)
            assert {"Removed favourite", "Undo", titles[0]} <= gone and any(re.match(rf"{len(titles) - 1} (track|album)", t) for t in gone), gone
            assert "Back in Favourites" in back and set(titles) <= back | {titles[-1]}, back
            con = sqlite3.connect(rig.db.parent / "user.db")
            got = [r[0] for r in con.execute(f"SELECT * FROM {listed} ORDER BY added DESC")]
            con.close()
            assert got == wanted, got
        print("ok: Undo puts a favourite taken out back where it was")

        rig.favourites([], FAV_ALBUMS)
        a, b = dumps(rig.run(*OPEN, "tapon Tracks", "wait 500", *DUMP, "tapon Albums", "wait 500", *DUMP))
        assert "No favourite tracks yet. Long-press a track to add it." in a and not {"Play", "Resume"} & a, a
        assert "Album 1" in b and {"Play", "Resume"} & b, b  # the queue from before may still be loaded
        rig.favourites([], [])
        c, = dumps(rig.run(*OPEN, *DUMP))
        assert "No favourite albums yet. Long-press an album to add it." in c and not {"Play", "Resume"} & c, c
        print("ok: an empty side says how to fill it")


if __name__ == "__main__":
    main()
