# SPDX-License-Identifier: GPL-3.0-or-later
"""box/outside.c heard: the client mod with the real Library and MASTER on expander-runtime's C runtime, a computer on its USB-C
port and a second box beside the Rytm, each on a clock of its own. `make live`, as test_play_live.py."""
import pytest

import test_play_live as live  # noqa: I001  (skips the module without a built runtime)
from test_client import NONE14
from test_play_live import rtloop, w  # noqa: F401

import test_boxlink as other  # noqa: E402  (expander-runtime/tests)
import test_computer as pc  # noqa: E402

FX, LEVEL, SIX_DOWN = 2, 0.25, 0.25 * 4106 / 8192


@pytest.fixture
def installed(monkeypatch):
    """before the runtime starts: the computer, 80 ppm off the Rytm's clock, and the second box"""
    pc.lib().rt_test_loop_computer(12, 12, 80.0)
    pc.lib().rt_test_loop_plays(0, 1000.0, 0.0)                   # nothing yet, from any of them
    other.sine(0, 0, 1000.0, 0.0), other.sine(1, 0, 1000.0, 0.0)
    other.lib().rt_test_loop_clocks(0.0, -60.0)
    loop = rtloop.LoopPi
    monkeypatch.setattr(rtloop, "LoopPi", lambda sim, boxes, **kw: loop(sim, 2, **kw))
    yield []
    pc.lib().rt_test_loop_computer(0, 0, 0.0)
    other.lib().rt_test_loop_clocks(0.0, 0.0)


@pytest.fixture
def x(w):  # noqa: F811
    assert w.sim.until(lambda: w.lib.sc_ext(0) == 2, 30_000)
    w.sim.run(6000)                                               # the resamplers have settled
    return w


def says(x, line):
    d = b"PC" + line.encode()
    assert x.lib.sc_to_library(d, len(d))
    x.sim.run(1500)


def heard(x, ms=1000):
    at = len(x.pi.heard(0)[0])
    x.sim.run(ms)
    return x.pi.heard(0, at)


def is_tone(got, level):
    """A quarter of a second at a time: over a whole one the resamplers' slow following of the other clock is most of what is left."""
    parts = [pc.tone(got[k:k + 12000]) for k in range(0, len(got) - 11999, 12000)]
    ok = len(parts) >= 3 and all(abs(have - level) < 0.002 and abs(f - 1000) < 0.2 and rest < -50 for have, f, rest in parts)
    if not ok:
        print(parts)
    return ok


def test_the_computer_plays_into_the_rytm_and_records_it(x):
    pc.lib().rt_test_loop_plays(6, 1000.0, LEVEL)                 # OUT 7: BT's way in
    other.sine(0, 4, 1000.0, LEVEL / 2)                                # the Rytm's RS/CP: IN 5
    at = pc.now()
    out = heard(x, 2500)
    assert is_tone(out[6][-48000:], LEVEL) and not [k for k in range(12) if k != 6 and any(out[k])]
    assert is_tone(list(pc.recorded(4, at))[-48000:], LEVEL / 2)
    assert not any(pc.recorded(3, at)) and not any(pc.recorded(6, at))
    says(x, "mac=off")
    assert not any(any(c) for c in heard(x))
    says(x, "mac=on")
    x.sim.run(5000)                                               # they settle again
    assert is_tone(heard(x)[6], LEVEL)


def test_the_other_box_plays_on_pre_when_it_is_asked_for(x):
    other.sine(1, 1)                                              # its MAIN R
    x.sim.run(2500)
    assert not any(any(c) for c in heard(x))
    says(x, "a4=on")
    x.sim.run(2500)
    out = heard(x)
    assert is_tone(out[FX + 1], SIX_DOWN) and not [k for k in range(12) if k != FX + 1 and any(out[k])]
    says(x, "a4att=0")
    assert is_tone(heard(x)[FX + 1], LEVEL)
    says(x, "a4ch=1")                                             # that channel is the left one now
    assert is_tone(heard(x)[FX], LEVEL)


def test_both_go_through_master(x):
    """a FILTER on the master's first slot, closed: what the computer plays on MAIN and the other box on PRE gets duller, and what goes
    to a voice does not"""
    assert x.sim.until(lambda: x.lib.sc_md() != NONE14, 30_000)
    live.scale(x)
    x.lib.fc_select(live.SD)
    x.lib.fc_machine(live.SD, live.SLOTS[live.PLAITS])            # MASTER is among the pages with a machine of Sidecar's on a track
    x.sim.run(2500)
    x.tap("UP", "YES")
    x.sim.run(300)
    for _ in range(2):                                            # the last page but SONG, which is there only with a song
        if x.lib.sc_md_page() != 2:
            x.tap("LEFT")
            x.sim.run(800)
    assert x.lib.sc_md_page() == 2
    pc.lib().rt_test_loop_plays(0, 5000.0, LEVEL)
    says(x, "a4=on")
    x.sim.run(2500)

    def peak(c):
        return max(map(abs, heard(x)[c])) / pc.FULL
    assert abs(peak(0) - LEVEL) < 0.01
    x.lib.sc_enc(5, 1)
    x.sim.run(200)
    x.lib.sc_enc(0, -40)
    x.sim.run(2500)
    assert x.lib.sc_mst(0) != NONE14 and x.lib.sc_mst(2)
    assert 0 < peak(0) < 0.6 * LEVEL
    pc.lib().rt_test_loop_plays(4, 5000.0, LEVEL)                 # straight into BD
    x.sim.run(500)
    assert abs(peak(4) - LEVEL) < 0.01


def test_audio_in_has_the_fx_return_as_library_says(x):
    """sendfx.c's switch and Library's choice (services/library/fxin.h)"""
    assert x.lib.sc_ob_resting() == 1
    says(x, "fxin=1")
    assert x.lib.sc_ob_resting() == 0
    says(x, "fxin=0")
    assert x.lib.sc_ob_resting() == 1
    says(x, "fxin=1")
    x.lib.fc_port(0)
    assert x.sim.until(lambda: x.lib.sc_ob_resting() == 1, 10_000)    # the session's end switches it off
    x.lib.fc_port(1)
    assert x.sim.until(lambda: x.lib.sc_ob_resting() == 0, 90_000)    # and Library says it again
