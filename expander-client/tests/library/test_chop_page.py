# SPDX-License-Identifier: GPL-3.0-or-later
"""CHOP's slice editor on the box's screen (services/library/chop_page.h), with a real CHOP on BD: the keys and turns of
golden/chop_page.script, each picture compared with the one 0.5.3's own code drew for them (golden/chop_page.txt,
chop_page_oracle.cpp); and what the pictures do not show: opening, the edits' map, auditions, LAZY, RESAMPLE and RSET."""
import struct
from pathlib import Path

import pytest
import test_blobs_run as t

from lib_world import KEYS, needs_c
from test_library_pages import SIDECAR_CODE, Pages
from test_rec_page import Page

pytestmark = needs_c
HERE = Path(__file__).with_name("golden")
GOLDEN = {n: bytes.fromhex(h) for n, h in map(str.split, open(HERE / "chop_page.txt"))}
CHOP, NO_MACHINE = 0x18, 0x7F
A, B, C, D, E, F, G, H = range(8)
WAVE = (22, 43)                                                   # rows
FRAMES, HIT = 96000, 12000
_UP = KEYS.index("UP")


def sample():
    """The oracle's: eight hits of a falling saw."""
    def at(n):
        i, left = n % HIT, 9000 - n % HIT
        v = (n * (37 + 11 * (n // HIT)) % 2001 - 1000) * (left >> 4)
        return int(v / 24) if left > 0 else 0                     # (to zero, as C)
    return [at(n) for n in range(FRAMES)]


PCM = sample()


def wav(pcm, rate=48000):
    data = struct.pack(f"<{len(pcm)}h", *pcm)
    return b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, rate, 2 * rate, 2, 16) + b"data" + struct.pack("<I", len(data)) + data


class Editor(Pages):
    def __init__(self, card, row="A001", **kw):
        folder = card / "Expander" / "shared" / "Samples"
        self.shared = card / "Expander" / "shared"
        folder.mkdir(parents=True, exist_ok=True)
        (folder / "hits.wav").write_bytes(wav(PCM))
        Page.__init__(self, card, machine="CHOP", **kw)
        self.open(SIDECAR_CODE)
        self.indexed()
        self.pool("pool=smp:replace:A001:/shared/Samples/hits.wav:force")
        t.param(self.w, self.voice, 0, *[v * 128 for v in (0, 1, 64, 0, 0, 0, 0, 127)], *[0] * 8)
        self.select(row)
        self.w.run(1500)
        self.rytm([CHOP] + [NO_MACHINE] * 7)
        self.w.run(300)

    def edit(self, track=0):
        self.tell(bytes([*b"PO", 34, track]))
        self.answer()
        self.w.run(300)                                           # the outline comes in pieces

    def keyed(self, name, down):
        name = f"PUSH {name[4]}" if name.startswith("PUSH") else name
        self.w.box.send("PAGE_INPUT", kind=1 if down else 0, code=KEYS.index(name), value=0)

    def do(self, line):
        what, *a = line.split()
        if what == "wait":
            return self.w.run(int(a[0]))
        if what == "lat":
            return self.pool(f"chop=lat:{a[0]}")
        if what == "open":
            return self.edit(int(a[0]))
        if what == "turn":
            self.w.box.send("PAGE_INPUT", kind=2, code=int(a[0]), value=64 + int(a[1]))
        if what in ("press", "down"):
            self.keyed(a[0], True)
        if what in ("press", "up"):
            self.keyed(a[0], False)
        self.w.run(200)

    def run(self, *lines):
        for line in lines:
            self.do(line)

    def shot(self):
        self.glass.take()
        return bytes(self.glass.px)

    def map(self):
        """The slices as the console has them, a line of text each."""
        said = self.pool("chop=map:0")
        assert "slices" in said, said
        return said.split(": ", 2)[2]

    def spans(self):
        return [tuple(map(int, w.split(":")[1].split("-"))) for w in self.map().split() if w.count("-") == 1 and w[-1].isdigit() and ":" in w]

    def saved(self):
        return {str(p.relative_to(self.shared)): p.read_text() for p in self.shared.glob("CHOP/**/*.sfz")}

    def loud(self, ms):
        start = self.pi.heard_frames(self.w.port)
        self.w.run(ms)
        return max(max(map(abs, ch), default=0) for ch in self.pi.heard(self.w.port, start)[:2])


def off(want, got, but=()):
    return [(c, y) for y in range(64) for c in range(128)
            if (want[16 * y + c // 8] ^ got[16 * y + c // 8]) >> (7 - c % 8) & 1 and not any(a <= c < b and p <= y < q for a, b, p, q in but)]


@pytest.fixture
def x(tmp_path):
    return Editor(tmp_path)


def test_every_picture_is_0_5_3s(x):
    bad = {}
    for line in open(HERE / "chop_page.script"):
        if line[0] == "#":
            continue
        if not line.startswith("show"):
            x.do(line)
            continue
        name = line.split()[1]
        but = [(0, 128, *WAVE)] if name == "lazy" else []         # its playhead runs
        if name.startswith("turn"):                               # not saved yet, which the oracle's buffer never says
            but.append((78, 128, 0, 9))
        left = off(GOLDEN[name], x.shot(), but)
        if left:
            bad[name] = (len(left), left[:6])
    assert not bad


def test_it_opens_for_the_track_that_was_pushed_and_no_leaves(x):
    first = x.picture()
    x.edit()
    assert not x.closed() and x.shot() != first
    leds = x.leds()
    assert leds[0] != leds[1] and leds[1:] == leds[1:2] * 15       # the slice, and those a key would play
    x.press("RIGHT")                                              # its own key: no other page
    assert off(x.picture(), first)
    x.press("NO")
    assert x.closed()
    x.edit(), x.press("NO")
    assert x.closed()


def test_on_a_track_without_chop_it_edits_the_first_that_has_it(x):
    x.edit(4)
    bd = x.shot()
    x.press("NO"), x.edit(0)
    assert x.shot() == bd
    x.rytm([NO_MACHINE] * 8)                                      # BD plays something else now
    x.w.run(400)
    none = x.shot()
    assert none != bd
    x.press("PUSH E", "T1")
    assert x.shot() == none and not x.saved()


def test_a_sample_that_is_not_there(tmp_path):
    x = Editor(tmp_path, row="-")
    x.edit()
    none = x.shot()
    x.press("PUSH E", "T3", "RIGHT", "PUSH G", "PUSH H"), x.turn(B, 5)
    assert x.shot() == none and not x.closed()
    x.select("A001")                                              # chosen while it shows
    x.w.run(1500)
    assert x.shot() != none


def test_its_edits_are_the_maps(x):
    x.edit()
    x.do("turn 4 -8"), x.do("press PUSHE")                        # GRID 12
    x.w.run(300)
    assert len(x.spans()) == 12 and not x.saved()
    x.w.run(1500)
    assert len(x.saved()) == 1
    n = x.spans()
    x.do("turn 0 8"), x.do("press PUSHB")                         # DEL
    x.w.run(400)
    assert len(x.spans()) == 11
    x.do("press PUSHD"), x.w.run(200)
    assert x.spans() == n                                         # UNDO
    x.run("press PAGE", "turn 0 5", "press UP", "turn 0 2")       # one slice's pitch, then all slices'
    x.w.run(1700)
    text = next(iter(x.saved().values()))
    assert text.count("transpose=7") == 12, text


def test_a_key_plays_its_slice_and_the_playhead_runs(x):
    x.edit()
    assert x.loud(200) == 0
    still = x.shot()
    x.key("T3", 1)
    assert x.loud(60) > 0.05
    seen = {x.shot() for _ in range(4) if x.w.run(20) is None}
    assert len(seen) > 1                                          # it moves
    x.w.run(1000)
    rest = x.shot()
    x.w.run(500)
    assert x.shot() == rest != still and x.loud(100) == 0         # slice 3, and no playhead


def test_lazy_drops_markers_where_it_was_tapped(x):
    x.pool("chop=lat:0")
    x.edit()
    x.do("press PUSHG")
    armed = x.shot()
    for k in range(3):
        x.w.run(200)
        x.do("press T5")
    assert x.shot() != armed
    x.do("press PUSHD")                                           # the third one back
    x.do("press YES")
    x.w.run(1700)
    got = [a for a, _ in x.spans()]
    assert len(got) == 2 and all(abs(a - 400 * 48 * (k + 1)) < 20 * 48 for k, a in enumerate(got)), got   # 400 ms apart
    x.do("press PUSHG"), x.do("press T5"), x.do("press NO")       # dropped
    x.w.run(1700)
    assert [a for a, _ in x.spans()] == got and not x.closed()


def test_a_tap_after_the_samples_end_is_refused(x):
    x.edit()
    x.do("press PUSHG")
    x.w.run(2500)
    x.do("press T5")
    x.w.run(200)
    before = x.shot()
    x.do("press YES")
    x.w.run(3000)
    assert before != x.shot() and len(x.spans()) == 16            # no markers: the slices stay


def test_resample_is_offered_and_answered_on_the_page(tmp_path):
    x = Editor(tmp_path, recorder=True)
    x.edit()
    idle = x.shot()

    def offered():
        x.do("press PUSHH")
        assert x.rows(56, 64) != idle[16 * 56:]                   # RESAMPLING S1
        working = x.rows(56, 64)
        for _ in range(100):
            x.w.run(100)
            if x.rows(56, 64) != working:
                break
            assert x.rows(0, 22) == idle[:16 * 22]                # the take's new row leaves the page as it is
        assert x.rows(56, 64) not in (working, idle[16 * 56:])    # S1 -> A002: YES REPLACE
    offered()
    x.do("press NO")                                              # kept; the page stays
    assert not x.closed()
    x.w.run(1700)
    assert not x.saved()
    x.w.run(1000)
    assert x.rows(56, 64) == idle[16 * 56:]
    offered()
    x.do("press YES")
    x.w.run(1700)
    assert next(iter(x.saved().values())).count("hits-S1.wav") == 1


def test_rset_turns_the_rytms_seed_back(x):
    x.edit()
    x.run("press PAGE", "press PAGE")
    before = len(x.told(b"PW"))
    x.do("press PUSHH")
    assert x.told(b"PW")[before:] == [bytes([*b"PW", 0, 4, 0, 0])]


def test_up_and_a_pages_key_is_no_tap(x):
    x.edit()
    one = x.shot()
    x.do("press UP")
    every = x.shot()
    assert every != one
    x.do("press UP")
    x.w.run(3000)
    assert x.shot() == one
    x.w.box.send("PAGE_INPUT", kind=1, code=_UP, value=0)
    x.open(SIDECAR_CODE)
    x.w.box.send("PAGE_INPUT", kind=0, code=_UP, value=0)
    x.edit()
    x.w.run(100)
    assert x.shot() == one
