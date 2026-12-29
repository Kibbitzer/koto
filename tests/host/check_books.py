#!/usr/bin/env python3
"""The Audiobooks page's Books tab (needs `make host fixtures`): its sorts and its filter. R1_SHOTS=<dir>: also
keeps screenshots there."""
import os
from pathlib import Path
import re
import sqlite3
import subprocess
import tempfile

from icons import glyph

REPO = Path(__file__).resolve().parents[2]
BIN = REPO / "build/host/koto"
SONG = REPO / "build/fixtures/aac_22k_qtchap.m4b"
SHOTS = os.environ.get("R1_SHOTS")
FUNNEL = glyph("funnel-simple")
# title, author: added in this order
BOOKS = [("Zero Hour", "Ann Lee"), ("Quiet Rivers", "Bo Marsh"), ("Harbour Lights", "Ann Lee"),
         ("Lantern", "Cy Penn"), ("Marrow", "Bo Marsh"),
         ("Amber", "Zed Orr"), ("Kestrel", "Cy Penn"), ("Lanterns on the Long Road Home", "Di Vance"), ("Done With This", "Ann Lee")]


def key(title):
    return f"Audiobooks/{title}/{title}.m4b"


class Rig:
    def __init__(self, base):
        self.base = base
        self.lib = base / "lib"
        (base / "state").mkdir()
        for i, (title, author) in enumerate(BOOKS):
            d = self.lib / "Audiobooks" / title
            d.mkdir(parents=True)
            for args in (["-stream_loop", "99", "-i", SONG, "-map", "0:a", "-c", "copy", "-map_chapters", "0", "-metadata",
                          f"title={title}", "-metadata", f"album={title}", "-metadata", f"artist={author}", d / f"{title}.m4b"],
                         ["-f", "lavfi", "-i", f"color=c=0x{(i * 0x2b3a57 + 0x905030) & 0xffffff:06x}:s=300x300", "-frames:v",
                          "1", d / "cover.jpg"]):
                subprocess.run(["ffmpeg", "-v", "error", *map(str, args)], check=True)
        self.env = {k: v for k, v in os.environ.items() if not k.startswith("R1_")}
        self.env.update(SDL_VIDEODRIVER="dummy", R1_PCM="null", R1_KEYS="/nonexistent", R1_NO_AUTOSCAN="1",
                        R1_NO_REEXEC="1", R1_STATE_DIR=str(base / "state"), R1_LIBRARY_ROOT=str(self.lib),
                        R1_LIBRARY_DB=str(base / "db/library.db"))
        self.prefs()
        subprocess.run([str(BIN), "--scan"], env=self.env, check=True, capture_output=True, timeout=300)
        self.run("wait 100")  # makes user.db
        with sqlite3.connect(base / "db/library.db") as con:  # a second apart, in the order above
            for i, (title, _) in enumerate(BOOKS):
                assert con.execute("UPDATE tracks SET added = ? WHERE path = ?", (1000 + i, key(title))).rowcount == 1
        con.close()

    def prefs(self, *lines):
        (self.base / "state/settings.ini").write_text("\n".join(["setup.done=1", *lines]) + "\n")

    def pref(self, name):
        got = re.search(rf"^{re.escape(name)}=(.*)$", (self.base / "state/settings.ini").read_text(), re.M)
        return got and got[1]

    def places(self, *books):
        """The books played, the latest last: (title, position in ms, finished)."""
        with sqlite3.connect(self.base / "db/user.db") as con:
            con.execute("DELETE FROM books")
            for i, (title, pos, finished) in enumerate(books):
                con.execute("INSERT INTO books(key, file, pos_ms, paused_at, played_at, finished) VALUES(?, ?, ?, ?, ?, ?)",
                            (key(title), key(title), pos, 1700000000 + i, 1700000000 + i, finished))
        con.close()

    def run(self, *lines):
        for p in (self.base / "state").iterdir():  # no queue from the run before
            if p.is_file() and p.name != "settings.ini":
                p.unlink()
        script = self.base / "verify.txt"
        script.write_text("\n".join(["wait 300", *lines, "quit"]) + "\n")
        r = subprocess.run([str(BIN)], env=dict(self.env, R1_VERIFY=str(script)), text=True, capture_output=True, timeout=300)
        out = r.stdout + r.stderr
        assert r.returncode == 0, out[-3000:]
        return out


def shot(name):
    return [f"shot {SHOTS}/{name}.png"] if SHOTS else []


def labels(out):
    """The last dumpg's (x, y, w, h, text)."""
    last = out.split("dumpg: end\n")[-2]
    return [(int(a), int(b), int(c), int(d), t) for a, b, c, d, t in
            re.findall(r"^dumpg: (-?\d+) (-?\d+) (\d+) (\d+) (.*)$", last, re.M)]


TITLES = {t for t, _ in BOOKS}
PAGE = ["go books", "wait 800"]


def books(out):
    """The titles of the list under the page's tabs, from the top."""
    rows = sorted((y, t) for _, y, _, _, t in labels(out))
    tab = max(y for y, t in rows if t == "Books")
    return [t for y, t in rows if t in TITLES and y > tab]


def at(out, text):
    x, y, w, h, _ = next(r for r in labels(out) if r[4] == text)
    return x + w // 2, y + h // 2


def check_card(rig):
    """The Continue card is as tall for a title of two lines, which takes the author's place."""
    def card(title):
        rig.places((title, 60000, 0))
        rows = labels(rig.run(*PAGE, *shot("card-" + title.split()[0]), "dumpg"))
        tab = next(y for _, y, _, _, t in rows if t == "Books")
        return tab, [t for _, y, _, _, t in rows if y < tab]

    tab, short = card("Zero Hour")
    tab_long, long = card("Lanterns on the Long Road Home")
    assert tab == tab_long, (tab, tab_long)
    assert "Ann Lee" in short and "Lanterns on the Long Road Home" in long and "Di Vance" not in long, (short, long)
    return "Continue: one height, no author under a title of two lines"


def check_sorts(rig):
    rig.prefs()
    rig.places(("Zero Hour", 60000, 0), ("Done With This", 90000, 1), ("Quiet Rivers", 300000, 0))
    base = rig.run(*PAGE, "dumpg")
    opened = [*PAGE, "tap %d %d" % at(base, FUNNEL), "wait 600"]
    sheet = rig.run(*opened, *shot("sort"), "dumpg")

    def pick(*choices):
        """Each choice in its own opening of the sheet, then the list's titles in view."""
        lines = [*PAGE]
        for c in choices:
            lines += ["tap %d %d" % at(base, FUNNEL), "wait 600", "tap %d %d" % at(sheet, c), "wait 600"]
        out = rig.run(*lines, *shot("-".join(choices).replace(" ", "")), "dumpg")
        return books(out)

    # what shows of the list above the mini player's place is enough to tell the orders apart
    want = {"Title": ["Amber", "Harbour Lights"], "Author": ["Harbour Lights", "Zero Hour"],
            "Recently played": ["Quiet Rivers", "Zero Hour"], "Recently added": ["Kestrel", "Amber"]}
    for sort, first in want.items():
        rig.prefs()
        listed = pick(sort)
        assert listed[:2] == first, f"{sort}: {listed}"
    assert rig.pref("books.sort") == "added"
    rig.prefs()
    listed = pick("Recently played", "In progress")
    assert listed == ["Quiet Rivers", "Zero Hour"], listed
    assert (rig.pref("books.sort"), rig.pref("books.show")) == ("played", "begun")
    listed = pick("Title", "Not started")
    assert listed[:2] == ["Amber", "Harbour Lights"] and "Quiet Rivers" not in listed, listed
    # under a filter the row that leads to the finished shelf goes; without one it is there
    rig.prefs()
    out = rig.run(*PAGE, "tapon Finished", "wait 800", "dumpg")
    assert "Done With This" in [t for *_, t in labels(out)], "the Finished page"
    # Finished, in place: without that row
    assert pick("Title", "Finished") == ["Done With This"]
    rig.prefs("books.show=finished")
    texts = [t for *_, t in labels(rig.run(*PAGE, "dumpg"))]
    assert "Finished" not in texts, texts
    # the choice is kept; with no book begun the filter says so, and a button shows the unfinished ones
    rig.places(("Done With This", 90000, 1))
    rig.prefs("books.show=begun", "books.sort=author")
    out = rig.run(*PAGE, *shot("none"), "dumpg")
    texts = [t for *_, t in labels(out)]
    assert "No books in progress" in texts and "Finished" not in texts and not TITLES & set(texts), texts
    assert books(rig.run(*PAGE, "tap %d %d" % at(out, "Show unfinished"), "wait 600", "dumpg"))[:2] == ["Harbour Lights", "Zero Hour"]
    assert (rig.pref("books.sort"), rig.pref("books.show")) == ("author", "all")
    return "Books tab: four sorts, In progress, Not started and Finished, kept"


def check_view_place(rig):
    rig.places()
    rig.prefs("books.view=list", "books.sort=title")
    out = rig.run(*PAGE, "reveal Zero Hour", "wait 300", "dumpg",
                  "tap 370 85", "wait 600", "dumpg", "tap 370 85", "wait 600", "dumpg")
    pages = [labels(part + "dumpg: end\n") for part in out.split("dumpg: end")[:-1]]
    assert len(pages) == 3, out
    # The first visible list title (aligned with vlist_place's row midpoint) stays in the first pair
    # and is still visible on return.
    first = min((y, t) for _, y, _, _, t in pages[0] if t in TITLES and y >= 90)[1]
    assert first != "Amber", pages[0]
    assert any(t == first and y < 470 for _, y, _, _, t in pages[1]), pages[1]
    assert any(t == first and 90 <= y < 400 for _, y, _, _, t in pages[2]), pages[2]
    return "Changing view keeps the current book visible"


def main():
    if SHOTS:
        Path(SHOTS).mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="r1books") as d:
        rig = Rig(Path(d))
        print(check_card(rig))
        print(check_sorts(rig))
        print(check_view_place(rig))
    print("books: ok")


if __name__ == "__main__":
    main()
