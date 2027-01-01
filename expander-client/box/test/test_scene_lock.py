# SPDX-License-Identifier: GPL-3.0-or-later
"""MORPH's scenes locked from the Rytm's own pages (box/scene_lock.c): PAGE + T15 or T16 held, the knobs and T1 to T12 under it, what
stays stock's, the header's line and the LEDs. Modulation's part is played by the test. Flashed and on the +Drive."""
import ctypes

import pytest

from test_client import w  # noqa: F401
from test_modulation import m, says, to_modulation, want  # noqa: F401
from test_pages import MOD, STOCK, key
from test_pages import s as seq_mode  # noqa: F401
from test_pages import q  # noqa: F401
from test_play import p  # noqa: F401

BD_FRQ, STEP = 30, 256                                  # a sound word, and a step of a knob (8.8)
PLAITS, JUNO, WAVETABLE, MIDI, DSPS, SAMPLER = 44, 41, 46, 50, 45, 43      # slots
PRESS, REPEAT, RELEASE = 1, 9, 0x10


@pytest.fixture
def a(m):  # noqa: F811
    """scene A held on track 1, whose machine is stock's"""
    m.lib.sc_header.restype = ctypes.c_char_p
    m.lib.fc_select(0)
    m.lib.sc_set_machine(0, 0)
    m.sim.run(100)
    assert (key(m, "PAGE", 1), key(m, "T15", 1)) == (MOD, MOD)
    m.sim.run(60)
    m.mark = len(m.box.sent)
    return m


def said(w, kind, since=None):  # noqa: F811
    return to_modulation(w, b"M" + kind, getattr(w, "mark", 0) if since is None else since)


def header(w):  # noqa: F811
    w.lib.sc_header.restype = ctypes.c_char_p
    return w.lib.sc_header().decode()


def turn(w, word=BD_FRQ, value=100 << 8, delta=STEP, id_=None):  # noqa: F811
    took = w.lib.sc_page_turn(id_ or 100 + word, word, value, delta)
    w.sim.run(60)
    return took


# --- PAGE ------------------------------------------------------------------------------------------------------------------

def test_page_alone_is_stocks_when_it_is_let_go(m):  # noqa: F811
    n = m.lib.fc_stock_keys()
    assert key(m, "PAGE", 1) == MOD and m.lib.fc_stock_keys() == n
    m.sim.run(100)
    assert key(m, "PAGE", 0) == STOCK                             # its release goes on to stock, after
    assert m.lib.fc_stock_keys() == n + 1                         # the press
    assert not said(m, b"E")


def test_page_held_is_stocks_after_300_ms_and_still_starts_it(m):  # noqa: F811
    n = m.lib.fc_stock_keys()
    key(m, "PAGE", 1)
    m.sim.run(200)
    assert m.lib.fc_stock_keys() == n
    m.sim.run(200)
    assert m.lib.fc_stock_keys() == n + 1
    assert key(m, "T16", 1) == MOD
    assert m.lib.fc_stock_keys() == n + 2                         # let go for stock: its popup goes
    m.sim.run(60)
    assert said(m, b"E") == [[1, 1, 0]]
    assert key(m, "T16", 0) == MOD and key(m, "PAGE", 0) == MOD and m.lib.fc_stock_keys() == n + 2


def test_another_key_gets_page_before_it(m):  # noqa: F811
    n = m.lib.fc_stock_keys()
    key(m, "PAGE", 1)
    assert key(m, "T3", 1) == STOCK and m.lib.fc_stock_keys() == n + 1
    assert key(m, "T3", 0) == STOCK and key(m, "PAGE", 0) == STOCK
    assert m.lib.fc_stock_keys() == n + 1


def test_t15_alone_is_a_trig(m):  # noqa: F811
    assert key(m, "T15", 1) == STOCK and key(m, "T15", 0) == STOCK


@pytest.mark.parametrize("overlay,took", [(1, STOCK), (4, STOCK), (2, MOD)])
def test_a_menu_keeps_page_and_a_popup_does_not(m, overlay, took):  # noqa: F811
    m.lib.fc_overlay(overlay)
    assert key(m, "PAGE", 1) == took
    m.lib.fc_overlay(0)


def test_a_page_of_sidecars_and_seq_mode_keep_page(m):  # noqa: F811
    want(m)
    key(m, "PAGE", 1)
    key(m, "T15", 1)
    m.sim.run(60)
    assert not said(m, b"E")


def test_seq_mode_keeps_page(seq_mode):  # noqa: F811
    w = seq_mode  # noqa: F811
    key(w, "PAGE", 1)
    key(w, "T15", 1)
    w.sim.run(60)
    assert not to_modulation(w, b"ME")


# --- under the side ------------------------------------------------------------------------------------------------------------

def test_the_side_is_told_and_its_scene_picked(a):
    assert said(a, b"E", 0)[-1] == [1, 0, 0]
    assert key(a, "T4", 1) == MOD and key(a, "T4", 0) == MOD
    assert key(a, "T14", 1) == MOD and key(a, "T14", 0) == MOD      # nobody's
    a.sim.run(60)
    assert said(a, b"E") == [[2, 0, 3]]
    assert key(a, "T15", 0) == MOD
    a.sim.run(60)
    assert said(a, b"E") == [[2, 0, 3], [0, 0, 0]]
    assert turn(a) == 0                                           # stock's again
    assert key(a, "PAGE", 0) == MOD and key(a, "T15", 1) == STOCK


def test_page_let_go_first_leaves_the_side(a):
    assert key(a, "PAGE", 0) == MOD
    assert turn(a) == 1
    assert key(a, "T15", 0) == MOD
    a.sim.run(60)
    assert said(a, b"E") == [[0, 0, 0]]


def test_a_turn_is_told_and_not_stocks(a):
    assert turn(a) == 1
    assert said(a, b"T") == [[0, 0, BD_FRQ, 1, 0, 0, 100 >> 1]]   # 100.0 x 128
    turn(a, delta=-3 * STEP)
    assert said(a, b"T")[-1][3] == 256 - 3


def test_turns_in_a_tick_are_one_message_and_a_part_of_a_step_waits(a):
    for _ in range(5):
        a.lib.sc_page_turn(100 + BD_FRQ, BD_FRQ, 0, STEP // 2)
    a.sim.run(60)
    assert [x[3] for x in said(a, b"T")] == [2]
    turn(a, delta=STEP // 2)
    assert [x[3] for x in said(a, b"T")] == [2, 1]


def test_the_let_go_comes_after_the_last_turn(a):
    a.lib.sc_page_turn(100 + BD_FRQ, BD_FRQ, 0, STEP)
    key(a, "T15", 0)
    a.sim.run(60)
    kinds = [bytes(x.data)[1:2] for x in a.box.sent[a.mark:] if x.name == "MSG" and x.inst == a.lib.sc_md()
             and bytes(x.data)[:1] == b"M" and bytes(x.data)[1:2] in b"ET"]
    assert kinds == [b"T", b"E"]


@pytest.mark.parametrize("machine,word,p", [
    (0, 10, 10), (0, 1, 1), (PLAITS, 9, 0x80 + 7), (PLAITS, 10, 0x80), (PLAITS, 16, 0x86), (PLAITS, 30, 30), (DSPS, 20, 0x80 + 11),
    (JUNO, 11, 0x81), (WAVETABLE, 11, 0x81),
    (JUNO, 17, 17), (JUNO, 24, 24), (PLAITS, 17, 0x88), (PLAITS, 24, 0x8f), (WAVETABLE, 17, 0x88), (WAVETABLE, 21, 0), (0, 19, 19), (JUNO, 10, 0), (WAVETABLE, 10, 0), (DSPS, 19, 0), (SAMPLER, 19, 0), (SAMPLER, 9, 0), (MIDI, 9, 0x80 + 7), (MIDI, 10, 0x80), (MIDI, 12, 0x82), (MIDI, 16, 0x86),
    (MIDI, 17, 0x88), (MIDI, 24, 0x8f), (MIDI, 30, 30), (0, 4, 0), (0, 42, 0)])
def test_what_a_knob_is_there(a, machine, word, p):  # noqa: F811
    a.lib.sc_set_machine(0, machine)
    assert turn(a, word) == 1
    assert [x[2] for x in said(a, b"T")] == ([p] if p else [])
    assert header(a) == ("" if p else "NOT LOCKABLE")


def test_the_fx_track_the_trig_page_and_a_mods_own_knobs(a):
    a.lib.fc_select(12)
    turn(a, 20)
    assert said(a, b"T")[-1][1:3] == [12, 20]
    for id_, word in ((130, 29), (30, 12), (560, 12)):
        a.lib.sc_page_turn(100 + 20, 20, 0, 0)
        n = len(said(a, b"T"))
        assert turn(a, word, id_=id_) == 1 and header(a) == "NOT LOCKABLE" and len(said(a, b"T")) == n
    key(a, "T15", 0)
    assert turn(a, 12, id_=560) == 0                              # the mod's again


def test_a_push_takes_the_lock_out_and_stock_hears_nothing(a):
    assert [a.lib.sc_push(130, BD_FRQ, 4, f) for f in (PRESS, REPEAT, RELEASE)] == [1, 1, 1]
    a.sim.run(60)
    assert said(a, b"X") == [[0, 0, BD_FRQ]]
    a.lib.sc_push(130, BD_FRQ, 4, PRESS)
    key(a, "T15", 0)
    assert [a.lib.sc_push(130, BD_FRQ, 4, f) for f in (REPEAT, RELEASE, PRESS, REPEAT, RELEASE)] == [1, 1, 0, 0, 0]


# --- what it shows ---------------------------------------------------------------------------------------------------------------

def test_the_line_stays_a_second_and_asks_for_two_frames(a):
    n = a.lib.sc_frames_asked()
    says(a, 0x5A, 1, 8, 9, *b"A TUN 64>")
    assert header(a) == "A TUN 64>"
    a.sim.run(700)
    assert header(a) and a.lib.sc_frames_asked() == n + 1
    a.sim.run(400)
    assert not header(a) and a.lib.sc_frames_asked() == n + 2


def test_t15_and_t16_light_while_page_is_held(m):  # noqa: F811
    shown = lambda: sorted(c for c in (m.lib.sc_led(k) for k in range(128)) if c != -1)   # noqa: E731
    assert not shown()
    key(m, "PAGE", 1)
    assert shown() == [47, 60]
    key(m, "PAGE", 0)
    assert not shown()


def test_the_link_going_ends_it(a):
    a.lib.fc_port(0)
    a.sim.run(5000)
    assert turn(a) == 0
    assert key(a, "T15", 0) == MOD and key(a, "PAGE", 0) == MOD
