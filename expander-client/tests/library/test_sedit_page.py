# SPDX-License-Identifier: GPL-3.0-or-later
"""SAMPLE EDIT on the box's screen (services/library/sedit_page.h), with a real DSP SAMPLE, SAMPLER or WAVETABLE on BD: the keys
and turns of golden/sedit_page*.script, each picture compared with the one 0.5.3's own code drew for them (golden/sedit_page.txt,
sedit_page_oracle.cpp; test_sedit.py writes it); and the ways to the page and back, after upstream's
core/tests/test_sedit_page.cpp. The edits and the files they write: test_sedit.py."""
from pathlib import Path

import pytest
import test_blobs_run as t

from lib_world import KEYS, needs_c
from test_chop_page import off
from test_library_pages import SIDECAR_CODE, Pages
from test_rec_page import Page
from test_sedit import samples

pytestmark = needs_c
HERE = Path(__file__).with_name("golden")
GOLDEN = {n: bytes.fromhex(h) for n, h in map(str.split, open(HERE / "sedit_page.txt"))}
FLAG = {"DSP SAMPLE": 0x20, "SAMPLER": 0x21, "WAVETABLE": 0x28}
POOL, SEDIT, NONE = 13, 37, 0x7F
ACTION = 3                                                        # POOL's knob
MENU_FROM_BELOW = 9                                               # PROJECT STATUS SYSTEM USER SLOTS FILL MIDI USB-C WEB UI KEYS


class Editor(Pages):
    """A box whose BD plays `machine` from the row in P11, or P1 (WAVETABLE)"""

    def __init__(self, card, machine="DSP SAMPLE"):
        samples(card / "Expander" / "shared")
        self.shared, self.machine, self.turned = card / "Expander" / "shared", machine, 0
        Page.__init__(self, card, machine=machine)
        self.open(SIDECAR_CODE)
        self.indexed()
        self.press("NO")
        self.on({0: FLAG[machine]})

    def on(self, tracks):
        """The mod's word: the machines on the tracks, as `box/status.c` has it"""
        voice = (0, 1, 2, 2, 3, 4, 5, 5, 6, 6, 7, 7)
        voices = [next((m for t, m in sorted(tracks.items()) if voice[t] == v), NONE) for v in range(8)]
        self.tell(bytes([*b"PT", *voices, *[0] * 9, *(tracks.get(t, NONE) for t in range(12))]))

    def row(self, k):
        self.knob = 0 if self.machine == "WAVETABLE" else 10
        self.p = [0, 64, 64, 64, 0, 0, 64, 100, 64, 64, 0, 0, 0, 120, 0, 100]
        self.p[self.knob] = k
        self.knobs()

    def knobs(self):
        t.param(self.w, self.voice, 0, *[int(v * 128) for v in self.p])
        self.w.run(200)

    def push(self, track=0):
        """B on that track's SRC page"""
        self.tell(bytes([*b"PO", SEDIT, track]))
        self.answer()

    def rests(self):
        for _ in range(500):
            if self.pool("sedit").split()[1] not in ("st=loading", "st=busy", "st=saving"):
                break
            self.w.run(20)
        for _, m in self.mod.msgs[self.turned:]:                  # the mod turns the track's knobs as it is asked to
            if bytes(m[:3]) == b"PW\0":
                self.p[m[3]] = m[5] + m[4] / 128
                self.knobs()
        self.turned = len(self.mod.msgs)
        self.w.run(100)                                           # the outline

    def keyed(self, name, down):
        self.w.box.send("PAGE_INPUT", kind=1 if down else 0, code=KEYS.index(name), value=0)
        self.w.run(30)

    def do(self, line):
        what, *a = line.split()
        if line.startswith("pool="):
            self.pool(line.replace(":/", ":/shared/")), self.w.run(500)
        elif what == "wait":
            self.w.run(int(a[0]))
        elif what in ("dsps", "wave"):
            self.row(int(a[0]))
        elif what == "open":
            self.push(int(a[0]))
        elif what == "row":                                       # by POOL's EDIT
            self.edit_row(int(a[0]))
        elif what == "turn":
            self.w.box.send("PAGE_INPUT", kind=2, code=int(a[0]), value=64 + int(a[1]))
            self.w.run(30)
        else:
            if what in ("press", "down"):
                self.keyed(a[0], True)
            if what in ("press", "up"):
                self.keyed(a[0], False)
            self.answer()
        self.rests()

    def run(self, *lines):
        for line in lines:
            self.do(line)

    def pool_page(self):
        """POOL by its shortcut, on SAMPLES A001 with EDIT chosen"""
        self.open(POOL)
        self.pool_head = self.head()
        self.press(*["UP"] * 9), self.press("DOWN")
        for _ in range(8):
            self.turn(ACTION, 9), self.w.run(50)                 # (past a list's least time between two steps, 60 ms)
        self.w.run(300)

    def edit_row(self, k):
        self.pool_page()
        self.press(*["DOWN"] * (k - 1))
        self.press("YES")

    def shot(self):
        self.w.run(60)
        self.glass.take()
        return bytes(self.glass.px)

    def head(self):
        return bytes(b for y in range(8) for b in self.shot()[16 * y:16 * y + 6])   # the title's part of the bar

    def title(self):
        """The page that shows; "" none of Library's"""
        if self.closed():
            return ""
        at = self.head()
        edit = bytes(b for y in range(8) for b in GOLDEN["from-track"][16 * y:16 * y + 6])
        return "SAMPLE EDIT" if at == edit else "POOL" if at == getattr(self, "pool_head", None) else "?"

    def edited(self):
        return self.pool("sedit")

    def st(self):
        return self.pool("sedit").split()[1][3:]

    def played(self, script):
        """The script's pictures that are not 0.5.3's"""
        bad = {}
        for line in (HERE / script).read_text().splitlines():
            if line[0] == "#":
                continue
            if not line.startswith("show"):
                self.do(line)
                continue
            name = line.split()[1]
            left = off(GOLDEN[name], self.shot())
            if left:
                bad[name] = (len(left), left[:6])
        return bad


@pytest.mark.parametrize("machine,script", [("DSP SAMPLE", "sedit_page.script"), ("WAVETABLE", "sedit_page_wt.script")])
def test_every_picture_is_0_5_3s(tmp_path, machine, script):
    assert not Editor(tmp_path, machine).played(script)


@pytest.fixture(params=["DSP SAMPLE", "SAMPLER"])
def y(tmp_path, request):
    return opened(tmp_path, request.param)


@pytest.fixture
def x(tmp_path):
    return opened(tmp_path, "DSP SAMPLE")


def opened(card, machine):
    x = Editor(card, machine)
    x.run("pool=smp:set:A001:/Samples/hit.wav", "pool=smp:set:A002:/Samples/saw.wav")
    x.row(2 if machine == "SAMPLER" else 1)
    return x


def test_a_push_opens_the_tracks_sample_and_no_leaves_for_the_rytms_screen(y):
    y.do("open 0")
    assert y.title() == "SAMPLE EDIT" and ("saw.wav" if y.machine == "SAMPLER" else "hit.wav") in y.edited()
    assert {"PUSH A", "PUSH B", "PUSH C", "PUSH D", "PUSH E", "FUNC"} <= y.mask() and not {"PUSH F", "T1"} & y.mask()
    before = y.shot()
    y.run("press RIGHT", "press DOWN")                            # off the ring
    assert y.shot() == before
    y.do("press NO")
    assert y.closed() and y.st() == "closed"
    y.do("open 0")                                                # and again
    assert y.title() == "SAMPLE EDIT"


def test_save_and_use_turns_the_tracks_knob(x):
    x.run("open 0", "turn 4 5", "press YES", "down FUNC", "press YES", "up FUNC", "press YES")
    assert x.told(b"PW\0\x0a") and x.p[10] == 3 and (x.shared / "Samples" / "hit-ed1.wav").exists()
    assert x.title() == "SAMPLE EDIT"                             # goes on, with the new file


def test_from_pool_and_back_to_it_as_it_was_opened(x):
    x.pool_page()
    x.do("press YES")
    assert x.title() == "SAMPLE EDIT" and x.st() == "ready"
    x.do("press NO")
    assert x.title() == "POOL" and x.st() == "closed"
    x.run("press YES", "turn 4 9", "press YES", "press YES", "press NO")   # an edit that cannot be taken back
    x.do("press NO")                                              # DISCARD EDIT?
    assert x.title() == "SAMPLE EDIT" and x.st() == "ready"
    x.do("press YES")
    assert x.title() == "POOL" and x.st() == "closed"
    x.press("NO")                                                 # its shortcut put it up
    assert x.closed()


def test_an_edit_is_not_dropped_for_another_sample(x):
    x.run("open 0", "turn 4 9", "press YES")
    was = x.edited()
    x.edit_row(2)
    assert x.title() == "SAMPLE EDIT" and x.edited() == was and "hit.wav" in was
    x.open(SIDECAR_CODE), x.press("YES")                          # the MENU
    menu(x)
    assert x.title() == "SAMPLE EDIT" and x.edited() == was


def menu(x):
    """SAMPLE EDIT's row"""
    x.press(*["DOWN"] * 20), x.press(*["UP"] * MENU_FROM_BELOW), x.press("YES")
    x.rests()


def test_the_menus_row_takes_the_selected_track_and_goes_back_to_sidecar(x):
    x.open(SIDECAR_CODE)
    first = x.picture()
    x.press("YES"), menu(x)
    none = x.shot()
    assert x.title() == "SAMPLE EDIT" and x.st() == "closed"      # NO TRACK SELECTED
    x.press("NO")
    assert x.picture() == first
    x.tell(b"LK\0")
    x.press("YES"), menu(x)
    assert x.title() == "SAMPLE EDIT" and x.st() == "ready" and x.shot() != none
    x.press("NO")
    assert x.picture() == first and not x.closed()


def test_closed_elsewhere_its_question_goes_with_it(x):
    x.run("open 0", "turn 4 9", "press YES", "press YES", "press NO", "press NO")
    asked = x.shot()
    x.pool("sedit=close"), x.w.run(300)
    x.pool("sedit=open:track:0"), x.rests()
    assert x.shot() != asked
    x.do("press YES")
    assert x.st() == "ready"                                      # the function, not the answer


def test_which_of_two_tracks_on_one_voice_was_pushed(tmp_path):
    x = opened(tmp_path, "DSP SAMPLE")
    x.on({0: 0x20, 2: NONE, 3: 0x20})
    x.do("open 2")
    assert x.title() == "SAMPLE EDIT" and x.st() == "closed"      # RS has no such machine, whatever CP has
    x.press("NO")
    assert x.closed()


def test_a_wavetable_without_a_file_picks_a_sample_and_the_table_leads_back(tmp_path):
    x = Editor(tmp_path, "WAVETABLE")
    x.run("pool=smp:set:A003:/Samples/saw.wav", "wave 1")         # a built-in table
    x.do("open 0")
    assert not x.closed() and x.title() != "SAMPLE EDIT" and x.st() == "closed"   # POOL, on its first sample
    x.do("press YES")
    assert x.title() == "SAMPLE EDIT" and "saw.wav" in x.edited()
    x.run("down FUNC", "press YES", "up FUNC", "press YES")       # MAKE WT is the first
    assert x.told(b"PW\0\0") and (x.shared / "WAVETABLES" / "saw-wt1.wav").exists()
    x.w.run(3000), x.answer()
    assert x.st() == "closed" and x.title() != "SAMPLE EDIT" and not x.closed()   # back to the list it was picked from
    x.press("NO")
    assert x.closed()
    x.do("open 0")                                                # the new table has a file
    assert x.title() == "SAMPLE EDIT" and "saw-wt1.wav" in x.edited()
    x.run("down FUNC", "press YES", "up FUNC", "press YES")
    x.w.run(3000), x.answer()
    assert x.closed()                                             # opened from the Rytm's own screen
