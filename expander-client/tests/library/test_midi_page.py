# SPDX-License-Identifier: GPL-3.0-or-later
"""The MIDI page on the box's screen (services/library/midi_page.cpp) with the real MODULATION behind it: controllers of the Rytm
and of a USB-A device learned for the MORPH fader and its scenes, and cleared. The words are read off the screen."""
import re
from pathlib import Path

import pytest

from lib_world import MODULATION, needs_c
from test_library_pages import Pages

pytestmark = needs_c
FADER, A, B, QP, ALL = range(5)
NAMES = ["LEARN FADER", "LEARN SCENE A", "LEARN SCENE B", "QPERF FADER", "MIDI LEARN"]
TO_MIDI = 10                                                      # its row in the MENU
RYTM, USB = 0x7D, 2


def glyphs():
    """The 3x5 characters as columns, from upstream's font."""
    text = (Path(__file__).parents[2] / "upstream/core/ui/fonts/font3x5.h").read_text()
    cols = [int(v, 16) for ln in text.split("\n") if ln.startswith("    0x") for v in re.findall(r"0x[0-9a-fA-F]+", ln.split("//")[0])]
    return {tuple(cols[3 * k:3 * k + 3]): chr(32 + k) for k in range(len(cols) // 3)}


GLYPHS = glyphs()


class Midi(Pages):
    def __init__(self, card, modulation=True):
        super().__init__(card, modulation=modulation)
        if modulation:
            for route, src in ((1, RYTM), (2, 0x7E)):             # the client mod's two
                self.w.box.send("NOTE_ROUTE", seq=self.w.box.seq(), owner=4, route=route, src=src, chan=0x7F,
                                inst=self.mod.grants[MODULATION].control)
        self.w.pi.midi_plug(USB, "FADERS")
        self.into()

    def into(self):
        self.press("YES", *["UP"] * 11, *["DOWN"] * TO_MIDI, "YES")

    def cc(self, src, ch, cc, v):
        self.w.pi.midi(src, 0xB0 | ch - 1, cc, v, box=0)
        self.w.run(500)

    def text(self, y, x0, n, invert=False):
        px = self.rows(y, y + 5)
        def dot(x, r):
            return (px[16 * r + x // 8] >> (7 - x % 8) & 1) ^ invert if 0 <= x < 128 else 0
        return "".join(GLYPHS.get(tuple(sum(dot(x0 + 4 * k + c, r) << r for r in range(5)) for c in range(3)), "?") for k in range(n))

    def values(self):
        """What each row shows, the one under the cursor marked by >."""
        out = []
        for k, name in enumerate(NAMES):
            y = 11 + 7 * k
            on = bool(self.rows(y - 1, y)[0] & 0x80)
            assert self.text(y, 2, len(name), on) == name
            out.append(">" * on + self.text(y, 127 - 4 * 12, 12, on).strip())
        return out

    def foot(self):
        return self.text(57, 2, 31, True).strip()


@pytest.fixture
def x(tmp_path):
    return Midi(tmp_path)


def test_a_fader_and_two_scenes_are_learned_and_cleared(x):
    assert x.values() == [">-", "-", "-", "MUTED ONLY", "NONE"]
    x.press("YES")
    assert x.values() == [">MOVE IT", "-", "-", "MUTED ONLY", "WAITING"]
    x.cc(USB, 1, 7, 64)
    assert x.values() == [">CC7 CH1", "-", "-", "MUTED ONLY", "1 ROUTE"] and "LEARNED CC7 CH1" in x.foot()
    x.press("DOWN", "YES")
    x.cc(RYTM, 3, 20, 5)
    x.turn(0, 8)
    x.press("YES")
    x.cc(USB, 16, 119, 5)
    assert x.values() == ["CC7 CH1", "CC20 CH3", ">CC119 CH16", "MUTED ONLY", "3 ROUTES"]
    x.w.run(500)
    x.press("UP", "UP", "YES")                                    # again: in place of the one it had
    x.cc(USB, 1, 8, 64)
    assert x.values() == [">CC8 CH1", "CC20 CH3", "CC119 CH16", "MUTED ONLY", "3 ROUTES"]
    x.press("DOWN", "DOWN", "DOWN", "DOWN", "YES")
    assert "YES: CLEAR ALL" in x.foot()
    x.press("NO")
    assert x.values()[ALL] == ">3 ROUTES" and "KEPT" in x.foot()
    x.press("YES", "YES")
    assert x.values() == ["-", "-", "-", "MUTED ONLY", ">NONE"]


def test_yes_and_no_stop_a_learn(x):
    x.press("YES", "YES")
    assert x.values() == [">-", "-", "-", "MUTED ONLY", "NONE"]
    x.cc(USB, 1, 7, 64)
    assert x.values()[FADER] == ">-"
    x.press("YES", "DOWN", "DOWN", "DOWN", "DOWN", "YES")               # by MIDI LEARN's row
    assert x.values()[ALL] == ">NONE"
    x.press("UP", "UP", "YES", "NO")                              # leaving
    x.cc(USB, 1, 7, 64)
    x.into()
    assert x.values() == [">-", "-", "-", "MUTED ONLY", "NONE"]


def test_the_quick_perf_knob_as_the_fader(x):
    x.press("DOWN", "DOWN", "DOWN")
    assert x.values()[QP] == ">MUTED ONLY" and "YES / B: SET" in x.foot()
    x.press("YES")
    assert x.values()[QP] == ">OFF" and "PERF ONLY" in x.foot()
    x.turn(1, 8)
    assert x.values()[QP] == ">ALWAYS"
    x.turn(1, 8)                                                  # the last one
    assert x.values()[QP] == ">ALWAYS"
    x.press("NO")
    x.into()
    x.press("DOWN", "DOWN", "DOWN")
    assert x.values()[QP] == ">ALWAYS"                            # Modulation has it
    x.press("YES")
    assert x.values()[QP] == ">MUTED ONLY" and "MUTED: THE KNOB" in x.foot()


def test_a_console_line_shows_here(x):
    say = lambda s: (x.w.box.send("MSG", inst=x.mod.grants[MODULATION].control, stamp=0x3FFF, data=b"\x60\x01" + s), x.w.run(500))   # noqa: E731
    say(b"learn=V3:P1:10")
    assert x.values() == [">-", "-", "-", "MUTED ONLY", "WAITING"]
    x.cc(USB, 1, 9, 1)
    assert x.values() == [">-", "-", "-", "MUTED ONLY", "1 ROUTE"]


def test_without_modulation_it_says_so(tmp_path):
    x = Midi(tmp_path, modulation=False)
    assert "NOT READY" in x.foot()
    x.press("YES", "NO")
    assert not x.closed()                                         # on SIDECAR
