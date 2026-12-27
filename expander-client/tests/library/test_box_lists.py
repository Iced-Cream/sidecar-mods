# SPDX-License-Identifier: GPL-3.0-or-later
"""The POOL and PROJECT pages on the box's screen: upstream's pages (upstream/core/ui/page_pool.cpp, page_project.cpp) over the
Library's lists and bundles. What a page says is read off the screen, in the port's small font."""
from pathlib import Path

import pytest

import test_bundles
from lib_world import needs_c
from test_library import sound
from test_library_pages import Pages

pytestmark = needs_c
POOL, PROJECT = 13, 12
SELECT, UNUSED, ALL, NONE_, UNLOAD, REPLACE, UNDO = range(7)      # knob D


def _font():
    text = (Path(__file__).parents[2] / "upstream/core/ui/fonts/font3x5.h").read_text()
    cols = [int(v, 16) for ln in text.split("\n") if ln.startswith("    0x") for v in ln.split("//")[0].replace(",", " ").split()]
    return {tuple(cols[3 * k:3 * k + 3]): chr(32 + k) for k in range(64)}


FONT = _font()


class Box(Pages):
    def words(self, y, x0):
        """The characters at the 4-pixel places from x0 on, "?" none; in a filled box they are the other way round."""
        px, out = self.rows(y, y + 5), ""
        bit = lambda x, r: px[16 * r + x // 8] >> (7 - x % 8) & 1
        for x in range(x0, 125, 4):
            col = [sum(bit(x + c, r) << r for r in range(5)) for c in range(3)]
            boxed = all(bit(x - 1, r) for r in range(5))
            out += FONT.get(tuple(31 - v if boxed else v for v in col), "?")
        return out

    def foot(self):
        return " ".join(self.words(57, 2).split())


class PoolBox(Box):
    def row(self, i):
        return self.words(19 + 8 * i, 1)

    def act(self, a):
        for by in [-8] * UNDO + [8] * a:                          # a step a turn
            self.turn(3, by), self.w.run(200)


@pytest.fixture
def pool(tmp_path):
    sound(tmp_path, "kick", "snare", "Drums/one", "Drums/Deep/two", "far")
    x = PoolBox(tmp_path)
    x.project("ONE")
    x.indexed()
    for row, name in (("A001", "kick"), ("A002", "snare"), ("B005", "far")):
        x.pool(f"pool=smp:set:{row}:/Samples/{name}.wav")
    x.open(POOL)
    return x


# ---- POOL
def test_the_rows_of_a_bank(pool):
    x = pool
    assert [x.row(i)[1:11].strip() for i in range(4)] == ["A000 OFF", "A001 KICK", "A002 SNARE"[:10], "A003 -"]
    assert x.row(1).endswith(" KB") and x.foot() == "D: SELECT YES: DO"
    x.turn(1, 8)
    x.w.run(400)
    assert x.row(1)[1:5] == "B001"
    x.press("DOWN", "DOWN", "DOWN", "DOWN")
    assert x.row(2)[1:9] == "B005 FAR"
    x.turn(0, 8), x.w.run(400)
    assert x.row(2)[1:7] == "B005 -"                           # TABLES


def test_select_unload_and_undo(pool):
    x = pool
    x.act(ALL), x.press("YES")
    assert x.row(1)[0] == x.row(2)[0] == "*"
    x.act(UNLOAD), x.press("YES")
    assert x.foot() == "2 UNLOADED"
    assert [r[0] for r in x.bank("smp", "A")["rows"]] == []
    x.act(UNDO), x.press("YES")
    assert x.foot() == "UNDONE" and [r[0] for r in x.bank("smp", "A")["rows"]] == [2]


def test_a_row_in_use_is_asked_for_and_kept_while_the_rytm_plays(pool):
    x = pool
    x.select("A001")
    x.w.run(300)
    x.act(UNLOAD), x.play(True), x.press("YES")
    assert x.foot() == "1 IN USE: STOP FIRST"
    x.play(False), x.press("YES")
    assert x.foot() == "1 IN USE: YES AGAIN" and len(x.bank("smp", "A")["rows"]) == 2
    x.press("YES")
    assert x.foot() == "1 UNLOADED" and len(x.bank("smp", "A")["rows"]) == 1


def test_replace_browses_the_card(pool):
    x = pool
    x.press("DOWN", "DOWN")                                       # A003
    x.act(REPLACE), x.press("YES")
    x.w.run(300)
    assert x.words(11, 2)[:6] == "A003 /" and x.words(19, 2)[:8] == "@INPUTS/" and x.words(27, 2)[:10] == "@BUILT-IN/"
    assert x.words(35, 2)[:8] == "SAMPLES/" and x.foot() == "YES: SET NO: UP"
    x.press("DOWN", "DOWN", "YES"), x.w.run(300)
    assert [x.words(19 + 8 * i, 2)[:9].strip() for i in range(4)] == ["DRUMS/", "FAR.WAV", "KICK.WAV", "SNARE.WAV"]
    x.press("YES"), x.w.run(300)
    assert [x.words(19 + 8 * i, 2)[:7].strip() for i in range(2)] == ["DEEP/", "ONE.WAV"]
    x.press("DOWN", "YES")
    assert x.foot().startswith("A003")
    assert [r[4] for r in x.bank("smp", "A")["rows"] if r[0] == 3] == ["/shared/Samples/Drums/one.wav"]
    x.press("YES"), x.w.run(300)                                  # where it was
    assert x.words(11, 2)[:18] == "A003 /SAMPLES/DRUMS"[:18]
    x.press("NO"), x.w.run(300), x.press("NO"), x.w.run(300)
    assert x.words(19, 2)[:8] == "@INPUTS/"
    x.press("NO")
    x.w.run(2500)
    assert x.foot() == "D: REPLACE YES: DO"


def test_an_input_from_the_browser_is_nothing_to_edit(pool):
    x = pool
    x.press("DOWN", "DOWN")
    x.act(REPLACE), x.press("YES", "YES", "DOWN", "YES")
    assert [r[3] for r in x.bank("smp", "A")["rows"] if r[0] == 3] or x.row(2)[1:10] == "A003 MAIN"
    x.act(UNDO + 1)
    assert x.foot() == "D: EDIT YES: DO"
    x.press("YES")
    assert x.foot() == "NO SAMPLE IN THE ROW"                     # (a file's: test_sedit_page.py)


def test_a_file_that_comes_while_the_browser_shows(pool):
    x = pool
    x.act(REPLACE), x.press("YES", "DOWN", "DOWN", "YES"), x.w.run(300)
    sound(x.dir, "aaa")
    x.rescan()
    x.w.run(500)
    assert x.words(27, 2)[:7] == "AAA.WAV"


# ---- PROJECT
class ProjectBox(Box):
    def line(self, i):
        return self.words(11 + 7 * i, 1).rstrip()


@pytest.fixture
def box(tmp_path):
    sound(tmp_path, "kick", "snare")
    x = ProjectBox(tmp_path)
    x.project("ONE")
    x.indexed()
    x.pool("pool=smp:set:A001:/Samples/kick.wav"), x.pool("pool=smp:set:A002:/Samples/snare.wav")
    x.open(PROJECT)
    x.w.run(600)
    return x


def bundles(x):
    return sorted((x.dir / "Expander/shared/Bundles").glob("*"))


def test_the_loaded_project_and_what_it_names(box):
    x = box
    assert x.line(0).startswith("ONE*") and x.words(47, 1).strip() == "CARD ? FREE" and x.foot() == "T1 EXP T2 IMP T4 DEL"
    x.press("T3")
    assert x.line(2).startswith("2 SIDECAR FILES, ") and x.line(4) == "THE RYTM'S CURRENT ONE"
    x.press("NO", "T4")
    assert x.words(47, 1).strip() == "CURRENT ONE: NOT DELETED"


def test_export_then_import_into_the_same_project(box):
    x = box
    x.press("T1")
    assert x.line(0) == "EXPORT ONE" and x.line(3) == "INTO /BUNDLES ON THE CARD" and x.foot() == "YES: EXPORT NO: BACK"
    x.press("YES")
    test_bundles.until(x, "DONE"), x.w.run(500)
    assert x.line(0) == "DONE" and len(bundles(x)) == 1
    test_bundles.read(bundles(x)[0])
    x.press("YES")
    assert x.line(0).startswith("ONE*")
    x.pool("pool=smp:unload:A001")
    x.press("T2"), x.w.run(500)
    assert x.line(0)[:3] == "ONE" and x.foot() == "YES: CHECK IT NO: BACK"
    x.press("YES")
    test_bundles.until(x, "READY"), x.w.run(500)
    assert (x.line(0), x.line(1), x.line(4)) == ("IMPORT INTO ONE?", "FROM ONE", "ITS LISTS ARE REPLACED")
    x.play(True), x.press("YES"), x.w.run(300)
    assert x.line(4) == "STOP THE RYTM FIRST"
    x.play(False), x.press("YES")
    test_bundles.until(x, "DONE"), x.w.run(500)
    assert x.line(0) == "IMPORTED INTO ONE" and x.line(2) == "SAVE THE PROJECT ON THE"
    assert len(x.bank("smp", "A")["rows"]) == 2
    x.press("NO")
    assert x.line(0).startswith("ONE*") and test_bundles.status(x)["phase"] == "DONE"


def test_no_takes_a_checked_bundle_back_and_a_bad_one_says_why(box):
    x = box
    x.press("T1", "YES")
    test_bundles.until(x, "DONE"), x.w.run(500), x.press("YES", "T2"), x.w.run(500), x.press("YES")
    test_bundles.until(x, "READY"), x.w.run(500), x.press("NO"), x.w.run(300)
    assert x.line(0).startswith("ONE*") and test_bundles.status(x)["phase"] == "CANCELLED"
    f = bundles(x)[0]
    (f.parent / "zz.sidecar.zip").write_bytes(f.read_bytes()[:200])
    (f.parent / "cut.sidecar.zip.part").write_bytes(b"x")
    (f.parent / "note.txt").write_text("no bundle")
    x.press("T2"), x.w.run(500)
    names = [x.line(i).split(" ")[0] for i in range(4)]
    assert {"ZZ", "CUT"} < set(names) and names[3] in ("", "?") and "NOTE" not in "".join(names)
    x.press(*["DOWN"] * names.index("ZZ"), "YES"), x.w.run(1000)
    assert x.line(0) == "FAILED" and x.line(1)
    x.press("YES")
    assert x.line(0).startswith("ONE*")


def test_more_bundles_than_the_page_holds_are_the_newest(box):
    import os
    x = box
    d = x.dir / "Expander/shared/Bundles"
    d.mkdir(parents=True)
    for k in range(40):
        (d / f"b{k:02d}.sidecar.zip").write_bytes(b"x")
        os.utime(d / f"b{k:02d}.sidecar.zip", (1.7e9 + 86400 * k,) * 2)
    x.press("T2"), x.w.run(800)
    assert [x.line(i)[:3] for i in range(3)] == ["B39", "B38", "B37"]
    x.press(*["UP"] * 1)
    for _ in range(12):
        x.turn(0, 40, 300)
    assert x.line(4)[:3] == "B08"


def test_no_call_is_refused_and_no_step_muted(box):
    x = box
    before = x.w.pi.inst()["calls_refused"]
    x.press("T2", "NO", "T3", "NO", "NO")
    x.open(POOL)
    x.w.run(200), x.turn(3, 8)
    assert x.w.pi.inst()["calls_refused"] == before and x.w.pi.inst()["steps_muted"] == 0
