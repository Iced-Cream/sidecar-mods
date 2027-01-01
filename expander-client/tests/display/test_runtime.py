# SPDX-License-Identifier: GPL-3.0-or-later
"""The DISPLAY service on the expander runtime itself (its C runtime on the host, over its simulated wire, with a display
that is a frame in memory): what the pages alone cannot show. The pages are compared with upstream's in run_twin.py. Run by
`make test-display` in ../../services, with an expander-runtime checkout's tests/ on the path."""
import os
from pathlib import Path

import pytest

import test_loop
import test_panel
from sim.box import Mod, ModReq
from test_panel import DOWN, MOVE, UP, lib, touch
from world import CODEC

K, NONE = CODEC.kind, CODEC.const["NONE14"]
BLOB = Path(os.environ["DISPLAY_EXB"]).read_bytes()
DISPLAY = 15
LINE, SHOW, WANTS = 0x60, 0x72, 0x74
HOME, SOUND = 0, 1
NOBODY = 0xFFFF


class Bench(test_panel.Bench):
    """A box with THRU and `n` mods with the service each, as request 15."""

    def __init__(self, split=True, n=1, size=(800, 480), card=None, up=True):
        self.size = size
        lib().rt_test_loop_display(*size, 60), lib().rt_test_loop_full(64 << 20)   # with every service: Display talks to the web page
        self.sim = test_loop.Sim()
        self.pi = test_loop.LoopPi(self.sim, 1, split=split, card=card)
        link = test_loop.Link(self.sim, CODEC)
        self.pi.attach(link)
        self.mods = [Mod(4 + k, items=[(K.BLOB, "DISPLAY", BLOB, 1)], requests=[ModReq(DISPLAY, [], control="DISPLAY")])
                     for k in range(n)]
        self.box = test_loop.Box(self.sim, CODEC, link, box_id=0x2000, profile=self.profile(None),
                                 mods=[test_loop.thru_mod()] + self.mods, seed=20)
        self.box.boot()
        assert self.sim.until(lambda: all(DISPLAY in m.grants for m in self.mods), 120_000), [i.code for i in self.mods[0].items]
        self.sim.run(300)
        for k in range(n if up else 0):
            self.send(SHOW, 1, HOME, k=n - 1 - k)               # the first mod's is the last to ask, and shows
            self.sim.run(300)

    def h(self, k=0):
        return self.mods[k].grants[DISPLAY].control

    def picture(self):
        w, h = self.size
        return lib().plat_host_shown()[:w * h]

    def lines(self, k=0):
        return [bytes(m[2:]).decode() for _, m in self.mods[k].msgs if m[0] == LINE]

    def line(self, text, ms=100, k=0):
        self.send(LINE, 1, *text.encode(), k=k)
        self.sim.run(ms)

    def page(self, n, ms=400):
        self.send(SHOW, 1, n)
        self.sim.run(ms)
        return self.picture()

    def finger(self, kind, x, y, ms=60):
        touch(kind, 0, x, y)
        self.sim.run(ms)

    def tap(self, x, y):
        self.finger(DOWN, x, y), self.finger(UP, x, y)


@pytest.fixture
def bench():
    made = []

    def make(**kw):
        made.append(Bench(**kw))
        return made[-1]

    yield make
    for b in made:
        b.pi.close()
    lib().rt_test_loop_display(0, 0, 0), lib().rt_test_loop_full(0)


def colours(p):
    return len(set(p))


@pytest.mark.parametrize("split", [False, True], ids=["one-core", "split"])
def test_the_mods_first_word_brings_the_pages_up_and_they_draw_only_what_moves(bench, split):
    b = bench(split=split, up=False)
    assert b["shown"] == NOBODY                                 # no step before the first event
    home = b.page(HOME)
    assert b["shown"] == b.h() and b["ended"] == b["long"] == 0
    assert colours(home) > 8 and sum(1 for c in home if c) > 20_000
    b.sim.run(8000)                                             # the link's banner is over, nothing was touched
    draws = b["draws"]
    b.sim.run(3000)
    assert b["draws"] - draws <= 3 * 4 + 1                      # upstream's own timer of 250 ms, with nothing to paint


def test_the_mod_turns_the_pages_and_so_does_a_finger(bench):
    b = bench()
    b.sim.run(8000)
    home, sound = b.picture(), b.page(SOUND, 1500)
    assert sound != home and b.page(HOME, 1500) == home
    b.tap(755, 450)                                             # T8 SET, in the column of keys
    b.sim.run(1500)
    assert b.picture() == sound


def test_a_key_on_a_page_is_a_line_to_the_mod(bench):
    b = bench()
    b.page(SOUND)
    assert b.lines() == []
    b.tap(88, 150)                                              # ENGINE, MIDI NOTES: OFF
    b.sim.run(100)
    assert b.lines() == ["notes=0"]


def test_what_is_on_a_page_is_told_to_the_mod(bench):
    b = bench()
    def page():
        return [m[2] for _, m in b.mods[0].msgs if m[0] == WANTS][-1]
    assert page() == HOME
    b.page(SOUND)
    assert page() == SOUND


def test_its_settings_are_kept_on_the_card(bench, tmp_path):
    (tmp_path / "Expander").mkdir()
    b = bench(card=tmp_path)
    b.sim.run(8000)
    oled = b.picture()
    b.line("uistyle=sidecar", 1500)
    b.line("brightness=900", 100)                               # not one it takes: as it was
    sidecar = b.picture()
    assert sidecar != oled and colours(sidecar) > colours(oled)
    b.sim.run(3000)
    b.pi.close()
    again = bench(card=tmp_path)
    again.sim.run(9500)
    assert again.picture() == sidecar


def test_two_instances_do_not_meet_and_the_first_comes_back(bench):
    """Both draw with one set of globals, those of the loaded copy: each starts from the image kept at its load."""
    b = bench(n=2)
    b.sim.run(8000)
    home = b.picture()
    b.page(SOUND)
    b.sim.run(4000)
    sound = b.picture()
    b.send(SHOW, 1, HOME, k=1)
    b.sim.run(9000)
    assert b["shown"] == b.h(1) and b.picture() == home
    b.tap(755, 450)                                             # its own finger, its own page
    b.sim.run(4000)
    assert b.picture() == sound
    b.tap(755, 30)
    b.sim.run(4000)
    assert b.picture() == home
    b.mods[1].release(DISPLAY)
    b.sim.run(9000)
    assert b["shown"] == b.h(0) and b["ended"] == 0 and b.picture() == sound     # where it was, with what it had


def test_the_screen_saver_and_the_touch_that_only_wakes(bench):
    b = bench()
    b.page(SOUND)
    b.line("screensaver=1", 55_000)
    lit = b.picture()
    assert colours(lit) > 8
    b.sim.run(7_000)
    assert set(b.picture()) == {0} and b["blank"] == 1          # black, and the display told
    b.tap(88, 150)                                              # on a key: it wakes the screen and presses nothing
    b.sim.run(500)
    assert b.picture() == lit and b.lines() == [] and b["blank"] == 0
    b.tap(88, 150)
    b.sim.run(100)
    assert b.lines() == ["notes=0"]


@pytest.mark.parametrize("size,x,y", [((1920, 1080), 755 * 2.4, 450 * 2.25), ((1024, 768), 960, 84 + 562), ((640, 480), 0, 0)],
                         ids=["bigger", "between", "smaller"])
def test_a_display_of_another_size(bench, size, x, y):
    b = bench(size=size)
    b.sim.run(1500)
    home = b.picture()
    w, h = size
    assert b["ended"] == b["long"] == 0 and colours(home) > 8
    right = [home[r * w + w - 60:r * w + w - 4] for r in range(0, h, 7)]
    assert any(any(r) for r in right)                           # over the whole width
    if x:
        b.tap(int(x), int(y))
        b.sim.run(500)
        assert b.picture() != home

