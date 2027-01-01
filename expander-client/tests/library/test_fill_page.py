# SPDX-License-Identifier: GPL-3.0-or-later
"""What FILL's page (Play) has from Library: the last quick load on the track's list, and the presets of a user slot's plugin. Both
services on the runtime. What the page makes of them, to the values it writes: ../play/check_service.py."""
import pytest

import lib_world
from lib_world import NONE, needs_c
from test_bank_list import DOWN, DSPS, GRAN, RIGHT, YES, Listed
from test_library_pages import Pages
from test_user_presets import V2, ID, folder
from test_user_slots import install

pytestmark = needs_c
FILL, NO_MACHINE = 16, 0x7F


def fill(x, flag, track=0):
    """FILL's page opens on the track: the values of FROM and TO (upstream's page_fill.cpp: the second and the third row, left)"""
    play = x.mod.grants[lib_world.PLAY].control

    def say(*d, ms=100):
        x.w.box.send("MSG", inst=play, stamp=NONE, data=bytes(d))
        x.w.run(ms)
    say(0x33, 1, *(flag if t == track else NO_MACHINE for t in range(12)), 0, 0)
    for t in (track + 1, track):                                  # (the page keeps what it has until it opens on another track)
        say(0x49, 1, 2, t)
        say(0x49, 1, 1, FILL)
    x.glass.top(play)
    return values(x)


def values(x):
    x.w.run(600)
    px = x.rows(0, 64)
    cell = [tuple(px[16 * y + c // 8] >> (7 - c % 8) & 1 for y in range(a, a + 8) for c in range(26, 62)) for a in (10, 19, 28)]
    assert all(any(c) for c in cell)
    return cell


@pytest.mark.parametrize("machine", [DSPS, GRAN])
def test_from_and_to_are_the_last_quick_load(tmp_path, machine):
    x = Listed(tmp_path, machine, play=True)
    vals = ["64"] * 16
    vals[10 if machine == DSPS else 0] = "1"
    x.set(vals)
    x.w.run(1500)
    _, a, b = fill(x, machine)
    assert a == b, "the sample that the kit plays"
    x.glass.top(x.library)
    x.list(10 if machine == DSPS else 0)
    x.key(DOWN), x.key(DOWN)
    x.key(YES, 2)
    x.w.run(500)
    x.key(DOWN), x.key(DOWN), x.key(RIGHT)                        # a folder,
    x.w.run(500)
    x.key(DOWN)
    for _ in range(2):                                            # ... and two of its files, a row each
        x.key(RIGHT), x.w.run(800)
        x.key(RIGHT), x.w.run(800)                                # the list, then the files again, on the next one
    x.pb(1, 0)
    _, a, b = fill(x, machine)
    assert a != b, "the first and the last"


class Presets(Pages):
    def __init__(self, card):
        super().__init__(card, machine="V2 TEST", play=True)
        self.project("ONE")
        self.w.run(1000)
        install(self, ID)
        self.pool(f"um=assign:1:{ID}")


@pytest.mark.skipif(not V2.exists(), reason="make -C ../plugins v2_test")
def test_a_plugins_presets_have_their_names(tmp_path, monkeypatch):
    monkeypatch.setitem(lib_world.BLOB, "V2 TEST", str(V2.with_suffix("")))
    d = folder(tmp_path)
    x = Presets(tmp_path)
    none = fill(x, 0x50)                                          # its knobs are dials: VELOCITY alone
    for name in ("Loud", "Native", "Quiet"):
        (d / f"{name}.txt").write_bytes(b"P2 1")
    x.pool("um=presets")
    x.w.run(1000)
    target, a, b = values(x)
    assert target != none[0] and a != b, "PRESET, while the page is open"
    (d / "Loud.txt").rename(d / "Dim.txt")
    x.pool("um=presets")
    x.w.run(1000)
    again = fill(x, 0x50)
    assert again[0] == target and again[1] != a and again[2] == b
