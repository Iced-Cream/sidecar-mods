# SPDX-License-Identifier: GPL-3.0-or-later
"""The Library's pages on the box's screen besides REC (test_rec_page.py), SAMPLE and AUTO (test_samp_pages.py): which shows and how one leads to another, SIDECAR,
SYSTEM and USER SLOTS against 0.5.3's own pictures (golden/pages.txt, pages_oracle.cpp), the MENU and KEYS, USB-C, and a browser
paired with the code on the screen."""
import hashlib
import hmac
import os
import struct
import urllib.parse
from pathlib import Path

import crt
import pytest
import test_pages                                                 # expander-runtime's

from lib_world import KEYS, NONE, SIDECAR, needs_c
from test_rec_page import FOOT, HEAD, Page
from test_user_slots import install

import xrt                                                        # (expander-runtime's tools/, which its tests put on the path)

pytestmark = needs_c
GOLDEN = {n: bytes.fromhex(h) for n, h in map(str.split, open(Path(__file__).with_name("golden") / "pages.txt"))}
NO_MACHINE, MIDI, SAMPLER = 0x7F, 0x01, 0x21
REC, MENU, SIDECAR_CODE = 7, 0, 10


class Pages(Page):
    def __init__(self, card, code=SIDECAR_CODE, **kw):
        super().__init__(card, **kw)
        self.open(code)

    def open(self, code):
        """A shortcut of the box's; the box opens the page or closes it as the service asks."""
        self.tell(bytes([*b"PO", code]))
        self.answer()

    def answer(self):
        for on in self.wants():
            self.glass.top(self.library if on else NONE)
            self.w.run(300)

    def press(self, *names):
        for n in names:
            self.key(n)
            self.answer()

    def closed(self):
        return self.glass.top_inst == NONE

    def picture(self):
        self.w.run(400)
        return self.rows(0, 64)

    def board(self, **figures):
        """The runtime's figures (exb_board), new once a second while the box's sound runs."""
        for blocks in (1, 2):
            self.w.pi.board(blocks=blocks, **figures)
            self.w.run(1000)

    def usb_c(self, mode, now, os=0):
        """exb_board with the USB-C port's mode (1 cmdline.txt's, 2 class, 3 the mirror), what it is now (EXB_USB_C_SHOWS_*) and whether OS updates pass."""
        crt.lib().rt_test_board(self.w.pi.rt, 0, struct.pack("<4B9h3H6I4B", *bytes(4), *[-1] * 9, *bytes(3), *bytes(6), mode, now, os, 0))
        self.w.run(1000)

    def told(self, head):
        return [bytes(m) for _, m in self.mod.msgs if bytes(m[:len(head)]) == head]

    def rytm(self, machines=(NO_MACHINE,) * 8, fx=(0, 0, 0, 0), ip=0):
        self.tell(bytes([*b"PT", *machines, *fx, *(ip >> 7 * k & 127 for k in range(5))]))


def same(got, name, rows=(0, 64), but=()):
    """As 0.5.3's picture, less the title bar's dots (how many pages there are) and the parts (x0, x1, y0, y1) `but`."""
    want, off = GOLDEN[name], []
    for y in range(*rows):
        for x in range(128):
            if (y < 9 and x >= 71) or any(a <= x < b and c <= y < d for a, b, c, d in but):
                continue
            if (want[16 * y + x // 8] ^ got[16 * y + x // 8]) >> (7 - x % 8) & 1:
                off.append((x, y))
    assert not off, (name, len(off), off[:8])


@pytest.fixture
def x(tmp_path):
    return Pages(tmp_path)


# ---- the pictures
def test_sidecar_is_0_5_3s_page(x):
    x.rytm()
    same(x.picture(), "nothing")
    x.rytm([0x00, 0x08, 0x08, 0x10, 0x28, 0x48, SAMPLER, MIDI], (8, 0, 3, 1))
    same(x.picture(), "tracks")
    x.rytm([0x40, 0x70, 0x20] + [NO_MACHINE] * 5, (65, 1, 18, 0))
    same(x.picture(), "user")


def slots(x):
    """U1 plays, U3's plugin is not here (its name is not known, so its id shows), the others are empty."""
    for name, title, kind in (("org.synth", "SYNTH", "machine"), ("org.drum", "DRUM", "machine"), ("org.echo", "ECHO", "effect")):
        install(x, name, kind=kind, title=title)
    x.pool("um=assign:1:org.synth"), x.pool("um=put:3:gone:1.0.0")
    offer = [m for m in x.told(b"US") if m[2] == 0][-1]
    x.tell(b"UR\0\1" + offer[8:12])
    x.w.run(100)


def test_system_is_0_5_3s_page(x):
    slots(x)
    x.rytm(ip=192 << 24 | 168 << 16 | 1 << 8 | 20)
    x.press("RIGHT")
    said = dict(net=2, via=1, underruns=3, load=(-1, 120, 640, 55))
    x.board(**said)
    same(x.picture(), "system")
    x.w.run(3000)
    assert x.rows(37, 42) != GOLDEN["system"][16 * 37:16 * 42]    # OB STOP: its blocks stand still
    x.board(**{**said, "via": 0})
    assert x.rows(*FOOT) != GOLDEN["system"][16 * FOOT[0]:]       # ETH UP
    x.board(**said)
    foot = x.rows(*FOOT)
    x.rytm(), x.board()
    assert x.picture()[16 * FOOT[0]:] != foot
    x.open(REC), x.press("YES")                                   # a take
    x.board(**said)
    x.open(SIDECAR_CODE), x.press("RIGHT")
    same(x.picture(), "recording", (0, 28)), same(x.picture(), "recording", (28, 34), [(82, 128, 28, 34)])   # less its time


def test_user_slots_is_0_5_3s_page_and_sets_a_slot(x):
    slots(x)
    x.press("LEFT", "LEFT")                                       # before PROJECT, the ring's last
    same(x.picture(), "slots")
    x.press("DOWN"), x.turn(1, 8)
    same(x.picture(), "slots-pick-1")
    x.w.run(400), x.turn(1, 8)
    same(x.picture(), "slots-pick-2")
    x.key("YES", 60)
    x.w.run(100)
    same(x.rows(0, 64), "slots-set")
    assert x.pool("um").count("org.drum") == 1
    x.w.run(3000)
    x.press(*["DOWN"] * 5)
    same(x.picture(), "slots-effects")


# ---- from page to page
def test_the_shortcuts_the_ring_and_no(x):
    sidecar = x.picture()
    x.press("RIGHT")
    system = x.picture()
    x.press("DOWN")                                               # the next one too
    assert x.leds() is not None                                   # REC
    x.press("LEFT")
    assert x.picture() == system
    x.press("NO")
    assert x.picture() == sidecar and not x.closed()
    x.press("NO")
    assert x.closed()
    x.open(REC)
    assert x.leds() is not None
    x.open(SIDECAR_CODE)                                          # another page's keys: that one
    assert x.picture() == sidecar and x.leds() is None
    x.open(SIDECAR_CODE)                                          # its own: out
    assert x.closed()
    x.open(REC), x.press("NO")                                    # put up by its keys: NO leaves
    assert x.closed()


def test_the_box_opens_it_unasked_as_the_expander_menu_does(x):
    first = x.picture()
    x.press("RIGHT", "NO", "NO")
    assert x.closed()
    x.glass.top(x.library)
    assert x.picture() == first


def test_the_menu_leads_to_every_page_and_to_plays(x):
    first = x.picture()
    x.usb_c(2, 1)                                                 # (a runtime with the setting)
    x.press("YES")
    menu, seen = x.picture(), []
    assert menu != first
    for n in range(22):
        now = x.picture()
        if seen and now == seen[-1]:
            break
        seen.append(now)
        x.press("DOWN")
    rows = len(seen)
    assert rows == 19                                             # POLY CONFIG ARP SAMPLE AUTO SONG REC SCOPE LFO MORPH SAMPLE EDIT PROJECT STATUS SYSTEM USER SLOTS FILL MIDI USB-C WEB UI KEYS
    x.press(*["UP"] * rows)
    assert x.picture() == menu
    shown = []
    for n in range(rows):
        x.press(*["DOWN"] * n)
        before = len(x.told(b"PO"))
        x.press("YES")
        others = {0: 39, 1: 38, 4: 6, 7: 33, 8: 14, 14: 16}                      # Play's and Modulation's: the mod asks it, and SIDECAR waits under it
        if n in others:
            assert x.told(b"PO")[before:] == [bytes([*b"PO", others[n]])] and x.picture() == first
        else:
            assert len(x.told(b"PO")) == before
            shown.append(x.picture())
            if n != 11:
                x.press("NO")
        assert x.picture() == first and not x.closed(), n         # NO: a level up
        x.press("YES"), x.press(*["UP"] * rows)
        assert x.picture() == menu
    assert len(set(shown)) == 13 and shown[6] == first
    x.press("NO", "NO")
    assert x.closed()


# ---- pairing
class Browser:
    """What sign.js does with a code (expander-runtime tests/test_pairing.py)."""

    def __init__(self, x):
        self.x = x

    def raw(self, method, target):
        return self.x.raw(method, target, port=test_pages.PORT, sign=False)

    def pair(self, code):
        self.x.w.run(300)
        secret = os.urandom(32)
        a = xrt.x25519(secret).hex()
        r = self.raw("POST", "/_x/pair?a=" + a)
        if r.status != 200:
            return r.status
        g = r.json()
        key = hmac.new(xrt.x25519(secret, bytes.fromhex(g["b"])), f"XRT1 pair\n{g['mod']}\n{a}\n{g['b']}".encode(), hashlib.sha256).digest()
        proof = hmac.new(key, b"XRT1 code\n" + code.encode(), hashlib.sha256).hexdigest()
        return self.raw("POST", "/_x/pair?" + urllib.parse.urlencode({"id": g["id"], "name": "", "proof": proof})).status

    def shown(self):
        return self.raw("GET", "/_x/pair").json()["shown"]


def allow(x):
    assert x.api("PUT", f"/api/pages/{SIDECAR:08x}/by-code?grants=status").json() == {"by_code": ["status"]}


def pairing(x):
    x.press("YES", *["DOWN"] * 17, "YES")


def font():
    """The 3x5 characters 0-9 as columns, from upstream's font."""
    text = (Path(__file__).parents[2] / "upstream/core/ui/fonts/font3x5.h").read_text()
    cols = [int(v, 16) for ln in text.split("\n") if ln.startswith("    0x") for v in ln.split("//")[0].replace(",", " ").split()]
    return {tuple(cols[3 * (0x10 + d):3 * (0x10 + d) + 3]): str(d) for d in range(10)}


def read(x, y, x0):
    """The code on the screen: 9 characters, 4 pixels each, from x0."""
    px, glyphs, out = x.rows(y, y + 5), font(), ""
    for k in range(9):
        col = tuple(sum((px[16 * r + (x0 + 4 * k + c) // 8] >> (7 - (x0 + 4 * k + c) % 8) & 1) << r for r in range(5)) for c in range(3))
        out += glyphs.get(col, " ")
    assert out[4] == " " and out.replace(" ", "").isdigit() and len(out.replace(" ", "")) == 8, out
    return out.replace(" ", "")


def test_a_browser_pairs_with_the_code_on_the_screen(x):
    b = Browser(x)
    allow(x)
    pairing(x)
    idle = x.picture()
    assert not b.shown()                                          # not before it is asked for
    x.press("YES")
    code = read(x, 27, 47)
    assert b.shown() and x.picture() != idle
    x.press("NO")                                                 # on SIDECAR too
    assert read(x, 31, 37 + 20) == code
    assert b.pair(f"{(int(code) + 1) % 10 ** 8:08d}") == 403 and b.pair(code) == 200
    x.w.run(400)
    assert not b.shown() and not any(x.rows(31, 37))
    for _, m in x.mod.msgs:                                       # it was on the screen only
        assert code.encode() not in bytes(m)


def test_a_new_code_ends_the_last_and_leaving_the_pages_ends_it(x):
    b = Browser(x)
    allow(x)
    pairing(x)
    x.press("YES")
    old = read(x, 27, 47)
    x.press("YES")
    new = read(x, 27, 47)
    assert new != old and b.pair(old) == 403
    x.press("NO", "NO")
    assert x.closed() and not b.shown() and b.pair(new) == 409
    x.open(SIDECAR_CODE)
    assert not any(x.rows(31, 37))


def test_a_code_ends_by_itself_and_one_that_is_not_allowed_is_said(x):
    pairing(x)
    idle = x.picture()
    x.press("YES")
    no = x.picture()
    assert no != idle
    allow(x)
    x.press("YES")
    read(x, 27, 47)
    x.w.run(121_000)
    ended = x.picture()
    assert not Browser(x).shown() and ended not in (idle, no) and any(ended[16 * HEAD[0]:])


def test_no_call_is_refused_and_no_step_muted(x):
    before = x.w.pi.inst()["calls_refused"]
    allow(x), pairing(x)
    x.press("YES", "NO", "RIGHT", "RIGHT", "RIGHT", "RIGHT", "NO", "NO")
    assert x.w.pi.inst()["calls_refused"] == before and x.w.pi.inst()["steps_muted"] == 0
    assert set(KEYS) >= {"YES", "NO"}
