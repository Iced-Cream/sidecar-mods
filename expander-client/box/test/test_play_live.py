# SPDX-License-Identifier: GPL-3.0-or-later
"""The client mod with the real Play service on expander-runtime's C runtime, behind the loop a Pi kernel runs: the
services' host builds shipped, loaded and granted, and what a player does from keys to notes. The Rytm is still
expander-core's stand-in, so its screen, its dumps and its sound are not in it. Skipped without a built runtime or the
services' host builds (test/Makefile, `live`)."""
import ctypes
import hashlib
import json
import math
import os
import sys

import pytest

import test_client as tc
from test_client import CORE, HERE, KEYS, NONE14, RUNTIME, SLOTS, blk
from test_midi import OFF, block, set_all
from test_trackout import OUT, POST, block as audio_block, put

LIVE = os.environ.get("EXPANDER_LIVE")
SERVICES = HERE.parents[1] / "services" / "build" / "host"
FILES = ["plaits", "juno", "daisy", "fm", "md", "wavetable", "dsps", "sampler", "granular", "livein", "chop", "msamp",
         "sendfx", "trackout", "play", "library", "recorder", "modulation", "display", "insert", "sendfxins", "master", "masterfx",
         "insertamp", "masteramp", "insertbus"]
RET = CORE / "services" / "build" / "host" / "boxreturn.exb"
if not LIVE or not RET.exists() or not all((SERVICES / f"{f}.exb").exists() for f in FILES) \
        or not (RUNTIME / "build" / "host" / "librt.so").exists():
    pytest.skip("`make live` runs these", allow_module_level=True)
os.environ["EXPANDER_RUNTIME"] = "c"
os.environ.setdefault("PLAT_HOST_MEMORY", "256")
sys.path.insert(0, str(RUNTIME / "tests"))
sys.path.insert(0, str(CORE / "box" / "tools"))
sys.path.append(str(HERE.parents[1] / "tests" / "modulation"))

import nam_files  # noqa: E402
import profile as profile_tool  # noqa: E402
import test_loop as rtloop  # noqa: E402
from sim.link import Link, Sim  # noqa: E402

DESC, PROFILE, _ = profile_tool.build(CORE / "box" / "ar2")
GRID, MIDI, PLAITS = 1, 50, 0
PAGE2 = [v << 8 for v in (64, 64, 0, 0, 0, 120, 0, 100)]          # PLAITS' P9..P16 as the machine list sets them: VOL 0 is silent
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

    def play(self, steps, each=None, half=None):
        """the box's sequencer from its first step; each(step) after a step has started, half(step) in its middle"""
        self.lib.fc_play(1)
        for n in range(steps):
            for tick in range(24):
                self.lib.fc_seq_ticks(1)
                self.lib.sc_clock(0x1FFF if tick == 0 else 0, n % 16)
                if tick == 0 and each:
                    each(n)
                if tick == 12 and half:
                    half(n)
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
    w.lib.sc_item_version(999, int.from_bytes(tc.BOX_RETURN[10:12], "little"))   # the core's own
    w.lib.sc_patterns(0, 0, 0)
    w.lib.fc_tempo(120 * 120)
    for n in range(4):
        w.lib.fc_set_handle(200 + n, 1 + n)                       # a pattern's handle is 1 to 255
    w.lib.fc_port(1)
    assert w.sim.until(lambda: w.lib.sc_play(0) == 1, 90_000), chr(10).join(map(str, why(w)))
    assert w.sim.until(lambda: w.lib.sc_session_state() & 2, 30_000)   # XL_S_READY: the first time every file goes to the Pi before the rest
    w.sim.run(4500)                                               # the core's splash
    yield w
    w.pi.close()


def sounds(w, words):
    """the track's sound has the values its voice is given (P8, P1..P7, then the sample words)"""
    for k, v in enumerate(words):
        w.lib.fc_word(SD, 9 + k, v << 8)


def scale(w, length=16, speed=2):
    """the playing pattern: one scale for all tracks"""
    d = (ctypes.c_uint8 * 86016).from_address(ctypes.cast(w.lib.sc_pattern_bytes, ctypes.CFUNCTYPE(ctypes.c_void_p))())
    d[85683], d[85684], d[85686], d[85689], d[85690] = length >> 8, length & 255, length, 0, speed
    for t in range(12):
        d[917 * t + 0x2C5], d[917 * t + 0x2C7] = length, speed
    w.sim.run(3000)


@pytest.fixture
def m(w):
    """SD on the MIDI machine, to DIN on channel 1. Its voice's code has never run: no trig since power-on"""
    scale(w)
    w.lib.fc_select(SD)
    w.lib.sc_set_machine(SD, MIDI)
    set_all(w, OFF)
    w.sim.run(1500)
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


def test_the_rytms_clock_goes_on_to_usb_a_while_the_machine_sends_there(m):
    pi, u32 = rtloop.lib(), ctypes.c_uint32
    pi.plat_host_midi_plug.argtypes, pi.plat_host_midi_plug.restype = [u32, u32, ctypes.c_char_p], None
    pi.plat_host_midi_take.argtypes, pi.plat_host_midi_take.restype = [ctypes.POINTER(u32), ctypes.c_char_p], ctypes.c_int
    pi.plat_host_midi_plug(1, 0xFF, b"Synth")

    def clock():
        """what a USB-A device gets of a START and two clocks of the Rytm's"""
        sent = bytes([0xFA, 0xF8, 0xF8])
        pi.plat_host_link_put(0, sent, len(sent))
        m.sim.run(100)
        got, dev, ev = [], u32(), ctypes.create_string_buffer(4)
        while pi.plat_host_midi_take(ctypes.byref(dev), ev) == 1:
            got.append(ev.raw[1])
        return [b for b in got if b >= 0xF8]
    try:
        set_all(m, [96] + [0] * 15)                                   # DST USB-A
        block(m, [96] + [0] * 15, 60, 80)
        m.sim.run(300)
        assert clock() == [0xFA, 0xF8, 0xF8]
        set_all(m, [32] + [0] * 15)                                   # the Rytm's own MIDI OUT
        block(m, [32] + [0] * 15, 60, 80)
        m.sim.run(300)
        assert clock() == []
    finally:
        pi.plat_host_midi_plug(1, 0xFF, None)


def test_a_sequenced_track_plays_from_the_first_step(s):
    assert steps(s, 34) == [0, 4, 16, 20, 32]


@pytest.mark.parametrize("into", range(5))
@pytest.mark.parametrize("w", [False], indirect=True)
def test_notes_keep_to_the_box_s_steps_wherever_its_pass_falls(s, into):
    """PLAY 0 to 40 ms into the mod's 50 ms pass, and in the second bar the pass moves against the bar, as edits on the Rytm
    make it: a note leaves with its step (T802: the whole grid was as late as the bar's mark had waited for the pass)"""
    while s.box.n % 5 != into:
        s.sim.run(10)
    t0, at = s.sim.now, []

    def each(k):
        at.append(s.sim.now)
        if k == 20:
            s.box.n += 3
    s.play(50, each)
    on = [t for t, side, m, _ in s.link.log if t > t0 and side == "pi" and getattr(m, "name", "") == "MSG"
          and m.data[0] == 0x4F and m.data[2] >> 2 & 3 == 0 and m.data[2] & 0x10 and m.data[4]]
    late = [round(t - at[k]) for t, k in zip(on, (0, 4, 16, 20, 32, 36, 48))]
    assert len(on) == 7 and late[0] <= 20 and all(abs(x) <= 10 for x in late[1:]), late   # (nothing says when PLAY comes)


def uneven(s, change, others):
    """the box's word that a pattern sounds takes `change` ms, everything else it says `others`"""
    send = s.link.send

    def on(side, data):
        s.link.latency = 2 if side == "pi" else change if b"\x2d\x01\x03\x01" in bytes(data) else others
        send(side, data)
    s.link.send = on


@pytest.mark.parametrize("trig", [False, True], ids=["no trig", "a stock trig first"])
@pytest.mark.parametrize("queued, late", [(1, 2), (0, 2), (0, 40), (1, 0)], ids=["queued", "not known before", "known late", "clock late"])
def test_a_new_patterns_kit_has_its_channel_from_its_first_note(s, trig, queued, late):
    """A01's kit is on channel 1, A02's on 9, with a note on every step of both. Stock has A02's kit from A01's last step on"""
    one, two = OFF[:1] + [1] + OFF[2:], OFF[:1] + [64] + OFF[2:]
    for n in range(2):
        s.lib.sc_patterns(n, n, n)
        s.sim.run(600)
        if n:
            for keys in (("UP", "TRIG"), ("UP", "TRIG"), ("YES",)):    # closed, open on A02, the track is Play's there too
                s.tap(*keys)
                s.sim.run(300)
        for k in range(1, 17):
            if n or k not in (1, 5):
                s.tap(f"T{k}")
    s.lib.sc_patterns(0, 0, 0)
    set_all(s, one)
    s.sim.run(600)
    if trig:                                                        # the voice's code goes on with the words it has: A01's
        block(s, one, 60, 100)
        s.box.voice = lambda: block(s, one)
        s.sim.run(100)
        block(s, one, rel=1)
        s.sim.run(100)
    got, n0 = [], [len(s.din())]
    if not late:
        uneven(s, 2, 40)

    def heard(k):                                                   # (a note leaves up to CLOCK's lead ahead of its step)
        d = s.din()[n0[0]:]
        n0[0] += len(d)
        got.extend([k, (b & 15) + 1] for b in d if b & 0xF0 == 0x90)

    def each(k):
        if k == 6 and queued:
            s.lib.sc_patterns(0, 1, 0)
        if k == 12 and late:
            s.link.latency = late
        if k == 15:
            s.lib.sc_patterns(1, 1, 0)
            set_all(s, two)
        if k == 16:
            s.lib.fc_play_kit(1)                                    # no trig brings the track its words
        if k == 17 and trig:
            s.lib.fc_copy_kit(SD, 1)                                # noted as brought, with the old words still there
    s.play(33, each, heard)
    assert got == [[k, 1 if k < 16 else 9] for k in range(33)]


def test_a_pattern_plays_until_the_next_one_sounds(s):
    """A02 has no steps: queued in the first bar it is there from the second, and A01 comes back in the third"""
    got, n = [], [0]

    def each(k):
        d = s.din()[n[0]:]
        n[0] += len(d)
        got.extend([k - 1] * d.count(0x90))
        if k in (6, 22):
            s.lib.sc_patterns(k == 22, k == 6, 0)
        if k in (15, 31):                                         # stock's own goes with the last step
            s.lib.sc_patterns(k == 15, k == 15, 0)
        if k == 17:                                               # LIVE for the new kit, the old pattern still on the screen
            s.lib.fc_live(1, 0, 1)
        if k == 24:
            s.lib.sc_patterns(1, 0, 1)
    s.play(38, each)
    assert got == [0, 4, 32, 36]


@pytest.mark.parametrize("late, clock, queued", [(2, 2, 1), (100, 2, 1), (2, 40, 1), (2, 2, 0), (2, 2, 2)],
                         ids=["both quick", "the change late", "the clock late", "a chain", "a chain, shown at once"])
def test_a_change_keeps_the_beat_whatever_the_link_does(s, late, clock, queued):
    """a note on every step of both patterns: Play sends them a step apart over the change, wherever the word of it falls
    between the clock's steps as Play has them. A chain's next is never in stock's queue: the old pattern's first step does
    not sound over it"""
    for n in range(2):
        s.lib.sc_patterns(n, n, n)
        s.sim.run(600)
        if n:
            for keys in (("UP", "TRIG"), ("UP", "TRIG"), ("YES",)):
                s.tap(*keys)
                s.sim.run(300)
        for k in range(1, 17):
            if n or k not in (1, 5):
                s.tap(f"T{k}")
    s.lib.sc_patterns(0, 0, 0)
    s.sim.run(600)
    t0 = s.sim.now

    def each(k):
        if k == 6 and queued == 1:
            s.lib.sc_patterns(0, 1, 0)
        if k == 14:                                               # stock's queue is empty a while before the change
            s.lib.sc_patterns(0, 0, 0)
        if k == 15:                                               # on the screen its LIVE and the kit go before the 2D 02
            if queued == 2:
                s.lib.fc_play_kit(1), s.lib.fc_live(1, 1, 1)
            s.lib.sc_patterns(1, 1, queued == 2)
    uneven(s, late, clock)
    s.play(30, each)
    assert any(getattr(m, "name", "") == "MSG" and list(m.data[:3]) == [0x2D, 1, 3] for _, _, m, _ in s.link.log)
    on = [t for t, side, m, _ in s.link.log if t > t0 and side == "pi" and getattr(m, "name", "") == "MSG"
          and m.data[0] == 0x4F and m.data[2] >> 2 & 3 == 0 and m.data[2] & 0x10 and m.data[4]]
    gaps = [round(b - a) for a, b in zip(on, on[1:])]
    assert len(on) >= 28 and abs(gaps[0] - STEP) <= 20, gaps      # the first at once after PLAY: a little late
    assert all(abs(g - STEP) <= 10 for g in gaps[1:]), " ".join(map(str, gaps))


@pytest.mark.parametrize("at, first, length", [(6, 0, 16), (6, 7, 16), (11, 12, 16), (15, 0, 16), (14, 0, 16), (10, 11, 12), (10, 0, 12)],
                         ids=["DIRECT START", "DIRECT JUMP", "DIRECT JUMP late", "DIRECT START in the last step",
                              "DIRECT START in the last but one", "DIRECT JUMP in the last but one of 12", "DIRECT START there"])
def test_a_jump_keeps_the_beat(s, at, first, length):
    """a note on every step of A02, none on A01's 1 and 5. Stock makes A02 the playing one 4 ticks before the step after
    `at`, with its step `first` called at once and again as it sounds. In the old pattern's last step but one its wrap is set already:
    step 1 comes after `first`, whatever the length"""
    first_pattern = ctypes.cast(s.lib.sc_pattern_bytes, ctypes.CFUNCTYPE(ctypes.c_void_p))()
    second = ctypes.cast(s.lib.sc_second_pattern, ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_int))(1)
    ctypes.memmove(second, first_pattern, 86016)
    (ctypes.c_uint8 * 86016).from_address(first_pattern)[85684] = length
    for n in range(2):
        s.lib.sc_patterns(n, n, n)
        s.sim.run(600)
        if n:
            for keys in (("UP", "TRIG"), ("UP", "TRIG"), ("YES",)):
                s.tap(*keys)
                s.sim.run(300)
        for k in range(1, 17):
            if (n and k != 3) or (not n and k not in (1, 5)):      # A02 is silent on step 3, which tells where it is
                s.tap(f"T{k}")
    s.lib.sc_patterns(0, 0, 0)
    s.sim.run(600)
    t0, step, wrap = s.sim.now, 0, at == length - 2
    s.lib.sc_length(length)
    s.lib.fc_play(1)
    for n in range(at + 24):
        for tick in range(24):
            s.lib.fc_seq_ticks(1)
            if n == at and tick == 20:
                s.lib.sc_patterns(1, 1, 0), s.lib.sc_length(16)
                s.lib.sc_clock(0x1FFF, first)
            else:
                if n == at + 1 and not tick:
                    step = first
                s.lib.sc_clock(0 if tick else 0x1FFF, step)
            if n == at + 2 and not tick:
                s.lib.sc_patterns(1, 1, 1)
            s.sim.run(STEP * (tick + 1) // 24 - STEP * tick // 24)
        step = 0 if wrap and n == at + 1 else (step + 1) % 16
    on = [t for t, side, m, _ in s.link.log if t > t0 and side == "pi" and getattr(m, "name", "") == "MSG"
          and m.data[0] == 0x4F and m.data[2] >> 2 & 3 == 0 and m.data[2] & 0x10 and m.data[4]]
    at_step = [round((t - on[1]) / STEP * 10) / 10 + 1 for t in on[1:]]
    heard = {round(x) for x in at_step}
    start, lands = (at + 2, 0) if wrap else (at + 1, first)
    silent = [n for n in range(1, at + 23) if n not in heard]
    assert max(abs(x - round(x)) for x in at_step) <= 0.1, at_step
    assert silent == [n for n in range(start, at + 23) if (n - start + lands) % 16 == 2], at_step
    assert len(heard) == len(at_step), at_step                      # none twice


@pytest.mark.parametrize("w", [False], indirect=True)
@pytest.mark.parametrize("to", [1, 2], ids=["the pattern that comes anyway", "another"])
def test_a_jump_while_a_change_is_under_way_keeps_the_beat(s, to):
    """A02 is to follow A01 and is under way when DIRECT START takes A02 or A03, in A01's last step"""
    for n in range(3):
        s.lib.sc_patterns(n, n, n)
        s.sim.run(600)
        if n:
            for keys in (("UP", "TRIG"), ("UP", "TRIG"), ("YES",)):
                s.tap(*keys)
                s.sim.run(300)
        for k in range(1, 17):
            if (n and k != 1 + 2 * n) or (not n and k not in (1, 5)):   # A02 is silent on step 3, A03 on step 5
                s.tap(f"T{k}")
    s.lib.sc_patterns(0, 0, 0)
    s.sim.run(600)
    t0 = s.sim.now
    s.lib.fc_play(1)
    for k in range(38 * 24):
        s.lib.fc_seq_ticks(1)
        jump = k == 15 * 24 + 20
        if k == 14 * 24 + 20:
            s.lib.sc_patterns(1, 1, 0)
        if jump:
            s.lib.sc_patterns(to, to, 0)
        if k == 17 * 24:
            s.lib.sc_patterns(to, to, to)
        s.lib.sc_clock(0x1FFF if jump or not k % 24 else 0, 0 if jump else k // 24 % 16)
        s.sim.run(STEP * (k % 24 + 1) // 24 - STEP * (k % 24) // 24)
    on = [t for t, side, m, _ in s.link.log if t > t0 and side == "pi" and getattr(m, "name", "") == "MSG"
          and m.data[0] == 0x4F and m.data[2] >> 2 & 3 == 0 and m.data[2] & 0x10 and m.data[4]]
    at = [(t - on[1]) / STEP + 1 for t in on[1:]]
    assert max(abs(x - round(x)) for x in at) <= 0.1, at
    assert [round(x) for x in at if x < 37.5] == [n for n in range(1, 38) if n < 16 or n % 16 != 2 * to], at


TICKS = [12, 16, 24, 32, 48, 96, 192]                             # a step at each speed


@pytest.mark.parametrize("w", [False], indirect=True)
@pytest.mark.parametrize("first, then, at", [(0, 2, 16), (2, 0, 16), (3, 2, 16), (2, 3, 16), (4, 1, 16), (0, 2, 5), (0, 0, 7), (1, 2, 7), (3, 4, 5), (1, 1, 7), (3, 3, 5),
                                             (4, 4, 5)],
                         ids=lambda v: str(v))
def test_patterns_of_different_speeds_keep_their_steps(s, first, then, at):
    """A01 at speed `first`, A02 at `then`, in the NORMAL scale mode: at A01's end (at 16) or by a DIRECT JUMP to step `at`,
    which may fall between two sixteenths"""
    a, b = TICKS[first], TICKS[then]
    second = ctypes.cast(s.lib.sc_second_pattern, ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_int))(1)
    for d, speed in ((ctypes.cast(s.lib.sc_pattern_bytes, ctypes.CFUNCTYPE(ctypes.c_void_p))(), first), (second, then)):
        d = (ctypes.c_uint8 * 86016).from_address(d)
        d[85684], d[85686], d[85690] = 16, 16, speed
        for t in range(12):
            d[917 * t + 0x2C5], d[917 * t + 0x2C7] = 16, 2         # what NORMAL does not play
    for n in range(2):
        s.lib.sc_patterns(n, n, n)
        s.sim.run(600)
        if n:
            for keys in (("UP", "TRIG"), ("UP", "TRIG"), ("YES",)):
                s.tap(*keys)
                s.sim.run(300)
        for k in range(1, 17):
            if (n and k != 3) or (not n and k not in (1, 5)):
                s.tap(f"T{k}")
    s.lib.sc_patterns(0, 0, 0)
    s.sim.run(1500)
    for t in range(13):
        s.lib.sc_speed(t, first)
    t0, turn, now, end = s.sim.now, at * a, 0, at * a + 20 * b
    s.lib.fc_play(1)
    for k in range(end + 24):
        s.lib.fc_seq_ticks(1)
        jump = at < 16 and k == turn - 4
        if jump or (at == 16 and k == turn - a - 4):
            s.lib.sc_patterns(1, 1, 0)
        if k == turn + 12:                                        # the screen follows
            s.lib.sc_patterns(1, 1, 1)
        if k == turn:
            for t in range(13):
                s.lib.sc_speed(t, then)
        if jump:
            s.lib.sc_clock(0x1FFF, at)
        elif k < turn:
            s.lib.sc_clock(0 if k % a else 0x1FFF, k // a)
        else:
            s.lib.sc_clock(0 if (k - turn) % b else 0x1FFF, ((k - turn) // b + at) % 16)
        s.sim.run(STEP * (k + 1) // 24 - STEP * k // 24)
    on = [t for t, side, m, _ in s.link.log if t > t0 and side == "pi" and getattr(m, "name", "") == "MSG"
          and m.data[0] == 0x4F and m.data[2] >> 2 & 3 == 0 and m.data[2] & 0x10 and m.data[4]]
    want = [n * a for n in range(1, at)] + [turn + n * b for n in range(20) if (n + at) % 16 != 2]
    got = [(t - on[1]) * 24 / STEP + a for t in on[1:]]
    got = [x for x in got if x < end - 4]
    assert len(got) == len(want) and all(abs(x - y) <= 2.5 for x, y in zip(got, want)), (want, [round(x, 1) for x in got])


def advanced(d, length, speed, change, *tracks):
    """a pattern's SCALE in the ADVANCED mode; tracks: (length, speed) for SD and for the others"""
    d = (ctypes.c_uint8 * 86016).from_address(d)
    d[85683], d[85684], d[85685], d[85686], d[85689], d[85690] = 0, length, 0, change, 1, speed
    for t in range(12):
        d[917 * t + 0x2C5], d[917 * t + 0x2C7] = tracks[t != SD]


@pytest.mark.parametrize("w", [False], indirect=True)
@pytest.mark.parametrize("a, b, at, how", [
    ((16, 0, 1, (16, 2), (16, 2)), (16, 2, 1, (16, 2), (16, 2)), 48, "end"),
    ((32, 2, 32, (12, 2), (5, 2)), (16, 2, 1, (16, 2), (16, 2)), 64, "end"),
    ((16, 1, 1, (16, 2), (16, 1)), (16, 3, 1, (16, 2), (16, 1)), 32, "end"),
    ((1, 2, 1, (7, 1), (16, 2)), (16, 2, 1, (16, 2), (16, 2)), 0, "none"),
    ((8, 2, 1, (16, 4), (5, 2)), (16, 2, 1, (16, 2), (16, 2)), 16, "end"),
    ((32, 2, 16, (12, 2), (5, 2)), (16, 0, 1, (12, 2), (5, 0)), 16, "end"),
    ((32, 2, 1, (16, 2), (16, 2)), (32, 2, 1, (12, 2), (5, 0)), 20, "jump"),
    ((32, 0, 1, (16, 2), (16, 0)), (32, 4, 1, (16, 1), (16, 4)), 13, "jump"),
    ((16, 1, 1, (16, 2), (16, 1)), (16, 0, 1, (5, 2), (16, 1)), 23, "jump"),
    ((16, 2, 1, (16, 2), (16, 2)), (24, 0, 1, (12, 2), (5, 1)), 15, "jump"),
    ((16, 2, 1, (16, 2), (16, 2)), (1, 1, 1, (12, 3), (7, 2)), 15, "jump"),
    ((10, 2, 1, (16, 2), (16, 2)), (10, 2, 1, (16, 0), (7, 2)), 9, "jump"),
    ((32, 2, 1, (16, 2), (16, 2)), (10, 2, 1, (16, 2), (7, 2)), 19, "jump"),
    ((16, 2, 1, (16, 2), (16, 2)), (16, 0, 1, (16, 2), (16, 2)), 15, "jump"),
    ((32, 2, 1, (16, 2), (16, 2)), (32, 1, 1, (16, 3), (16, 2)), 31, "jump")])
def test_the_advanced_scale_mode_starts_the_tracks_again(s, a, b, at, how):
    """as measured on the Rytm: at the end of the pattern's length every track starts again, whatever step it is on, and
    after a jump each goes on at the pattern's step, round its own length. A jump onto the old pattern's last step
    starts them again one step later; one onto the new one's only misses that end. The change is `at` steps of A01 after PLAY"""
    second = ctypes.cast(s.lib.sc_second_pattern, ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_int))(1)
    advanced(ctypes.cast(s.lib.sc_pattern_bytes, ctypes.CFUNCTYPE(ctypes.c_void_p))(), *a)
    advanced(second, *b)
    for n in range(2):
        s.lib.sc_patterns(n, n, n)
        s.sim.run(1500)
        if n:
            for keys in (("UP", "TRIG"), ("UP", "TRIG"), ("YES",)):
                s.tap(*keys)
                s.sim.run(300)
        for k in range(1, (b if n else a)[3][0] + 1):
            if k not in ((5,) if n else (1, 3, 5)):               # A01 is silent on step 3, A02 on step 5
                s.tap(f"T{k}")
    s.lib.sc_patterns(0, 0, 0)
    s.sim.run(1500)
    turn = at * TICKS[a[1]] if at else 10 ** 9
    p = at % a[0] if a[0] > 1 else at
    last_step, lands, left = p == a[0] - 1, p % b[0] if b[0] > 1 else p, a[0] if a[0] > 1 else 0
    t0, now, base, start, want, last = s.sim.now, a, 0, 0, [], min(turn + 696, 1500)
    s.lib.fc_play(1)

    def called(p, base, start, k):
        """the tracks with a step on tick k, each at its own"""
        got = 0
        for t in range(12):
            length, speed = p[3 + (t != SD)]
            if (k - base) % TICKS[speed] == 0:
                s.lib.sc_track_at(t, (start % length + (k - base) // TICKS[speed]) % length)
                got |= 1 << t
        return got
    for k in range(last + 24):
        s.lib.fc_seq_ticks(1)
        steps = 0
        if k == turn:
            now, base, start = b, k, lands if how == "jump" else 0
            left = 1 if how == "jump" and last_step else (b[0] - start + (b[0] if start == b[0] - 1 else 0) if b[0] > 1 else 0)
        elif left and k - base == left * TICKS[now[1]]:
            base, start, left = k, 0, now[0] if now[0] > 1 else 0
        steps = called(now, base, start, k)
        length, speed = now[3]
        if (k - base) % TICKS[speed] == 0 and (start % length + (k - base) // TICKS[speed]) % length != (2 if now is a else 4):
            want.append(k)
        if how == "jump" and k == turn - 4:
            s.lib.sc_patterns(1, 1, 0)
            steps = called(b, k, lands, k)
        if how == "end" and k == turn - TICKS[a[1]] - 4:
            s.lib.sc_patterns(1, 1, 0)
        if k == turn + 12:
            s.lib.sc_patterns(1, 1, 1)
        s.lib.sc_clock(steps, -1)
        s.sim.run(STEP * (k + 1) // 24 - STEP * k // 24)
    on = [t for t, side, m, _ in s.link.log if t > t0 and side == "pi" and getattr(m, "name", "") == "MSG"
          and m.data[0] == 0x4F and m.data[2] >> 2 & 3 == 0 and m.data[2] & 0x10 and m.data[4]]
    got = [0] + [(t - on[1]) * 24 / STEP + want[1] for t in on[1:]]   # (the first after PLAY is late)
    got, want = [x for x in got if x < last - 4], [x for x in want if x < last - 4]
    assert len(got) == len(want) and all(abs(x - y) <= 2.5 for x, y in zip(got, want)), (want, [round(x, 1) for x in got])


@pytest.mark.parametrize("w", [False], indirect=True)
def test_a_chain_of_patterns_with_different_tempos_keeps_the_beat(s):
    """120.1 and 120.0 BPM, a change every bar: how long a sixteenth is, measured over the bars, is not the mean of both"""
    for n in range(2):
        s.lib.sc_patterns(n, n, n)
        s.sim.run(600)
        if n:
            for keys in (("UP", "TRIG"), ("UP", "TRIG"), ("YES",)):
                s.tap(*keys)
                s.sim.run(300)
        for k in range(1, 17):
            if n or k not in (1, 5):
                s.tap(f"T{k}")
    s.lib.sc_patterns(0, 0, 0)
    s.lib.fc_tempo(14412)
    s.sim.run(600)
    t0 = s.sim.now

    def each(k):
        if k % 16 == 15:
            to = k // 16 + 1 & 1
            s.lib.fc_play_kit(to), s.lib.fc_live(to, to, 1)
            s.lib.sc_patterns(to, to, to)
        elif k and k % 16 == 0:
            s.lib.fc_tempo(14412 - 12 * (k // 16 & 1))
    s.play(200, each)
    on = [t for t, side, m, _ in s.link.log if t > t0 and side == "pi" and getattr(m, "name", "") == "MSG"
          and m.data[0] == 0x4F and m.data[2] >> 2 & 3 == 0 and m.data[2] & 0x10 and m.data[4]]
    gaps = [round(b - a) for a, b in zip(on, on[1:])]
    assert 199 <= len(on) <= 201 and all(abs(g - STEP) <= 15 for g in gaps), (len(on), " ".join(map(str, gaps)))


@pytest.mark.parametrize("ahead, queue", [(0, "kept"), (1, "kept"), (2, "kept"), (0, "emptied"), (0, "chain"), (0, "copied")])
@pytest.mark.parametrize("w", [False], indirect=True)
def test_a_changed_pattern_keeps_its_name_and_its_voices_while_the_screen_follows(w, ahead, queue):
    """the Rytm shows the new pattern a step or two after it plays, and what tells the Pi of it may wait for messages ahead
    of it: Play is never told another pattern's name for it, or none, which would end the voices of its tracks. Stock
    empties its queue a step or two before the change, and a chain's next may never be in it. And the new pattern may
    have got an item of its own just now, which the Pi has not heard of yet"""
    scale(w)
    for n in range(2):
        w.lib.sc_patterns(n, n, n)
        w.lib.fc_select(SD)
        w.lib.fc_machine(SD, SLOTS[PLAITS])
        w.sim.run(1500)
        for keys in (("UP", "TRIG"), ("YES",), ("T1",), ("T9",), ("UP", "TRIG")):
            w.tap(*keys)
            w.sim.run(400)
    w.lib.fc_select(8)                                            # the pads' track may have several voices for them alone
    w.lib.sc_patterns(0, 0, 0)
    w.sim.run(2500)
    asked = [m.plays for m in w.box.sent if m.name == "REQUEST" and list(m.part) == [3]]
    assert asked[-1] == 4
    names = {0: [0, 1], 1: [0, 2]}                                # the items: core's handles, in the order they were made
    mark, t0 = len(w.box.sent), w.sim.now
    copies, tick = [], w.box.tick

    def ticked():
        n = w.box.n
        if w.box.n % 5 == 4 and copies and copies[0][0] == "told":
            w.lib.fc_ext(2, 5, *copies.pop(0)[1:])                # CORE_EXT_SPLIT, at the core's tick after
        tick()
        if n % 5 == 4 and copies and t0 + 1950 < w.sim.now:       # the last pass before A02's first step
            _, a, b = copies[0]
            w.lib.fc_set_handle(201, b)
            copies[0] = ("told", a, b)
    if queue == "copied":
        copies.append(("due", 2, 60))
        names[1] = [0, 60]
        w.box.tick = ticked

    def each(k):
        if k in (6, 22) and queue != "chain":
            w.lib.sc_patterns(k == 22, k == 6, k == 22)
        if k in (14, 30) and queue == "emptied":
            w.lib.sc_patterns(k == 30, k == 30, k == 30)
        if k in (15, 31):
            w.lib.sc_patterns(k == 15, k == 15, k == 31 or queue == "copied")
        if k in (17, 33) and queue != "copied":
            w.lib.fc_live(1, k == 33, 1)                          # its kit is there first
        if k in (18, 34):
            w.lib.sc_patterns(k == 18, k == 18, k == 18)
            for i in range(ahead):
                w.lib.fc_ext(3, 2, 30 + i, 0)                     # CORE_EXT_GIVEN: told one a pass, before the pattern
    w.play(40, each)
    said = [(m[1], m[3:5]) for m in w.told(0x2D, mark) if m[0] == 2]
    assert {p for p, _ in said} == {0, 1} and all(item in (names[p], [0, 1 + p]) for p, item in said), said
    assert not [m for m in w.box.sent[mark:] if m.name == "REQUEST"]
    assert not [m for t, side, m, _ in w.link.log if t > t0 and side == "pi" and getattr(m, "name", "") == "MSG"
                and m.data[0] in (0x2E, 0x66)]


@pytest.mark.parametrize("step", [14, 15])
def test_a_pattern_picked_too_late_for_this_bar_waits_for_the_next(s, step):
    """A02 has no steps: A01 plays once more, and nothing of it is missing"""
    got, n = [], [0]

    def each(k):
        d = s.din()[n[0]:]
        n[0] += len(d)
        got.extend([k - 1] * d.count(0x90))
        if k == step:
            s.lib.sc_patterns(0, 1, 0)
        if k == 31:
            s.lib.sc_patterns(1, 1, 0)
    s.play(38, each)
    assert got == [0, 4, 16, 20]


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
    knobs = blk(60 << 8, 64 << 8, 64 << 8, 64 << 8, 60 << 8, 100 << 8, 64 << 8, 64 << 8, *PAGE2)
    sounds(w, [v >> 8 for v in knobs])
    w.lib.fc_voice(1, SD, 0, 0, 0, knobs, 60)
    w.sim.run(500)
    at = len(w.pi.heard(0)[0])
    w.play(8)
    out = w.pi.heard(0, at)
    assert max(map(abs, out[5])) > 1 << 24                        # SD's way into the Rytm
    assert not any(max(map(abs, c)) for n, c in enumerate(out) if n != 5)


def test_a_unison_stack_set_on_poly_config_is_heard(w):
    """POLY CONFIG on the Rytm, the real Play and PLAITS: the mod asks for the stack's instances, and the note is as far
    below itself as above. The instances turn each other down (../../services/common/svc.h Together), which they only can
    where the runtime has them in one voice group and one copy"""
    scale(w)
    w.lib.fc_select(SD)
    w.lib.fc_machine(SD, SLOTS[PLAITS])
    w.sim.run(2500)
    w.tap("UP", "TRIG")
    w.sim.run(300)
    w.tap("YES")
    w.sim.run(1000)
    w.tap("T1")
    for k, v in enumerate((100, 0, 64, 64, 64, 127, 64, 64)):     # LEV and P1..P7, in the kit
        w.lib.core_param_set(SD, 9 + k, v << 8, 0)
    for k, v in enumerate(PAGE2):
        w.lib.core_param_set(SD, 17 + k, v, 0)
    w.sim.run(500)

    def cents():                                                  # how strong the note is 50 cents down, in tune and 50 up
        at = len(w.pi.heard(0)[0])
        w.play(8)
        x = w.pi.heard(0, at)[5]
        on = next(k for k, v in enumerate(x) if abs(v) > 1 << 20)
        return [tone(x[on + 2400:on + 2400 + 19200], 60 + c) for c in (-0.5, 0, 0.5)]
    low, alone, high = cents()
    assert alone > 3 * max(low, high), (low, alone, high)
    w.tap("NO")
    w.sim.run(500)
    assert w.lib.sc_track_menu() == b"closed"
    w.sim.run(500)
    for knob, by in ((0, 1), (2, 1), (3, 127)):                   # VOICES 1, UNISON 2, DETUNE 127
        w.lib.sc_enc(knob, by)
        w.sim.run(200)
    w.sim.run(2500)
    assert w.lib.sc_track_voices(SD) == 2, why(w)
    low, mid, high = cents()
    assert min(low, high) > 3 * mid, (low, mid, high)
    assert all(0.63 < x / alone < 0.79 for x in (low, high)), (low, high, alone)   # 1 / sqrt(2)


FM, LIVE_REC = 40, 2
CHORD_WORDS = [64] * 8 + [0] * 4                                  # P8, P1..P7; the sample words before the chord's


def third(c):
    """C E G has note 64, and the patch on a single C (which sounds a G too) does not"""
    return tone(c, 64)


def tone(c, note):
    """how strong the note is in c (Goertzel)"""
    k = 2 * math.cos(2 * math.pi * 440 * 2 ** ((note - 69) / 12) / 48000)
    a = b = 0.0
    for v in c:
        a, b = v + k * a - b, a
    return math.sqrt(max(a * a + b * b - k * a * b, 0)) / len(c)


def test_a_chord_on_the_pads_is_recorded_and_the_rytms_trig_plays_it(w):
    """Three pads on 6-OP FM while the Rytm records live: Play's chord goes into the step, and the step's own trig, which
    does not pass Play, sounds as all three"""
    edit = (ctypes.c_uint8 * 0x162A).from_address(ctypes.cast(w.lib.sc_edit_locks, ctypes.CFUNCTYPE(ctypes.c_void_p))())
    data = (ctypes.c_uint8 * 0x395).from_address(ctypes.cast(w.lib.sc_edit_data, ctypes.CFUNCTYPE(ctypes.c_void_p))())

    plays = []                                                    # the words the voice has, a step's locks among them

    def trig(note, seq, chord=(0, 0, 0, 0)):
        plays[:] = CHORD_WORDS + list(chord)
        w.lib.fc_seq_trig(seq)
        w.lib.fc_voice(SD_VOICE, SD, 1, 100, 0, blk(*(v << 8 for v in plays)), note)

    def sound(ms=400):
        at = len(w.pi.heard(0)[0])
        for _ in range(0, ms, 10):                                # the Rytm runs the voice in every block
            w.sim.run(10)
            w.lib.fc_voice(SD_VOICE, SD, 0, 0, 0, blk(*(v << 8 for v in plays)), 60)
        return w.pi.heard(0, at)[4 + SD_VOICE][9600:]
    scale(w)
    w.lib.fc_select(SD)
    w.lib.sc_set_machine(SD, FM)
    sounds(w, CHORD_WORDS + [0] * 4)
    w.lib.sc_edit_start(71, 0)
    w.sim.run(3000)
    trig(60, 1)
    one = third(sound())
    w.lib.sc_mode(LIVE_REC, 1)
    w.lib.fc_play(1)
    w.sim.run(300)
    for note in (60, 64, 67):
        trig(note, 0)
        assert not w.lib.pl_live_rec(SD, note, 100, 6)
        w.sim.run(4)
    hand = third(sound())
    w.lib.fc_voice(SD_VOICE, SD, 0, 0, 1, blk(*(v << 8 for v in CHORD_WORDS + [0] * 4)), 67)
    w.sim.run(300)
    assert w.told(0x28), why(w)
    sent = w.said(0x28)[-1][2:]
    assert w.lib.sc_edit(0) == 1 and sent[:2] == [SD, data[0x86]], (sent, why(w))
    chord = [edit[88 * 6 + 42 + 2 * k] for k in range(4)]
    assert chord == sent[2:6] and chord[0] > 0
    w.lib.sc_mode(LIVE_REC, 0)
    w.sim.run(3000)
    trig(data[0x86], 1, chord)
    step = third(sound())
    assert hand > 4 * one and step > 4 * one, (one, hand, step)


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



def test_a_controller_is_learned_from_the_rytm_and_from_a_usb_device(w):
    """the real Modulation, through the mod's note routes; the computer's controllers do not reach it"""
    assert w.sim.until(lambda: w.lib.sc_md() != NONE14, 30_000)
    w.sim.run(500)
    pi = rtloop.lib()
    u32 = ctypes.c_uint32
    pi.plat_host_midi_plug.argtypes, pi.plat_host_midi_plug.restype = [u32, u32, ctypes.c_char_p], None
    pi.plat_host_midi_put.argtypes, pi.plat_host_midi_put.restype = [u32] * 4, None
    pi.plat_host_midi_plug(1, 0xFF, b"Faders")
    pi.plat_host_midi_plug(0x7F, 0xFF, b"")
    w.sim.run(100)

    def line(text):
        mark = len(w.said(0x60))
        w.lib.sc_md_line(text)
        w.sim.run(100)
        return bytes(w.said(0x60)[mark][2:]).decode()
    assert line(b"learn=fader") == "learn: 0 routes, waiting for a CC"
    pi.plat_host_midi_put(0x7F, 0xB0, 1, 2)                       # the computer's
    w.sim.run(100)
    assert line(b"learn") == "learn: 0 routes, waiting for a CC"
    pi.plat_host_midi_put(1, 0xB0, 7, 100)
    w.sim.run(100)
    assert line(b"learn") == "learn: 1 route: 1: port 2 ch 1 CC 7 -> fader"
    pi.plat_host_midi_plug(1, 0xFF, None)
    pi.plat_host_midi_plug(0x7F, 0xFF, None)


def test_the_rytms_own_sound_is_moved_from_a_learned_controller(w):
    """the real Modulation and box/params.c: a controller sets BD's filter offset, which holds and goes with its route"""
    assert w.sim.until(lambda: w.lib.sc_md() != NONE14, 30_000)
    w.sim.run(500)
    pi, u32, n = rtloop.lib(), ctypes.c_uint32, 13 * 42
    pi.plat_host_midi_plug.argtypes, pi.plat_host_midi_plug.restype = [u32, u32, ctypes.c_char_p], None
    pi.plat_host_midi_put.argtypes, pi.plat_host_midi_put.restype = [u32] * 4, None
    pi.plat_host_midi_plug(1, 0xFF, b"Faders")
    base = (ctypes.c_uint16 * n)(*[40 << 8] * n)

    def moved(ms):
        out = (ctypes.c_uint16 * n)()
        for _ in range(ms // 10):
            w.sim.run(10)
            w.lib.sc_param_blocks(1, base, 0, out)
        return {divmod(k, 42): (v - base[k]) / 256 for k, v in enumerate(out) if v != base[k]}
    assert moved(200) == {}
    w.lib.sc_md_line(b"learn=RT1:FRQ:20")
    moved(100)
    pi.plat_host_midi_put(1, 0xB0, 7, 127)
    got = moved(200)
    assert len(got) == 1 and 19.9 < list(got.values())[0] <= 20.1 and list(got)[0][0] == 0
    assert moved(2000) == got                                     # said again before the 250 ms are over
    w.lib.sc_md_line(b"learn=clear:1")
    assert moved(300) == {} and w.lib.sc_prm(1) == 0              # and the Rytm's side is asleep again
    w.lib.sc_md_line(b"learn=RYTM:SCN:12")
    moved(100)
    pi.plat_host_midi_put(1, 0xB0, 8, 127)
    moved(100)
    assert w.lib.sc_prm(3) == 11, w.said(0x60)[-1]                 # scene 12
    w.lib.sc_md_line(b"learn=clear:1")
    pi.plat_host_midi_plug(1, 0xFF, None)


def test_an_lfo_on_a_send_fx_set_to_trig_asks_for_the_rytms_notes(w):
    """the real Modulation: box/modulation.c sends 'N' while such an LFO is on, and not before or after"""
    assert w.sim.until(lambda: w.lib.sc_md() != NONE14, 30_000)
    w.sim.run(500)

    def say(*b):
        assert w.lib.sc_md_send(bytes(b), len(b))
        w.sim.run(100)
        return w.lib.sc_md_notes()
    assert say(ord("L"), ord("S"), 0, 3, 1) == 0                  # LFO 1 on TRIG, no target yet
    assert say(ord("L"), ord("T"), 0, 0, 2 << 3) == 1             # FX1:P2
    assert say(ord("L"), ord("S"), 0, 3, 0) == 0


def test_an_insert_set_on_its_page_is_heard(w):
    """the real Modulation and INSERT, box/inserts.c: UP + FX, SLOT A's TYPE to FILTER, CUT down, and the same note is a duller sound"""
    assert w.sim.until(lambda: w.lib.sc_md() != NONE14, 30_000)
    scale(w)
    w.lib.fc_select(SD)
    w.lib.fc_machine(SD, SLOTS[PLAITS])
    w.sim.run(2500)
    knobs = blk(60 << 8, 64 << 8, 64 << 8, 64 << 8, 60 << 8, 100 << 8, 64 << 8, 64 << 8, *PAGE2)

    def note():
        at = len(w.pi.heard(0)[0])
        w.lib.fc_voice(1, SD, 1, 100, 0, knobs, 60)
        w.sim.run(1500)
        return w.pi.heard(0, at)[5]
    plain = note()
    assert w.lib.sc_ins(SD, 0) == NONE14 and max(map(abs, plain)) > 1 << 22
    before = w.pic()
    w.tap("UP", "FX")
    w.sim.run(500)
    page = w.pic()
    assert page != before
    w.lib.sc_enc(5, 1)
    w.sim.run(200)
    w.lib.sc_enc(0, -40)
    w.sim.run(200)
    assert w.pic() != page
    w.sim.run(2500)
    assert w.lib.sc_ins(SD, 0) != NONE14
    dull = note()

    def rough(x):                                                 # how much of it changes from frame to frame
        return sum(abs(b - a) for a, b in zip(x, x[1:])) / (sum(map(abs, x)) + 1)
    assert 1 << 20 < max(map(abs, dull)) < max(map(abs, plain)) / 2 and rough(dull) < 0.8 * rough(plain)


def test_sends_and_levels_are_moved_and_heard(w):
    """the real Modulation, BOX RETURN, TRACK OUT and INSERT BUS, box/buses.c: a voice's level into bus 3 is heard on PRE through
    bus 3's chain, and an LFO opens a track's send to FX1 and its level into bus 1 where both stand at 0"""
    assert w.sim.until(lambda: w.lib.sc_md() != NONE14, 30_000)
    w.lib.fc_select(SD)
    w.lib.fc_machine(SD, SLOTS[PLAITS])
    w.lib.fc_word(SD, 0, 0)                                       # neither SEND FX
    w.sim.run(2500)
    knobs = blk(60 << 8, 64 << 8, 64 << 8, 64 << 8, 60 << 8, 100 << 8, 64 << 8, 64 << 8, *PAGE2)
    voice = 2                                                     # upstream's V3

    def say(*b):
        assert w.lib.sc_md_send(bytes(b), len(b))
        w.sim.run(100)

    def pre():
        at = len(w.pi.heard(0)[0])
        w.lib.fc_voice(1, SD, 1, 100, 0, knobs, 60)
        w.sim.run(1500)
        return max(max(map(abs, w.pi.heard(0, at)[c])) for c in (2, 3))
    assert pre() == 0
    level = [ord("I"), ord("S"), 14, 3 * voice + 2]
    say(*level, 127)
    w.sim.run(1500)
    assert w.lib.sc_bus() == NONE14 and pre() == 0                # nothing on bus 3 yet
    say(ord("I"), ord("S"), 10, 0, 1)                             # FILTER
    w.sim.run(2500)
    assert w.lib.sc_bus() != NONE14 and pre() > 1 << 20, chr(10).join(map(str, why(w)))
    say(*level, 0)
    w.sim.run(1500)
    assert pre() == 0

    w.lib.sc_field_set(0, 1)                                      # FX1's TYPE
    w.sim.run(2500)
    w.pi.input(0, 3, 200, 1 << 28)                                # what comes back of the Rytm's SD: its stem
    assert w.lib.sc_sfx(0, 0) != NONE14 and pre() == 0
    for target in (3 << 11 | SD << 5, 5 << 11 | voice << 5):      # S2:F1, X3:B1
        for field, v in ((0, 4), (1, 64), (4, 63)):               # SQR, several a second; DEPTH
            say(ord("L"), ord("S"), 0, field, v)
        say(ord("L"), ord("T"), 0, target & 255, target >> 8)
        assert pre() > 1 << 16, (hex(target), why(w))
        say(ord("L"), ord("T"), 0, 0, 0)
        w.sim.run(12_000)                                         # its tail
        assert pre() < 1 << 12, hex(target)


def test_an_amp_set_on_its_page_plays_its_capture(w):
    """the real Modulation and INSERT AMP, box/inserts.c, captures on the card: TYPE to AMP brings the other file,
    MODL another capture's sound, GAIN the level; with another TYPE again the track keeps the file"""
    nam_files.card(w.card / "Expander" / "shared" / "NAM")
    assert w.sim.until(lambda: w.lib.sc_md() != NONE14, 30_000)
    scale(w)
    w.lib.fc_select(SD)
    w.lib.fc_machine(SD, SLOTS[PLAITS])
    w.sim.run(2500)
    knobs = blk(60 << 8, 64 << 8, 64 << 8, 64 << 8, 60 << 8, 100 << 8, 64 << 8, 64 << 8, *PAGE2)

    def note():
        at = len(w.pi.heard(0)[0])
        w.lib.fc_voice(1, SD, 1, 100, 0, knobs, 60)
        w.sim.run(1500)
        return w.pi.heard(0, at)[5]

    def turn(knob, by):
        w.lib.sc_enc(knob, by)
        w.sim.run(200)

    def rough(x):                                                 # how much of it changes from frame to frame
        return sum(abs(b - a) for a, b in zip(x, x[1:])) / (sum(map(abs, x)) + 1)
    w.tap("UP", "FX")
    w.sim.run(500)
    turn(5, 1)
    w.sim.run(2500)
    assert w.lib.sc_ins(SD, 0) != NONE14 and w.lib.sc_ins(SD, 2) == 19              # INSERT
    for _ in range(8):
        turn(5, 6)
    w.sim.run(3000)
    assert w.lib.sc_ins(SD, 0) != NONE14 and w.lib.sc_ins(SD, 2) == 23              # INSERT AMP
    first = note()
    turn(0, 60)
    turn(0, 60)
    w.sim.run(1000)
    last = note()
    assert min(max(map(abs, x)) for x in (first, last)) > 1 << 22
    assert abs(rough(last) / rough(first) - 1) > 0.2              # another capture is another sound
    turn(1, -40)
    assert max(map(abs, note())) < max(map(abs, last)) / 2
    turn(5, -6)
    w.sim.run(2500)
    assert w.lib.sc_ins(SD, 0) != NONE14 and w.lib.sc_ins(SD, 2) == 23


def test_a_master_set_on_its_page_is_heard(w):
    """the real Library, Modulation and MASTER, box/master.c: a track on POST, LEFT from SIDECAR to MASTER, SLOT 1's TYPE to FILTER, CUT down"""
    assert w.sim.until(lambda: w.lib.sc_md() != NONE14, 30_000)
    scale(w)
    w.lib.fc_select(SD)
    w.lib.fc_machine(SD, SLOTS[PLAITS])
    w.sim.run(2500)
    put(w, OUT, SD_VOICE, POST)
    for _ in range(40):                                           # the audio interrupt's part of box/trackout.c
        audio_block(w)
        w.sim.run(40)
    knobs = blk(60 << 8, 64 << 8, 64 << 8, 64 << 8, 60 << 8, 100 << 8, 64 << 8, 64 << 8, *PAGE2)

    def note():
        at = len(w.pi.heard(0)[0])
        w.lib.fc_voice(1, SD, 1, 100, 0, knobs, 60)
        w.sim.run(1500)
        return w.pi.heard(0, at)
    out = note()
    plain = out[0]
    assert w.lib.sc_mst(0) == NONE14 and max(map(abs, plain)) > 1 << 20 and not any(map(abs, out[5]))
    w.tap("UP", "YES")
    w.sim.run(300)
    for _ in range(2):                                            # the last page but SONG, which is there only with a song
        if w.lib.sc_md_page() != 2:
            w.tap("LEFT")
            w.sim.run(800)
    assert w.lib.sc_md_page() == 2
    w.lib.sc_enc(5, 1)
    w.sim.run(200)
    w.lib.sc_enc(0, -40)
    w.sim.run(2500)
    assert w.lib.sc_mst(0) != NONE14 and w.lib.sc_mst(2)
    dull = note()[0]

    def rough(x):                                                 # how much of it changes from frame to frame
        return sum(abs(b - a) for a, b in zip(x, x[1:])) / (sum(map(abs, x)) + 1)
    assert 1 << 18 < max(map(abs, dull)) < max(map(abs, plain)) / 2 and rough(dull) < 0.8 * rough(plain)


def test_a_scene_locked_from_the_rytms_page_is_heard(w):
    """the real Modulation, box/scene_lock.c and box/params.c: PAGE + T15, T1, a turn of BD's filter knob, and the fader at A plays it"""
    assert w.sim.until(lambda: w.lib.sc_md() != NONE14, 30_000)
    w.sim.run(4000)                                               # the splash
    w.lib.sc_header.restype = ctypes.c_char_p
    w.lib.fc_select(0)
    n = 13 * 42
    base = (ctypes.c_uint16 * n)(*[40 << 8] * n)

    def moved(ms):
        out = (ctypes.c_uint16 * n)()
        for _ in range(ms // 10):
            w.sim.run(10)
            w.lib.sc_param_blocks(1, base, 0, out)
        return {divmod(k, 42): (v - base[k]) / 256 for k, v in enumerate(out) if v != base[k]}

    def line():
        moved(150)
        return w.lib.sc_header().decode()
    for name in ("PAGE", "T15"):
        assert w.lib.sc_key(KEYS[name], 1) == 1
    assert line() == "SET A: T1-12"
    for down in (1, 0):
        w.lib.sc_key(KEYS["T1"], down)
    assert line() == "EDIT A: SCENE 1"
    assert w.lib.sc_page_turn(130, 30, 40 << 8, 20 << 8) == 1
    assert line() == "A FRQ 60 >40"
    for name in ("T15", "PAGE"):
        assert w.lib.sc_key(KEYS[name], 0) == 1
    got = moved(1500)
    assert list(got) == [(0, 30)] and 19.9 < got[0, 30] <= 20.1, got


def test_a_pattern_change_writes_no_file_and_a_reload_brings_back_the_steps_from_before_the_edit(s):
    """after a pattern change the Rytm's copy for RELOAD PATTERN names the pattern's item too: the Pi copies the pattern's
    records when one is edited, not before, and the copy keeps them as they were"""
    def files():
        return {p.name: p.read_bytes()[16:] for p in s.card.rglob("p*/*.rec")}
    s.sim.run(3000)
    before = files()
    assert list(before) == ["500110200.rec"]                      # SD on the pattern with item 1
    for p in (1, 0, 1, 0):
        s.lib.fc_share(200 + p, 1)
        s.lib.sc_patterns(p, p, p)
        s.lib.fc_live(p, p, 1)
        s.sim.run(3000)
    assert files() == before
    s.tap("T9")
    s.sim.run(4000)
    after = files()
    assert sorted(after) == ["500110200.rec", "506510200.rec"]    # the copy's item is 101
    assert after["506510200.rec"] == before["500110200.rec"] != after["500110200.rec"]
    s.tap("T13")                                                  # no second copy for a second edit
    s.sim.run(4000)
    assert sorted(files()) == sorted(after) and files()["506510200.rec"] == before["500110200.rec"]
    s.lib.fc_set_handle(200, 101)                                 # RELOAD PATTERN: the pattern from its copy
    s.sim.run(1000)
    for _ in range(20):
        block(s)
    assert steps(s, 14) == [0, 4]


def test_a_track_saved_and_reloaded_on_the_rytm_has_its_steps(s):
    """stock's copy for RELOAD has an item of its own once a step was edited after a pattern change"""
    kept = 328                                                    # sidecar_host.c PL_KEPT: the stand-in's item
    s.lib.fc_set_handle(kept, 9)
    s.lib.sc_clip(0, 1, 5, SD, 0xFF)                              # CLIP_TRACK, CLIP_SAVE
    s.sim.run(1000)
    s.tap("T9")
    s.sim.run(1000)
    s.lib.sc_clip(0, 1, 4, SD, 0xFF)                              # CLIP_RELOAD
    s.sim.run(1000)
    assert steps(s, 14) == [0, 4]
