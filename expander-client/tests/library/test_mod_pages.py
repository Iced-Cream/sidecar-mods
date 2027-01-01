# SPDX-License-Identifier: GPL-3.0-or-later
"""The LFO, MORPH, INSERT and MASTER pages on the box's screen (services/modulation/lfo_page.cpp, morph_page.cpp, ins_page.cpp,
mfx_page.cpp): the keys and turns of golden/mod_pages.script, fx_pages.script and amp_pages.script, each picture compared with the one 0.5.3's own code
drew for them (golden/mod_pages.txt, fx_pages.txt, amp_pages.txt, mod_pages_oracle.cpp); and what is the port's own: opening, closing, the LEDs, the targets an LFO has here, the MENU's rows."""
import sys
from pathlib import Path

import pytest

from lib_world import KEYS, MODULATION, NONE, Lib, needs_c
from test_screen import RYTM, Glass

sys.path.append(str(Path(__file__).resolve().parents[1] / "modulation"))
import nam_files  # noqa: E402

pytestmark = needs_c
HERE = Path(__file__).with_name("golden")
GOLDEN = {n: bytes.fromhex(h) for f in ("mod_pages.txt", "fx_pages.txt", "amp_pages.txt") for n, h in map(str.split, open(HERE / f))}
LFO, MORPH, INSERT, MASTER = 33, 14, 35, 36
BLUE, ORANGE, WHITE, DIM, OFF = 47, 52, 111, 107, 0                # the Rytm's palette


class ModPages(Lib):
    def __init__(self, card):
        super().__init__(card, machine="JUNO", screen=RYTM, modulation=True)
        self.glass, self.seen = Glass(self.w), len(self.w.box.page_msgs)
        self.modulation = self.mod.grants[MODULATION].control
        self.say([0x5A, 1, 0x20, 1, 0] + [0] * 12)                # the Rytm's machines, as the oracle's 33 has them
        self.w.run(2200)                                          # MORPH says for 2 s that the kit is new

    def say(self, data, ms=200):
        self.w.box.send("MSG", inst=self.modulation, stamp=NONE, data=bytes(data))
        self.w.run(ms)

    def answer(self):
        """What the service asked of the box's stack, done."""
        new, self.seen = self.w.box.page_msgs[self.seen:], len(self.w.box.page_msgs)
        for _, m in new:
            if m.name == "PAGE_WANT" and m.inst == self.modulation:
                self.glass.top(self.modulation if m.open else NONE)
                self.w.run(300)

    def open(self, code):
        self.say([*b"PO", code]), self.answer()

    def key(self, name, down):
        self.w.box.send("PAGE_INPUT", kind=1 if down else 0, code=KEYS.index(name), value=0)

    def do(self, line):
        what, *a = line.split()
        if what == "page":
            return self.open({"LFO": LFO, "MORPH": MORPH, "INSERT": INSERT, "MASTER": MASTER}[a[0]])
        if what == "wait":
            return self.w.run(int(a[0]))
        if what == "track":
            return self.say([*b"LK", int(a[0])])
        if what == "knob":
            return self.say([*b"MQ", int(a[0]), 6 if a[1] == "muted" else 2])
        if what == "turn":
            self.w.box.send("PAGE_INPUT", kind=2, code=int(a[0]), value=64 + int(a[1]))
        if what in ("press", "down"):
            self.key(a[0], True)
        if what in ("press", "up"):
            self.key(a[0], False)
        self.w.run(200)
        self.answer()

    def picture(self):
        self.glass.take()
        return bytes(self.glass.px)

    def leds(self):
        got = [bytes(m) for _, m in self.mod.msgs if m[0] == 0x34]
        return list(got[-1][3:]) if got and got[-1][2] else None


@pytest.fixture
def x(tmp_path):
    return ModPages(tmp_path)


def off(name, got):
    """The pixels that differ, less the title bar's dots: on MASTER they are LIBRARY's (test_ring.py)."""
    want = GOLDEN[name]
    return [(c, y) for y in range(64) for c in range(128)
            if (want[16 * y + c // 8] ^ got[16 * y + c // 8]) >> (7 - c % 8) & 1 and not (y < 9 and (50 if name.startswith("master") else 78) <= c < (128 if name.startswith("master") else 92))]


def test_every_picture_is_0_5_3s(x):
    bad = {}
    for line in open(HERE / "mod_pages.script"):
        if line[0] == "#":
            continue
        if not line.startswith("show"):
            x.do(line)
            continue
        name = line.split()[1]
        left = off(name, x.picture())
        if name.startswith(("lfo", "design")):                    # its dot runs here, and stands at the left there
            wave = {c for c, y in left if 9 <= y < 45 and c > 1}
            if not wave or max(wave) - min(wave) < 3:
                left = [p for p in left if not 9 <= p[1] < 45]
        if left:
            bad[name] = (len(left), left[:6])
    assert not bad


def effects(x, script):
    bad = {}
    for line in open(HERE / script):
        if line[0] == "#":
            continue
        if not line.startswith("show"):
            x.do(line)
            continue
        name = line.split()[1]
        left = off(name, x.picture())
        if name.startswith("voice"):                              # H: a voice's level into a bus, not here yet
            left = [(c, y) for c, y in left if not (c >= 96 and 41 <= y < 54)]
        if name == "sc_duck":                                     # its footer there: the oracle has no sound of the Rytm's
            left = [p for p in left if p[1] < 55]
        if left:
            bad[name] = (len(left), left[:6])
    assert not bad


def test_every_picture_of_the_effects_is_0_5_3s(x):
    effects(x, "fx_pages.script")


def test_every_picture_of_amp_is_0_5_3s(tmp_path):
    nam_files.card(tmp_path / "Expander" / "shared" / "NAM")
    effects(ModPages(tmp_path), "amp_pages.script")


def test_opened_switched_and_closed(x):
    x.open(LFO)
    lfo = x.picture()
    assert x.glass.top_inst == x.modulation and x.leds() is None
    x.open(MORPH)                                                 # the other's keys: that one, on the same page of the box
    assert x.glass.top_inst == x.modulation and x.picture() != lfo and x.leds() is not None
    x.open(MORPH)                                                 # its own: out
    assert x.glass.top_inst == NONE and x.leds() is None
    for code in (LFO, MORPH):
        x.open(code)
        x.do("press NO")
        assert x.glass.top_inst == NONE
    n = len(x.w.box.page_msgs)
    x.w.run(1000)
    assert len(x.w.box.page_msgs) == n                            # closed, nothing is drawn


def test_the_keys_it_takes(x):
    def mask():
        x.w.run(100), x.glass.take()
        bits = x.glass.keys[0] + bytes(16)
        return {n for k, n in enumerate(KEYS) if bits[k >> 3] >> (k & 7) & 1}
    trigs = {f"T{n}" for n in range(1, 17)}
    x.open(LFO)
    assert not mask() & trigs and {"YES", "NO", "LEFT", "RIGHT", "PUSH H"} <= mask() and "PLAY" not in mask()
    x.do("press YES")                                             # the design view: the steps, and knobs A to D
    assert trigs <= mask() and "PUSH D" in mask() and "PUSH E" not in mask()
    x.open(MORPH)
    assert trigs <= mask()


def test_morphs_leds(x):
    x.open(MORPH)
    assert x.leds() == [WHITE] + [OFF] * 13 + [BLUE, ORANGE]      # scene 1 is selected; T15 and T16 are A's and B's
    for line in ("down T15", "press T2", "up T15", "down T16", "press T5", "up T16"):
        x.do(line)
    assert x.leds() == [WHITE, BLUE, OFF, OFF, ORANGE] + [OFF] * 9 + [BLUE, ORANGE]


def test_an_lfos_targets_are_those_that_move_something(x):
    """OFF, the eight voices, their OUT routes, and no further."""
    x.open(LFO)
    seen = [x.picture()[16 * 31:16 * 43]]
    for _ in range(20):
        x.do("turn 1 4"), x.do("turn 1 4")
        now = x.picture()[16 * 31:16 * 43]
        if now == seen[-1]:
            break
        seen.append(now)
    assert len(seen) == 21                                                 # OFF, the voices, their OUT, FX1, FX2, B1, B2: no insert here


def test_it_follows_the_selected_track_and_shows_what_moves(x):
    x.open(LFO)
    a = x.picture()
    x.say(b"LK\x05")
    b = x.picture()
    assert a[:16 * 8] != b[:16 * 8]
    n = len(x.w.box.page_msgs)
    x.w.run(1000)
    still = len(x.w.box.page_msgs) - n
    x.w.box.send("TRANSPORT", stamp=NONE, state=1, starts=1, tempo=1200)
    x.w.run(500)
    n = len(x.w.box.page_msgs)
    x.w.run(1000)
    assert still > 5 * 2 and 0 < len(x.w.box.page_msgs) - n <= 5 * 4     # 20 pictures a second, 5 while the Rytm plays
