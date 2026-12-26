# SPDX-License-Identifier: GPL-3.0-or-later
"""The Rytm's own sound parameters, moved by Modulation (box/params.c): offsets, overrides and MORPH on the words the voices
read, the velocity of a trig, the scene and the PERF macros, and when all of it is let go; and what the client mod says of
its kit and machines. The service's part is played by the test. Flashed and on the +Drive."""
import ctypes

import pytest

from test_client import NONE14, on, w  # noqa: F401

SCENE, PERF, OFFSET, OVERRIDE, CLEAR, MORPH, FADER = 2, 3, 4, 5, 6, 9, 10
FRQ, WORDS = 30, 13 * 42
BASE = [(20 + k % 80) << 8 for k in range(WORDS)]
RELOADED = 4


def two(v):
    return [v >> 7 & 127, v & 127]


def say(w, *data):  # noqa: F811
    """what follows 5A 01, as it comes in"""
    w.pi._send(w.port, "MSG", owner=0, inst=w.lib.sc_md(), data=bytes([0x5A, 1, *data]))
    w.sim.run(20)


def boxes(w, since=0):  # noqa: F811
    """what the box said it plays: new, the kit, the machines"""
    return [list(m.data[3:]) for m in w.box.sent[since:]
            if m.name == "MSG" and m.inst == w.lib.sc_md() and bytes(m.data[:3]) == b"\x5a\x01\x20"]


@pytest.fixture
def p(w):  # noqa: F811
    w.box.words = False
    assert w.sim.until(lambda: w.lib.sc_md() != NONE14, 20_000)
    w.sim.run(300)
    after(w)                                                      # the block in which it finds that the link is new
    return w


def after(p, n=1, lfo=0, base=BASE):
    """the words the voices read, n blocks on"""
    out = (ctypes.c_uint16 * WORDS)()
    p.lib.sc_param_blocks(n, (ctypes.c_uint16 * WORDS)(*base), lfo, out)
    return list(out)


def moved(p, n=1, base=BASE, **k):
    """{(track, word): by how much}"""
    return {divmod(i, 42): v - base[i] for i, v in enumerate(after(p, n, base=base, **k)) if v != base[i]}


def offset(p, t, word, steps, ramp=0, kit=0):
    say(p, OFFSET, kit, ramp, 1, t, word, *two(int(steps * 64) & 0x3FFF))


def override(p, t, word, value, mix=127, ramp=0):
    say(p, OVERRIDE, 0, ramp, 1, t, word, *two(int(value * 128)), mix)


def test_the_service_is_told_the_kit_and_the_machines(p):
    first = boxes(p)
    assert len(first) == 1 and first[0][:2] == [1, 0] and len(first[0]) == 14
    machine = p.lib.sc_track_machine
    assert first[0][2:] == [machine(t) for t in range(12)]
    mark = len(p.box.sent)
    p.sim.run(2000)
    assert not boxes(p, mark)                                     # nothing changed, nothing said
    on(p, 3, 0)                                                   # PLAITS on LT
    assert boxes(p, mark)[-1] == [0, 0, *first[0][2:5], 0x7F, *first[0][6:]]
    mark = len(p.box.sent)
    p.lib.fc_play_kit(5)
    p.sim.run(200)
    assert [b[:2] for b in boxes(p, mark)] == [[0, 5]]
    mark = len(p.box.sent)
    p.lib.sc_kit_event(9, RELOADED)                               # another kit's
    p.sim.run(200)
    assert not boxes(p, mark)
    p.lib.sc_kit_event(5, RELOADED)
    p.sim.run(200)
    assert [b[:2] for b in boxes(p, mark)] == [[1, 5]]
    mark = len(p.box.sent)
    p.pi.restart()
    assert p.sim.until(lambda: boxes(p, mark), 30_000)
    p.sim.run(1000)
    assert [b[:2] for b in boxes(p, mark)] == [[1, 5]]


def test_an_offset_moves_one_word_and_nothing_else(p):
    assert moved(p) == {} and p.lib.sc_prm(1) == 0                # asleep with nothing moved
    offset(p, 2, FRQ, 10.5)
    assert moved(p) == {(2, FRQ): 10.5 * 256}
    offset(p, 2, FRQ, -10.5, ramp=8)                              # on the way: a line, and there at the last block
    line = [moved(p).get((2, FRQ), 0) for _ in range(9)]
    assert line == sorted(line, reverse=True) and line[-1] == line[-2] == -10.5 * 256
    assert abs(line[3]) < 64
    offset(p, 2, FRQ, 127)
    assert after(p)[2 * 42 + FRQ] == 0x7FFF                       # it does not wrap
    offset(p, 2, FRQ, 0)
    assert moved(p) == {} and moved(p) == {} and p.lib.sc_prm(0) == p.lib.sc_prm(1) == 0


def test_the_lfo_adds_to_it_and_reads_its_own_settings_moved(p):
    offset(p, 0, FRQ, 4)
    offset(p, 0, 2, 3)                                            # words 1..8 are the LFO's own: in place before it runs
    got = after(p, lfo=50)
    assert got[FRQ] == BASE[FRQ] + 50 + 4 * 256 and got[FRQ + 1] == BASE[FRQ + 1] + 50
    assert p.lib.sc_lfo_saw(0, 2) == BASE[2] + 3 * 256 and p.lib.sc_lfo_saw(0, FRQ) == BASE[FRQ]


def test_an_override_takes_the_place_of_the_words_own_value(p):
    override(p, 1, FRQ, 100)
    assert after(p)[42 + FRQ] == 100 * 256
    assert after(p, lfo=300)[42 + FRQ] == 100 * 256 + 300         # the LFO still plays around it
    override(p, 1, FRQ, 100, mix=64)
    half = after(p)[42 + FRQ]
    assert abs(half - (100 * 256 * 64 + BASE[42 + FRQ] * 63) / 127) < 8
    override(p, 1, FRQ, 0, mix=0)
    assert moved(p) == {}


def test_morph_goes_between_two_scenes_by_the_fader_alone(p):
    say(p, FADER, 0, *two(0), 0)
    say(p, MORPH, 0, 3, 0, FRQ, 3, *two(10 * 128), *two(90 * 128), 0, FRQ + 1, 1, *two(110 * 128), *two(0),
        12, 20, 2, *two(0), *two(5 * 128))
    after(p, 8)                                                   # a new part comes in over 8 blocks
    at = lambda: [after(p)[i] for i in (FRQ, FRQ + 1, 12 * 42 + 20)]   # noqa: E731
    own = [BASE[i] for i in (FRQ, FRQ + 1, 12 * 42 + 20)]
    assert at() == [10 * 256, 110 * 256, own[2]]
    say(p, FADER, 0, *two(16383), 0)
    assert at() == [90 * 256, own[1], 5 * 256]
    say(p, FADER, 0, *two(8192), 0)
    got = at()
    want = [50 * 256, (110 * 256 + own[1]) / 2, (5 * 256 + own[2]) / 2]
    assert all(abs(g - v) < 8 for g, v in zip(got, want))
    say(p, MORPH, 0, 2, 0, FRQ, 0, 0, 0, 0, 0, 0, FRQ + 1, 0, 0, 0, 0, 0)
    assert moved(p, 10).keys() == {(12, 20)}
    say(p, MORPH, 0, 1, 12, 20, 0, 0, 0, 0, 0)
    assert moved(p, 10) == {}


def test_a_step_lock_is_the_words_own_value(p):
    """Play's lock (62) stands where a stock lock would: under an override, and an offset adds to it"""
    p.lib.sc_patterns(0, 0, 0)
    play = lambda *d: (p.pi._send(p.port, "MSG", owner=0, inst=p.lib.sc_play(1), data=bytes(d)), p.sim.run(20))   # noqa: E731
    play(0x2E, 1, 0, 0, 2, 0, 0, 0, 0)
    for word in (FRQ, 3):
        play(0x62, 1, 2, word, 1, *two(60 * 128), 0, 0)
        at = 2 * 42 + word
        assert after(p)[at] == 60 * 256
        offset(p, 2, word, 5)
        assert after(p)[at] == 65 * 256
        offset(p, 2, word, 0)
        override(p, 2, word, 100, mix=64)
        assert abs(after(p)[at] - (100 * 256 * 64 + 60 * 256 * 63) / 127) < 8
        play(0x62, 1, 2, word, 0, 0, 0, 0, 0)
        assert abs(after(p)[at] - (100 * 256 * 64 + BASE[at] * 63) / 127) < 8
        override(p, 2, word, 0, mix=0)
        assert moved(p) == {}


def test_the_rytms_own_scene_stays_above_an_override(p):
    override(p, 1, FRQ, 100)
    override(p, 1, FRQ + 1, 100)
    locks = (ctypes.c_uint16 * 48)(*([26 + 42 + FRQ] + [25] * 47))
    p.lib.sc_scene(1, locks)
    assert moved(p).keys() == {(1, FRQ + 1)}
    offset(p, 1, FRQ, 2)                                          # an offset adds to it
    assert moved(p)[1, FRQ] == 512
    p.lib.sc_scene(0, locks)
    assert after(p)[42 + FRQ] == 102 * 256


def test_the_amounts_of_velocity_and_aftertouch(p):
    """moved by 32 of 128, a quarter of the source goes on the word it leads to"""
    p.lib.sc_mod_route(4, 1, 0, 26 + 42 * 4 + FRQ)                # VELOCITY MOD 2 to FRQ
    p.lib.sc_mod_route(4, 4, 0, 26 + 42 * 4 + 2)                  # AFTERTOUCH 1 to an LFO's setting
    p.lib.sc_source(4, 100 << 8, 64 << 8, 0)
    offset(p, 4, 49, 32)
    offset(p, 4, 52, 32)
    assert moved(p) == {(4, FRQ): 100 * 256 // 4, (4, 2): 64 * 256 // 4}
    assert p.lib.sc_lfo_saw(4, 2) == BASE[4 * 42 + 2] + 64 * 64
    offset(p, 4, 49, 0)
    offset(p, 4, 52, 0)
    after(p)
    assert moved(p) == {}


def test_a_trigs_velocity(p):
    vel = lambda v, t=1: (after(p), p.lib.sc_trig_vel(t, v))[1]   # noqa: E731
    assert vel(90) == 90
    offset(p, 1, 56, -20)
    assert (vel(90), vel(10), vel(90, 2)) == (70, 1, 90)          # never 0, which would be no trig
    offset(p, 1, 56, 100)
    assert vel(90) == 127
    offset(p, 1, 56, 0)
    override(p, 1, 56, 33)
    assert vel(90) == 33
    override(p, 1, 56, 33, mix=0)
    after(p)
    assert vel(90) == 90


def test_everything_goes_when_the_kit_does(p):
    offset(p, 0, FRQ, 5)
    offset(p, 0, FRQ, 7, kit=3)                                   # meant for another kit
    assert moved(p) == {(0, FRQ): 5 * 256}
    p.lib.fc_play_kit(3)
    assert moved(p) == {}
    offset(p, 0, FRQ, 7, kit=3)
    assert moved(p) == {(0, FRQ): 7 * 256}
    p.lib.sc_kit_event(3, RELOADED)
    assert moved(p) == {}


def test_it_fades_when_nothing_comes_any_more(p):
    offset(p, 0, FRQ, 5)
    assert moved(p, 330) == {(0, FRQ): 5 * 256}
    assert 0 < moved(p, 45)[0, FRQ] < 5 * 256                     # 250 ms, then over 21
    assert moved(p, 40) == {} and p.lib.sc_prm(1) == 0
    offset(p, 0, FRQ, 5)
    offset(p, 1, FRQ, 6)
    after(p)
    say(p, CLEAR, 0, 0, 2, 0)                                     # one track's
    assert moved(p) == {(0, FRQ): 5 * 256}


def test_it_fades_when_the_link_goes(p):
    offset(p, 0, FRQ, 5)
    after(p)
    p.pi.restart()
    assert p.sim.until(lambda: p.lib.sc_prm(1) and moved(p).get((0, FRQ), 0) < 5 * 256, 20_000)
    assert moved(p, 40) == {}


def test_128_at_once_and_no_more(p):
    words = [w for w in range(5, 38) if w != 29]
    for t in range(5):
        for at in range(0, len(words), 16):
            some = words[at:at + 16]
            say(p, OFFSET, 0, 0, len(some), *[x for word in some for x in (t, word, *two(64))])
            after(p)
    assert len(moved(p)) == p.lib.sc_prm(0) == 128
    say(p, CLEAR, 0, 0, 1, 0)
    after(p)
    offset(p, 9, FRQ, 1)
    assert moved(p)[9, FRQ] == 256 and p.lib.sc_prm(0) == 128 - 32 + 1


@pytest.mark.parametrize("data", [
    (OFFSET, 0, 0, 1, 0, 0, 1, 0), (OFFSET, 0, 0, 1, 0, 4, 1, 0), (OFFSET, 0, 0, 1, 13, 9, 1, 0),
    (OFFSET, 0, 0, 1, 12, 29, 1, 0), (OFFSET, 0, 0, 1, 12, 56, 1, 0), (OFFSET, 0, 0, 1, 0, 42, 1, 0),
    (OFFSET, 0, 0, 1, 0, 57, 1, 0), (OFFSET, 0, 0, 2, 0, 9, 1, 0), (OFFSET, 0, 0, 0), (OVERRIDE, 0, 0, 1, 0, 48, 1, 0, 127),
    (MORPH, 0, 1, 0, 9, 4, 0, 0, 0, 0), (FADER, 0, 0, 0), (CLEAR, 0, 0, 0), (OFFSET,), (MORPH, 0), (7,), (0,)])
def test_what_it_does_not_take(p, data):
    say(p, *data)
    assert moved(p) == {} and p.lib.sc_prm(0) == p.lib.sc_prm(1) == 0


def test_the_scene_and_the_macros(p):
    say(p, SCENE, 5)
    assert p.lib.sc_prm(3) == 4
    say(p, SCENE, 0)
    assert p.lib.sc_prm(3) == -1
    say(p, SCENE, 13)
    assert p.lib.sc_prm(3) == -1
    say(p, PERF, 12, 99)
    assert (p.lib.sc_prm(4), p.lib.sc_prm(5), p.lib.sc_prm(6)) == (11, 99, 1)
    say(p, PERF, 0, 99)
    say(p, PERF, 13, 99)
    assert p.lib.sc_prm(6) == 1
