#!/usr/bin/env python3
"""What the pages say with nothing in them, and where their buttons lead (needs `make host fixtures`). Each case has an
empty card of its own."""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time

REPO = Path(__file__).resolve().parents[2]
BIN = REPO / "build/host/koto"
SONG = REPO / "build/fixtures/album_1.flac"
CONNECT = "Connect the R1 to a computer and copy your music onto the card. It's added when you disconnect."
MUSIC = {"No music yet", CONNECT, "Scan again"}


class Rig:
    def __init__(self, base, prefs=""):
        self.base, self.lib = Path(base), Path(base) / "lib"
        self.lib.mkdir()
        (self.base / "state").mkdir()
        (self.base / "state/settings.ini").write_text("setup.done=1\n" + prefs)
        self.env = {k: v for k, v in os.environ.items() if not k.startswith("R1_")}
        self.env.update(SDL_VIDEODRIVER="dummy", R1_PCM="null", R1_KEYS="/nonexistent", R1_NO_REEXEC="1",
                        R1_STATE_DIR=str(self.base / "state"), R1_LIBRARY_ROOT=str(self.lib),
                        R1_LIBRARY_DB=str(self.base / "db/library.db"), R1_VERIFY=str(self.base / "verify.txt"))

    def add(self, path):
        (self.lib / path).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy(SONG, self.lib / path)

    def run(self, *lines):
        """The app's whole output, and each dump's labels."""
        (self.base / "verify.txt").write_text("\n".join(["wait 300", "await scanned 30000", *lines, "quit"]) + "\n")
        r = subprocess.run([str(BIN)], env=self.env, text=True, capture_output=True, timeout=300)
        out = r.stdout + r.stderr
        assert r.returncode == 0, out[-3000:]
        assert "await: timed out" not in out and "waitfile: timeout" not in out, out[-3000:]
        dumps, now = [], set()
        for line in out.splitlines():
            if line == "dump: end":
                dumps.append(now)
                now = set()
            elif line.startswith("dump: "):
                now.add(line.split(" ", 2)[2])
        return out, dumps


def page(name):
    return [f"go {name}", "wait 500", "dump"]


def check_says(rig):
    names = ["home", "library", "albums", "artists", "tracks", "genres", "folders", "books", "playlists", "podcasts", "radio", "recap"]
    _, dumps = rig.run(*[line for n in names for line in page(n)])
    got = dict(zip(names, dumps, strict=True))
    assert {"No music yet", "No audiobooks yet"} <= got["home"], got["home"]
    assert "Connect the R1 to a computer to copy music onto the card." in got["library"], got["library"]
    for name in ("albums", "artists", "tracks", "genres"):
        assert MUSIC <= got[name], (name, got[name])
    assert {"No music yet", CONNECT} <= got["folders"] and "Nothing to play here" not in got["folders"], got["folders"]
    assert {"No audiobooks yet", "Copy your books into this folder on the card: Audiobooks"} <= got["books"], got["books"]
    assert {"No playlists yet", "New playlist"} <= got["playlists"], got["playlists"]
    assert {"No podcasts yet", "Find a podcast", "Import from file"} <= got["podcasts"], got["podcasts"]
    assert {"No stations yet", "Find a station"} <= got["radio"], got["radio"]
    assert {"No recaps yet", "Listening stats"} <= got["recap"], got["recap"]
    return "every page with nothing in it says how to fill it"


def check_buttons(rig):
    _, dumps = rig.run(*page("radio"), "tapon Find a station", "wait 600", "dump",
                       *page("podcasts"), "tapon Find a podcast", "wait 600", "dump",
                       *page("playlists"), "tapon New playlist", "wait 600", "dump",
                       *page("recap"), "tapon Listening stats", "wait 600", "dump")
    for before, after, gone in zip(dumps[::2], dumps[1::2], ("No stations yet", "No podcasts yet", "No playlists yet", "No recaps yet"), strict=True):
        assert gone in before and gone not in after, (gone, after)
    assert "New playlist" in dumps[5] and "Listening stats" in dumps[7], dumps
    return "the buttons open the searches, the new playlist and the stats"


def check_scan(rig):
    """Looking while a scan runs, and Scan again finds what was added since."""
    _, (looking, books, over) = rig.run("go albums", "wait 400", "scanevent started", "wait 200", "dump", "go books", "wait 500", "dump",
                                        "scanevent done 0", "wait 200", "dump")
    assert {"Looking for music…", "Albums appear here as they're found."} <= looking and "Scan again" not in looking, looking
    assert {"Looking for audiobooks…", "Books appear here as they're found."} <= books, books
    assert "No audiobooks yet" in over and "Looking for audiobooks…" not in over, over
    ready, added = rig.base / "ready.png", rig.base / "added"
    with ThreadPoolExecutor(1) as ex:
        app = ex.submit(rig.run, *page("tracks"), "tapon Scan again", "wait 1000", "dump", f"shot {ready}",
                        f"waitfile {added} 30000", "tapon Scan again", "wait 1500", "await scanned 30000", "wait 3500", "dump",
                        *page("books"))
        while not ready.exists() and not app.done():  # the first tap finds nothing on the card
            time.sleep(0.05)
        rig.add("New/song.flac")
        added.touch()
        _, (before, still, found, books) = app.result()
    nothing = "No music found on the card"
    assert MUSIC <= before and MUSIC | {nothing} <= still, (before, still)
    assert not (MUSIC | {nothing}) & found, found
    assert "No audiobooks yet" in books and nothing not in books, books  # it did find some
    return "a scan says it looks, and Scan again brings what was added"


def check_folder(rig):
    """Music kept out of the folder koto looks in: the page names that folder, and another can be chosen."""
    rig.add("Stuff/song.flac")
    (rig.lib / "Music").mkdir()
    _, (before, picker, after) = rig.run(*page("tracks"), "tapon Choose another folder", "wait 700", "back", "wait 600",
                                         "tapon Stuff", "wait 600", "dump", "tapon Use this folder", "wait 1500",
                                         "await scanned 30000", "wait 300", "dump")
    assert "koto only looks for music in this folder on the card: Music" in before and "Scan again" not in before, before
    assert "Use this folder" in picker, picker
    assert "Tracks" in after and not {"No music yet", "Choose another folder"} & after, after
    assert "library.music_dir=Stuff" in (rig.base / "state/settings.ini").read_text()
    return "music in another folder: the page names the folder it looks in, and picks another"


def check_folder_text(rig):
    """The folder koto looks in is named wherever it matters: a long one whole, on Library too; and where books go."""
    _, (library, folders, books) = rig.run(*page("library"), *page("folders"), *page("books"))
    looks = f"koto only looks for music in this folder on the card: {LONG.replace('/', ' › ')}"
    assert looks in library and looks in folders and CONNECT not in folders, (library, folders)
    assert f"Copy .m4b files, or files with the genre Audiobook, into this folder on the card: {LONG.replace('/', ' › ')}" in books, books
    out, _ = rig.run("go library", "wait 500", "dumpg", "drag 240 600 240 200 200", "wait 900", "dumpg")
    x, y, w, h = [list(map(int, line.split()[1:5])) for line in out.splitlines() if line.startswith("dumpg:") and looks in line][-1]
    assert h > 60 and y + h <= 708, (x, y, w, h)  # more than two lines, and all of them clear of the mini player
    return "a long folder is named whole, and the books' text names the folder that is scanned"


def check_folders_page(rig):
    """Folders, open on an empty card, shows what a scan found without being left."""
    ready, added = rig.base / "ready.png", rig.base / "added"
    with ThreadPoolExecutor(1) as ex:
        app = ex.submit(rig.run, *page("folders"), f"shot {ready}", f"waitfile {added} 30000", "rescan", "wait 1500",
                        "await scanned 30000", "wait 300", "dump")
        while not ready.exists() and not app.done():
            time.sleep(0.05)
        rig.add("New/song.flac")
        added.touch()
        _, (before, after) = app.result()
    assert "No music yet" in before and "New" in after and "No music yet" not in after, (before, after)
    return "Folders shows what a scan found while it is open"


def check_favourites_no_music(rig):
    _, dumps = rig.run(*page("albums"), *page("tracks"), *page("artists"))
    assert all(MUSIC <= d and not any(t.startswith("Show all") for t in d) for d in dumps), dumps
    return "Favourites only on an empty card: there is no music, not no favourite"


def check_favourites(rig):
    rig.add("Music/song.flac")
    _, (albums, tracks, artists, books, home) = rig.run(*page("albums"), *page("tracks"), *page("artists"), *page("books"), *page("home"))
    assert {"No favourite albums yet", "Long-press an album to add it."} <= albums and "Scan again" not in albums, albums
    assert {"No favourite tracks yet", "Long-press a track to add it."} <= tracks, tracks
    assert "No artists with favourites yet" in artists, artists
    assert "No audiobooks yet" in books and "1 album · 1 track" in home, (books, home)
    pages = {"albums": albums, "tracks": tracks, "artists": artists}
    assert all(f"Show all {name}" in d for name, d in pages.items())
    lines = [line for name in ("albums", "tracks", "artists")
             for line in [f"go {name}", "wait 500", f"tapon Show all {name}", "wait 400", "dump"]]
    out, restored = rig.run(*lines)
    assert "tapon: none" not in out and all(f"Show all {name}" not in d for name, d in zip(pages, restored)), out
    saved = (rig.base / "state/settings.ini").read_text().splitlines()
    assert all(f"{name}.favourites=0" in saved for name in ("albums", "tracks", "artists")), saved
    return "Empty favourites filters can be reset from Albums, Tracks and Artists"


LONG = "Music/Collections/Lossless albums/Classical and Jazz/New arrivals"
FAVOURITES = "albums.favourites=1\ntracks.favourites=1\nartists.favourites=1\n"
CASES = [(check_says, ""), (check_buttons, ""), (check_scan, ""), (check_folder, "library.music_dir=Music\n"),
         (check_favourites, FAVOURITES),
         (check_favourites_no_music, FAVOURITES), (check_folders_page, ""),
         (check_folder_text, f"library.music_dir={LONG}\nlibrary.books_dir=\n")]


def case(c):
    with tempfile.TemporaryDirectory(prefix="r1empty-") as tmp:
        return c[0](Rig(tmp, c[1]))


def main():
    with ThreadPoolExecutor(len(CASES)) as ex:
        for said in ex.map(case, CASES):
            print("ok:", said)


if __name__ == "__main__":
    main()
