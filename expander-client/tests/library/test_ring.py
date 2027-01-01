# SPDX-License-Identifier: GPL-3.0-or-later
"""LEFT and RIGHT through all pages as in 0.5.3: MASTER (MODULATION's) and SONG (PLAY's) stand among LIBRARY's (services/common/library_link.h).
And what PLAY tells LIBRARY of the keyboards."""
import pytest

from lib_world import LIBRARY, MODULATION, NONE, PLAY, needs_c
from test_library_pages import NO_MACHINE, Pages
from test_midi_page import GLYPHS

pytestmark = needs_c


def text(px, y, x0, n=31):
    bit = lambda c, r: (px[16 * r + c // 8] >> (7 - c % 8) & 1) ^ 1 if c < 128 else 0              # noqa: E731
    return "".join(GLYPHS.get(tuple(sum(bit(x0 + 4 * k + c, y + r) << r for r in range(5)) for c in range(3)), "?") for k in range(n)).strip()


class Ring(Pages):
    """The box's stack of pages, which a page is put on top of."""

    def __init__(self, card, **kw):
        self.stack, self.seen_all = [], 0
        super().__init__(card, **kw)

    def answer(self):
        while self.seen_all < len(self.w.box.page_msgs):
            _, m = self.w.box.page_msgs[self.seen_all]
            self.seen_all += 1
            if m.name != "PAGE_WANT":
                continue
            top = self.stack[-1:]
            if m.inst in self.stack:
                self.stack.remove(m.inst)
            if m.open:
                self.stack.append(m.inst)
            if self.stack[-1:] != top:
                self.glass.top(self.stack[-1] if self.stack else NONE)
                self.w.run(300)

    def press(self, *names):
        super().press(*names)
        self.w.run(300), self.answer()

    def on(self):
        """The page that is up: whose, its title, its place in the title bar and how many there are (0, 0 without dots)."""
        px = self.picture()
        bar = [[(px[16 * r + c // 8] >> (7 - c % 8) & 1) ^ 1 for c in range(128)] for r in range(9)]
        n, page, c = 0, 0, 124                                    # the last dot's middle; a dot is one pixel, the page's own 3 by 3
        while bar[4][c] and not bar[2][c] and not bar[6][c] and bar[4][c - 1] == bar[3][c - 1]:          # (else words before them)
            page = n if bar[3][c - 1] else page
            n, c = n + 1, c - 4
        who = {self.mod.grants[g].control: name for g, name in ((LIBRARY, "LIBRARY"), (MODULATION, "MODULATION"), (PLAY, "PLAY")) if g in self.mod.grants}
        return who.get(self.glass.top_inst), text(px, 2, 2, 14), n - page, n

    def go(self, key, n):
        out = [self.on()[1:]]
        for _ in range(n):
            self.press(key)
            out.append(self.on()[1:])
        return out


@pytest.fixture
def x(tmp_path):
    return Ring(tmp_path, modulation=True, play=True)


OWN = ["SIDECAR", "SYSTEM", "REC", "SCOPE", "SAMPLE", "AUTO", "USER SLOTS"]


def names(went):
    return [n.split("  ")[0].split(" 0.")[0] for n, _, _ in went]


def test_right_and_left_go_through_song_and_master(x):
    x.rytm()
    went = x.go("RIGHT", 8)
    assert names(went) == [*OWN, "PROJECT", "SIDECAR"]            # neither has a thing to show
    assert [p for _, *p in went[:7]] == [[k, 8] for k in range(1, 8)]
    x.rytm([0x00] + [NO_MACHINE] * 7)                             # a machine of Sidecar's: MASTER
    x.w.run(1100)
    went = x.go("RIGHT", 10)
    assert names(went) == [*OWN, "MASTER", "MASTER EQ", "PROJECT", "SIDECAR"] and [p for _, *p in went[:8]] == [[k, 9] for k in range(1, 9)]
    assert names(x.go("LEFT", 4)) == ["SIDECAR", "PROJECT", "MASTER EQ", "MASTER", "USER SLOTS"]
    x.press("NO", "NO")
    assert x.closed()
    x.w.box.send("MSG", inst=x.mod.grants[PLAY].control, stamp=NONE, data=b"\x49\1\1\6")   # SONG by its key: then it is one of them
    x.w.run(1300), x.answer()
    assert x.on() == ("PLAY", "SIDECAR SONG", 9, 10)
    assert names(x.go("LEFT", 3))[1:] == ["MASTER", "USER SLOTS", "AUTO"]
    assert names(x.go("RIGHT", 5)) == ["AUTO", "USER SLOTS", "MASTER", "MASTER EQ", "SIDECAR SONG", "PROJECT"]
    assert x.stack == [x.library]                                 # each closed as the next came


def test_no_on_master_goes_to_sidecar_as_from_any_page(x):
    x.rytm([0x00] + [NO_MACHINE] * 7)
    x.w.run(1100)
    x.press("LEFT", "LEFT")
    assert x.on()[1] == "MASTER"
    x.press("NO")
    assert x.on()[:2] == ("LIBRARY", "SIDECAR")
    x.press("NO")
    assert x.closed()


def test_the_last_key_of_a_keyboard_is_named(x):
    foot = lambda: text(x.picture(), 57, 2)                        # noqa: E731
    assert foot() == "YES: MENU  NO: LEAVE"
    play = x.mod.grants[PLAY].control
    x.w.box.send("NOTE_ROUTE", seq=x.w.box.seq(), owner=4, route=1, src=0x7E, chan=0x7F, inst=play)
    x.w.pi.midi_plug(2, "MPKMINI")
    x.w.box.send("MSG", inst=play, stamp=NONE, data=b"\x49\1\2\3")
    x.w.run(100)
    x.w.pi.midi(2, 0x90, 60, 100, box=0), x.w.run(1200)
    assert foot() == "KEYS > CP RYTM"
    x.w.box.send("MSG", inst=play, stamp=NONE, data=b"\x33\1" + bytes([0x7F] * 12 + [0, 1 << 3])), x.w.run(100)   # the MIDI machine: PLAY's keys
    x.w.pi.midi(2, 0x90, 64, 100, box=0), x.w.run(1200)
    assert foot() == "KEYS > CP POLY"
    x.press("YES", *["UP"] * 18, *["DOWN"] * 15, "YES")
    x.press(*["DOWN"] * 5)
    px = x.picture()
    assert [text(px, 46, x0, n) for x0, n in ((2, 4), (99, 7))] == ["LAST", "CP POLY"]   # (the row under the cursor)
