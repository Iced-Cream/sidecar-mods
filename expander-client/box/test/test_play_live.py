# SPDX-License-Identifier: GPL-3.0-or-later
"""The client mod with the real Play service on expander-runtime's C runtime, behind the loop a Pi kernel runs: the
services' host builds shipped, loaded and granted, and what a player does from keys to notes. The Rytm is still
expander-core's stand-in, so its screen, its dumps and its sound are not in it. Skipped without a built runtime or the
services' host builds (test/Makefile, `live`)."""
import ctypes
import hashlib
import json
import os
import sys

import pytest

import test_client as tc
from test_client import CORE, HERE, KEYS, NONE14, RUNTIME, SLOTS, blk
from test_midi import OFF, block

LIVE = os.environ.get("EXPANDER_LIVE")
SERVICES = HERE.parents[1] / "services" / "build" / "host"
FILES = ["plaits", "juno", "daisy", "fm", "md", "wavetable", "sendfx", "trackout", "play", "library", "recorder"]
RET = CORE / "services" / "build" / "host" / "boxreturn.exb"
if not LIVE or not RET.exists() or not all((SERVICES / f"{f}.exb").exists() for f in FILES) \
        or not (RUNTIME / "build" / "host" / "librt.so").exists():
    pytest.skip("`make live` runs these", allow_module_level=True)
os.environ["EXPANDER_RUNTIME"] = "c"
os.environ.setdefault("PLAT_HOST_MEMORY", "256")
sys.path.insert(0, str(RUNTIME / "tests"))
sys.path.insert(0, str(CORE / "box" / "tools"))

import profile as profile_tool  # noqa: E402
import test_loop as rtloop  # noqa: E402
from sim.link import Link, Sim  # noqa: E402

DESC, PROFILE, _ = profile_tool.build(CORE / "box" / "ar2")
GRID, MIDI, PLAITS = 1, 50, 0
SD, SD_VOICE = 1, 1
STEP = 125                                                        # ms, a sixteenth at 120 BPM


class W:
    def key(self, name, down):
        return self.lib.sc_key(KEYS[name], down)

    def tap(self, *names):
        took = [self.key(n, 1) for n in names]
        self.sim.run(60)
        for n in reversed(names):
            self.key(n, 0)
        self.sim.run(60)
        return took

    def pic(self):
        buf = (ctypes.c_uint8 * 1024)()
        self.lib.fc_draw(buf, 0)
        px = [[buf[7 - (y >> 3) + 8 * x] >> (y & 7) & 1 for x in range(128)] for y in range(64)]
        return "\n".join("".join(" ▀▄█"[px[y][x] | px[y + 1][x] << 1] for x in range(128)) for y in range(0, 64, 2))

    def din(self):
        out = []
        while self.lib.sc_din(len(out)) >= 0:
            out.append(self.lib.sc_din(len(out)))
        return out

    def play(self, steps, each=None):
        """the box's sequencer from its first step; each(step) after a step has started"""
        self.lib.fc_play(1)
        for n in range(steps):
            for tick in range(24):
                self.lib.fc_seq_ticks(1)
                self.lib.sc_clock(0x1FFF if tick == 0 else 0, n % 16)
                if tick == 0 and each:
                    each(n)
                self.sim.run(STEP * (tick + 1) // 24 - STEP * tick // 24)

    def told(self, op, since=0):
        return [list(m.data[2:]) for m in self.box.sent[since:]
                if m.name == "MSG" and m.inst == self.lib.sc_play(1) and m.data[0] == op]

    def said(self, op=None):
        got = [bytes(m[2].data) for m in self.link.log if m[1] == "pi" and getattr(m[2], "name", "") == "MSG"]
        return [list(b) for b in got if op is None or b[0] == op]


def why(w):
    """the last of both sides, the beats left out"""
    return [(round(t), side, str(m)[:200]) for t, side, m, _ in w.link.log if getattr(m, "name", "") not in ("BEAT", "CHUNK", "BEAT_ACK")][-60:]


@pytest.fixture
def installed():
    """blobs in the card's library before the runtime reads it"""
    return []


@pytest.fixture(params=[False, True], ids=["flashed", "drive"])
def w(request, tmp_path, monkeypatch, installed):
    monkeypatch.setattr(tc, "BLOBS", [(SERVICES / f"{f}.exb").read_bytes() for f in FILES])
    monkeypatch.setattr(tc, "BOX_RETURN", RET.read_bytes())
    monkeypatch.setattr(tc, "PROFILE", PROFILE)
    w = W()
    w.sim = Sim()
    card = tmp_path / "card"
    (card / "Expander" / "library").mkdir(parents=True)
    for b in installed:
        (card / "Expander" / "library" / f"{hashlib.sha256(b).hexdigest()}.exb").write_bytes(b)
    w.card = card
    rtloop.lib().rt_test_loop_full(32 << 20)                      # a kernel's services and its room for blobs
    w.pi = rtloop.LoopPi(w.sim, 1, ins=len(DESC["in"]), outs=len(DESC["out"]), card=card)
    w.link = Link(w.sim, tc.CODEC)
    w.pi.attach(w.link)
    w.box = tc.Box(w.sim, w.link, tmp_path, request.param)
    w.lib = w.box.lib
    for i, b in enumerate(tc.BLOBS):
        w.lib.sc_item_version(i, int.from_bytes(b[10:12], "little"))
    w.lib.sc_patterns(0, 0, 0)
    w.lib.fc_tempo(120 * 120)
    for n in range(4):
        w.lib.fc_set_handle(200 + n, 1 + n)                       # a pattern's handle is 1 to 255
    w.lib.fc_port(1)
    assert w.sim.until(lambda: w.lib.sc_play(0) == 1, 60_000), chr(10).join(map(str, why(w)))
    w.sim.run(4500)                                               # the core's splash
    yield w
    w.pi.close()


def scale(w, length=16, speed=2):
    """the playing pattern: one scale for all tracks"""
    d = (ctypes.c_uint8 * 86016).from_address(ctypes.cast(w.lib.sc_pattern_bytes, ctypes.CFUNCTYPE(ctypes.c_void_p))())
    d[85683], d[85684], d[85686], d[85689], d[85690] = length >> 8, length & 255, length, 0, speed
    for t in range(12):
        d[917 * t + 0x2C5], d[917 * t + 0x2C7] = length, speed
    w.sim.run(3000)


@pytest.fixture
def m(w):
    """SD on the MIDI machine, to DIN on channel 1, and its words told once"""
    scale(w)
    w.lib.fc_select(SD)
    w.lib.sc_set_machine(SD, MIDI)
    w.sim.run(1500)
    block(w)
    w.sim.run(100)
    assert not w.din()
    return w


@pytest.fixture
def s(m):
    """... and Play sequences it, from the page, with a note on steps 1 and 5; the page is open"""
    assert m.tap("UP", "TRIG") == [0, 2]
    m.sim.run(300)
    assert m.lib.sc_page_in() == 2
    m.tap("YES")
    m.sim.run(300)
    assert m.said(0x2E)[-1][2:4] == [1 << SD, 0]
    m.tap("T1"), m.tap("T5")
    m.sim.run(300)
    return m


def steps(w, n):
    """the sixteenths a note went out of the Rytm in"""
    got, at = [], [len(w.din())]

    def each(k):
        d = w.din()[at[0]:]
        got.extend([k - 1] * sum(1 for b in d if b == 0x90))
        at[0] += len(d)
    w.play(n, each)
    return got


def test_play_answers_and_gets_the_font(w):
    assert w.lib.sc_play(1) != NONE14
    assert sorted({m[0] for m in w.told(0x63)}) == list(range(0x20, 0x60, 4))   # (Play may ask for all of it again)


def test_a_trig_and_its_release_leave_by_midi_out(m):
    block(m, OFF, 50, 99)
    m.sim.run(100)
    block(m, OFF, rel=1)
    m.sim.run(100)
    assert m.din() == [0x90, 50, 99, 0x80, 50, 0]
    block(m, [32, 0, 0, 0, 10, 0, 0, 0] + [0] * 8, 60, 80)                # PROG, ahead of its note
    m.sim.run(100)
    assert m.din()[6:] == [0xC0, 9, 0x90, 60, 80]


def test_a_sequenced_track_plays_from_the_first_step(s):
    assert steps(s, 34) == [0, 4, 16, 20, 32]


def test_a_pattern_plays_until_the_next_one_sounds(s):
    """A02 has no steps: queued in the first bar it is there from the second, and A01 comes back in the third"""
    got, n = [], [0]

    def each(k):
        d = s.din()[n[0]:]
        n[0] += len(d)
        got.extend([k - 1] * d.count(0x90))
        if k in (6, 22):
            s.lib.sc_patterns(k == 22, k == 6, k == 22)
        if k in (15, 31):                                         # stock's own goes with the last step
            s.lib.sc_patterns(k == 15, k == 15, k == 31)
    s.play(38, each)
    assert got == [0, 4, 32, 36]


def test_seq_mode_lights_the_steps(s):
    s.tap("UP", "TRIG")                                           # the page closes
    s.sim.run(200)
    assert s.lib.sc_page_in() == 0
    s.lib.sc_mode(GRID, 1)
    s.sim.run(500)
    lit = [s.lib.sc_led(k) for k in range(16)]
    assert lit[0] == lit[4] != lit[1] and len(set(lit[1:4] + lit[5:])) == 1
    s.lib.sc_mode(GRID, 0)
    s.sim.run(300)
    assert [s.lib.sc_led(k) for k in range(16)] == [-1] * 16


def test_a_sequenced_voice_track_is_heard(w):
    scale(w)
    w.lib.fc_select(SD)
    w.lib.fc_machine(SD, SLOTS[PLAITS])
    w.sim.run(2500)
    w.tap("UP", "TRIG")
    w.sim.run(300)
    w.tap("YES")
    w.sim.run(1000)
    assert w.said(0x2E)[-1][2:4] == [1 << SD, 0]
    w.tap("T1")
    knobs = blk(60 << 8, 64 << 8, 64 << 8, 64 << 8, 60 << 8, 100 << 8, 64 << 8, 64 << 8)
    w.lib.fc_voice(1, SD, 0, 0, 0, knobs, 60)
    w.sim.run(500)
    at = len(w.pi.heard(0)[0])
    w.play(8)
    out = w.pi.heard(0, at)
    assert max(map(abs, out[5])) > 1 << 24                        # SD's way into the Rytm
    assert not any(max(map(abs, c)) for n, c in enumerate(out) if n != 5)


def test_a_song_take_is_a_file(s):
    s.tap("UP", "T6")
    s.sim.run(500)
    s.tap("T1")                                                   # ARM: the Rytm's dumps never come here
    s.sim.run(8000)
    s.play(20)
    s.lib.fc_play(0)
    s.sim.run(4000)
    take, = s.card.rglob("take-*.json")
    events = json.loads(take.read_text())["events"]
    assert [e[1] for e in events] == ["play", "stop"]


def test_fill_opens_over_seq_and_goes(s):
    seq = s.pic()
    s.tap("UP", "RIGHT")
    s.sim.run(500)
    fill = s.pic()
    assert s.lib.sc_page_in() == 2 and fill != seq
    s.tap("UP", "RIGHT")
    s.sim.run(500)
    assert s.lib.sc_page_in() == 0                                # again: FILL closes


def test_a_pattern_is_there_again_after_the_link(s):
    s.sim.run(1000)
    s.lib.fc_port(0)
    s.sim.run(6000)
    assert (s.lib.sc_play(0), s.lib.sc_page_in()) == (0, 0)
    before = len(s.box.sent)
    s.lib.fc_port(1)                                              # Play may speak before the box has everything again
    assert s.sim.until(lambda: s.lib.sc_play(0) == 1 and s.told(0x35, before), 60_000)
    s.sim.run(3000)
    assert s.said(0x2E)[-1][2:4] == [1 << SD, 0]
    for _ in range(20):                                           # the voice's blocks: the words go again
        block(s)
    s.sim.run(300)
    assert steps(s, 9) == [0, 4]

