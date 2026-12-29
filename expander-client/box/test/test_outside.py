# SPDX-License-Identifier: GPL-3.0-or-later
"""The computer on USB-C and the Analog Four on the box (box/outside.c): which channels go where, that they go through MASTER while
there is one, what the mod tells Library of the port, and what Library sets. Against expander-runtime's model runtime, which refuses
a computer's channel without a device as the real one does. Library's and Modulation's parts are played by the test. Flashed and on
the +Drive."""
import pytest

from test_client import GAIN_UNITY, NONE14, on, w  # noqa: F401
from test_inserts import have, need
from test_master import M1, REQ, inst
from test_modulation import m, says, to_modulation  # noqa: F401
from test_recorder import to_library
from test_users import lib

UNKNOWN, NONE, THERE = range(3)
COMPUTER, A4 = 1, 2
MAIN, FX = 0, 2
HALF = 4106                                                       # 6 dB down


def base(w):  # noqa: F811
    return w.lib.sc_ext(1)


def a4(w):  # noqa: F811
    return [have(w).get(base(w) + k) for k in range(2)]


def rec(w):  # noqa: F811
    return [have(w).get(base(w) + 2 + k) for k in range(12)]


def play(w):  # noqa: F811
    return [have(w).get(base(w) + 14 + k) for k in range(12)]


def set_(w, on_, ch=0, gain=HALF):  # noqa: F811
    lib(w, *b"SR", on_, ch, gain & 127, gain >> 7)


def ports(w, since=0):  # noqa: F811
    return [x[0] for x in to_library(w, b"SR", since)]


def ends(rows):
    return [r and r[:3] for r in rows]


@pytest.fixture
def c(m):  # noqa: F811
    """the port shows the audio device"""
    m.pi.max_routes = 256                                         # the Expander's
    m.pi.computer = (12, 12)
    m.pi.restart()
    m.sim.run(25_000)
    assert m.lib.sc_ext(0) == THERE and m.lib.sc_md() != NONE14
    return m


REC = [((0, k, 0), (2, k, 0), GAIN_UNITY) for k in range(12)]
PLAY = [((2, k, 0), (0, k, 0), GAIN_UNITY) for k in range(12)]


# --- the computer ------------------------------------------------------------------------------------------------------------------

def test_without_a_device_one_route_is_refused_and_no_other_asked_for(m):  # noqa: F811
    assert ports(m)[-1] == NONE and m.lib.sc_ext(0) == NONE
    m.sim.run(5000)
    asked = [x.route for x in m.box.of("ROUTE") if base(m) <= x.route]
    assert asked == [base(m) + 2]
    assert rec(m) == play(m) == [None] * 12


def test_every_channel_goes_both_ways(c):
    assert ends(rec(c)) == REC and ends(play(c)) == PLAY
    assert ports(c)[-1] == THERE and a4(c) == [None, None]


def test_library_switches_what_it_plays_alone(c):
    set_(c, 0)
    assert play(c) == [None] * 12 and ends(rec(c)) == REC
    set_(c, COMPUTER)
    assert ends(play(c)) == PLAY


def test_the_port_is_said_once_and_to_a_new_library_again(c):
    mark = len(c.box.sent)
    c.sim.run(5000)
    assert ports(c, mark) == []
    c.pi.restart()
    c.sim.run(25_000)
    assert set(ports(c, mark)) == {THERE}
    assert ends(rec(c)) == REC and ends(play(c)) == PLAY


def test_a_device_that_is_gone_after_a_restart(c):
    c.pi.computer = (0, 0)
    c.pi.restart()
    c.sim.run(25_000)
    assert ports(c)[-1] == NONE and rec(c) == play(c) == [None] * 12


def test_main_and_main_fx_go_through_master(c):
    set_(c, COMPUTER | A4)
    need(c, [M1])
    x = inst(c)
    assert x != NONE14
    into = [(1, x, 0), (1, x, 1), (1, x, 2), (1, x, 3)]
    assert ends(play(c)) == [((2, k, 0), into[k], GAIN_UNITY) for k in range(4)] + PLAY[4:]
    assert ends(a4(c)) == [((3, k, 0), into[2 + k], HALF) for k in range(2)]
    assert ends(rec(c)) == REC                                    # what the computer records is the Rytm's own
    need(c)
    c.sim.run(35_000)
    assert inst(c) == NONE14 and ends(play(c)) == PLAY
    assert ends(a4(c)) == [((3, k, 0), (0, FX + k, 0), HALF) for k in range(2)]


def test_master_is_released_only_once_these_play_straight_out(c):
    set_(c, COMPUTER | A4)
    need(c, [M1])
    need(c)
    mark = len(c.box.sent)
    c.sim.run(35_000)
    said = [(x.name, x.req if x.name == "RELEASE" else x.route) for x in c.box.sent[mark:] if x.name in ("RELEASE", "ROUTE") and x.owner == 0]
    before = said[:said.index(("RELEASE", REQ))]
    assert {("ROUTE", base(c) + k) for k in (0, 1, 14, 15, 16, 17)} <= set(before)


def test_sound_that_starts_while_master_is_dropped_goes_round_it(c):
    set_(c, 0)
    on(c, 0, 0)
    need(c, [M1])
    while c.lib.sc_mst(1) == 0:
        c.pi.shed(1)
        c.sim.run(300)
    set_(c, A4)
    c.sim.run(1000)
    assert ends(a4(c)) == [((3, k, 0), (0, FX + k, 0), HALF) for k in range(2)]


# --- the Analog Four ----------------------------------------------------------------------------------------------------------------

def test_no_other_boxs_sound_until_library_says_so(m):  # noqa: F811
    assert a4(m) == [None, None]
    set_(m, COMPUTER | A4)                                        # needs no device on USB-C
    assert ends(a4(m)) == [((3, k, 0), (0, FX + k, 0), HALF) for k in range(2)]
    set_(m, COMPUTER)
    assert a4(m) == [None, None]


def test_another_pair_and_another_level(m):  # noqa: F811
    set_(m, A4)
    set_(m, A4, 4, 1000)
    assert ends(a4(m)) == [((3, 4 + k, 0), (0, FX + k, 0), 1000) for k in range(2)]
    mark = len(m.box.sent)
    set_(m, A4, 4, 1000)                                          # the same again: nothing to say
    assert not [x for x in m.box.of("ROUTE", mark) if x.route >= base(m)]
    set_(m, A4, 4, GAIN_UNITY)
    assert [r[2] for r in a4(m)] == [GAIN_UNITY] * 2


def test_the_setting_outlasts_a_restart_of_the_pi(m):  # noqa: F811
    set_(m, A4)
    m.pi.restart()
    m.sim.run(25_000)
    assert ends(a4(m)) == [((3, k, 0), (0, FX + k, 0), HALF) for k in range(2)]


def test_these_routes_are_the_last_so_a_full_runtime_refuses_them_first(m):  # noqa: F811
    assert base(m) + 26 == m.lib.sc_ext(2)
