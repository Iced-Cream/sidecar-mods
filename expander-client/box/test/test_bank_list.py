# SPDX-License-Identifier: GPL-3.0-or-later
"""The list that knob A opens over the SRC page, from the box's side (box/bank_list.c): which keys and turns are its, what Library is
told, and where YES's row goes. Library's part is played by the test. Flashed and on the +Drive."""
import ctypes

import pytest


from test_client import w  # noqa: F401
from test_recorder import lib, r, to_library  # noqa: F401
from test_src_view import CHOP, DSPS, FM, GRANULAR, JUNO, MSAMP, PLAITS, SAMPLER, WAVETABLE, drawn, put, src  # noqa: F401

LEFT, RIGHT, UP, DOWN, YES, NO, SRC, FUNC, PLAY, TRK = 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x31, 0x80, 0x51, 0x83
OPEN, CLOSED, TURN, KEY = 0, 1, 2, 3
FLAG = {GRANULAR: 0x38, WAVETABLE: 0x28, MSAMP: 0x30, CHOP: 0x18, JUNO: 0x08, FM: 0x48, DSPS: 0x20, SAMPLER: 0x21}


def said(w):  # noqa: F811
    got, w.mark = to_library(w, b"PB", w.mark), len(w.box.sent)
    return got


def tap(w, code):  # noqa: F811
    a, b = w.lib.sc_key(code, 1), w.lib.sc_key(code, 0)
    w.sim.run(20)
    return a, b


@pytest.fixture
def g(r):  # noqa: F811
    """GRANULAR's page on track 1, with row B005, and the picture on it"""
    src(r, 0, GRANULAR), put(r, 0, 0, 5 << 8 | 1 << 5)
    assert drawn(r) == 2
    r.lib.sc_edit_locks.restype = ctypes.POINTER(ctypes.c_uint8)
    r.mark = len(r.box.sent)
    return r


def opened(w):  # noqa: F811
    assert w.lib.sc_enc(0, 1) == 1
    w.sim.run(20)
    got = said(w)
    assert [m[0] for m in got] == [OPEN]
    return got[0]


@pytest.mark.parametrize("machine", sorted(FLAG))
def test_the_first_turn_of_a_opens_it_and_the_next_move_it(r, machine):  # noqa: F811
    src(r, 2, machine)
    p = 10 if machine in (DSPS, SAMPLER) else 0
    put(r, 2, p, 9 << 8 | 3 << 5)
    assert r.lib.sc_enc(0, 1) == 0                           # no picture yet: stock's turn
    assert drawn(r) == 2
    r.mark = len(r.box.sent)
    assert opened(r) == [OPEN, 2, FLAG[machine], p, 9, 3 << 4, 0]
    assert r.lib.sc_enc(0, -3) == 1
    r.sim.run(20)
    assert said(r) == [[TURN, 0, 61, 0]]


@pytest.mark.parametrize("machine", [PLAITS])
def test_a_machine_whose_a_picks_no_row_has_none(r, machine):  # noqa: F811
    src(r, 0, machine)
    assert drawn(r) == 2 and r.lib.sc_enc(0, 1) == 0
    assert said(r) == []


def test_its_keys_are_librarys_and_repeat(g):
    opened(g)
    for code in (LEFT, RIGHT, UP, DOWN):
        assert tap(g, code) == (1, 1)
    assert said(g) == [[KEY, c, d] for c in (LEFT, RIGHT, UP, DOWN) for d in (1, 0)]
    g.lib.sc_key(DOWN, 1), g.lib.sc_key_again(DOWN), g.lib.sc_key_again(DOWN), g.lib.sc_key(DOWN, 0), g.sim.run(20)
    assert said(g) == [[KEY, DOWN, d] for d in (1, 1, 1, 0)]
    assert g.lib.sc_key(FUNC, 1) != 1 and tap(g, UP) == (1, 1)
    g.lib.sc_key(FUNC, 0)
    assert said(g) == [[KEY, UP, 2], [KEY, UP, 0]]


@pytest.mark.parametrize("code,yes", [(YES, 1), (NO, 0)])
def test_yes_and_no_close_it(g, code, yes):
    opened(g)
    assert tap(g, code) == (1, 1)                            # and the release is nobody's
    assert said(g) == [[CLOSED, yes]]
    assert tap(g, code)[0] != 1 and said(g) == []


def test_up_held_in_it_shows_no_map_of_the_shortcuts(g):
    opened(g)
    g.lib.sc_key(UP, 1), g.sim.run(1000), g.lib.sc_key(UP, 0), g.sim.run(100)
    assert to_library(g, b"PM", g.mark) == []


def test_another_knob_or_key_closes_it_and_is_the_rytms(g):
    opened(g)
    assert g.lib.sc_enc(2, 1) == 0
    g.sim.run(20)
    assert said(g) == [[CLOSED, 0]]
    opened(g)
    assert g.lib.sc_key(TRK, 1) != 1
    g.sim.run(20)
    assert said(g) == [[CLOSED, 0]]


def test_trigs_pads_func_and_the_transport_leave_it_open(g):
    opened(g)
    for code in (0, 15, 0x90, 0x9b, FUNC, PLAY):
        assert tap(g, code)[0] != 1
    assert said(g) == []


def test_the_page_gone_closes_it(g):
    opened(g)
    g.lib.sc_src(0, 0, -1), g.sim.run(100)
    assert said(g) == [[CLOSED, 0]]
    g.lib.sc_src(1, 0, -1), g.sim.run(100)
    assert drawn(g) == 2
    opened(g)
    g.lib.fc_select(3), g.sim.run(100)
    assert said(g) == [[CLOSED, 0]]


def test_the_files_take_yes_and_no_until_library_ends_them(g):
    opened(g)
    g.lib.sc_key(FUNC, 1), tap(g, YES), g.lib.sc_key(FUNC, 0)
    assert said(g) == [[KEY, YES, 2], [KEY, YES, 0]]
    lib(g, *b"PB", 0, 1)
    assert tap(g, YES) == (1, 1) and tap(g, NO) == (1, 1)
    assert g.lib.sc_enc(7, 2) == 1                           # H, how loud a file is heard
    g.sim.run(20)
    assert said(g) == [[KEY, YES, 1], [KEY, YES, 0], [KEY, NO, 1], [KEY, NO, 0], [TURN, 7, 66, 0]]
    g.sim.run(2000), lib(g, *b"PB", 0, 0)
    assert tap(g, YES) == (1, 1)
    assert said(g) == [[CLOSED, 1]]


def test_without_an_answer_yes_is_the_lists_again_after_a_second(g):
    opened(g)
    g.lib.sc_key(FUNC, 1), tap(g, YES), g.lib.sc_key(FUNC, 0), g.sim.run(1200), said(g)
    tap(g, NO)
    assert said(g) == [[CLOSED, 0]]


def test_func_and_yes_on_the_page_open_it_with_the_files(g):
    assert tap(g, YES)[0] != 1
    g.lib.sc_key(FUNC, 1)
    assert tap(g, YES) == (1, 1)
    g.lib.sc_key(FUNC, 0)
    assert said(g) == [[OPEN, 0, 0x38, 0, 5, 0x10, 1]]


def test_up_and_src_open_it_once_the_page_is_there(g):
    g.lib.sc_src(0, 0, -1), g.sim.run(200)
    g.lib.sc_key(UP, 1)
    assert g.lib.sc_key(SRC, 1) != 1                         # stock's: its page comes
    g.sim.run(100)
    assert said(g) == []
    g.lib.sc_src(1, 0, -1), g.sim.run(100), drawn(g)
    assert said(g) == [[OPEN, 0, 0x38, 0, 5, 0x10, 0]]
    g.lib.sc_key(SRC, 0), g.lib.sc_key(UP, 0), tap(g, NO), said(g)
    g.lib.sc_key(SRC, 1), g.lib.sc_key(SRC, 0), g.sim.run(200)
    assert said(g) == []                                     # SRC alone


def test_the_row_goes_to_the_kit(g):
    opened(g), tap(g, YES)
    lib(g, *b"PW", 0, 0, 2 << 4, 7, 1), g.sim.run(20)        # C007
    assert g.lib.core_param_word(0, 10) == 7 << 8 | 2 << 5


def test_or_onto_the_steps_that_were_held(g):
    was = g.lib.core_param_word(0, 10)
    g.lib.sc_edit_start(71, 0), g.lib.sc_hold(1 << 3 | 1 << 9, 0)
    opened(g), tap(g, YES), g.lib.sc_hold(0, 0)
    lib(g, *b"PW", 0, 0, 2 << 4, 7, 1), g.sim.run(20)
    x = g.lib.sc_edit_locks()
    assert g.lib.sc_edit(0) == 1 and g.lib.core_param_word(0, 10) == was
    assert [s for s in range(64) if not x[88 * s + 20] & 0x80] == [3, 9]
    assert (x[88 * 3 + 20], x[88 * 3 + 21], x[0x1600 + 10]) == (7, 2 << 5, 1)
    lib(g, *b"PW", 0, 0, 0, 8, 1), g.sim.run(20)             # once
    assert g.lib.core_param_word(0, 10) == 8 << 8


def test_no_room_for_the_lock_writes_nothing(g):
    was = g.lib.core_param_word(0, 10)
    g.lib.sc_edit_start(1, 0), g.lib.sc_hold(1, 0)
    opened(g), tap(g, YES), g.lib.sc_hold(0, 0)
    lib(g, *b"PW", 0, 0, 2 << 4, 7, 1), g.sim.run(20)
    assert g.lib.sc_edit(0) == 0 and g.lib.sc_edit(2) == 0 and g.lib.core_param_word(0, 10) == was


def test_tblb_has_it_over_the_smpl_page(r):  # noqa: F811
    src(r, 1, WAVETABLE)
    r.lib.sc_src(0, 0, -1), r.sim.run(100)
    put(r, 1, 12, 4 << 8 | 2 << 5)
    r.mark = len(r.box.sent)
    assert r.lib.sc_enc(4, 1) == 0                           # E of another page
    r.lib.sc_smpl(1)
    assert opened_by(r, 4) == [OPEN, 1, 0x28, 12, 4, 0x20, 0]
    r.sim.run(100)
    assert r.lib.sc_picture() == 1 and drawn(r) == 2
    assert r.lib.sc_enc(4, 1) == 1 and r.lib.sc_enc(0, 1) == 0
    r.sim.run(100)
    assert said(r) == [[TURN, 0, 65, 0], [CLOSED, 0]] and r.lib.sc_picture() == 0


def opened_by(w, knob):  # noqa: F811
    assert w.lib.sc_enc(knob, 1) == 1
    w.sim.run(20)
    return said(w)[0]


def test_a_list_that_is_never_drawn_goes_after_a_second(r):  # noqa: F811
    src(r, 1, WAVETABLE)
    r.lib.sc_src(0, 0, -1), r.lib.sc_smpl(1), r.sim.run(100)
    r.mark = len(r.box.sent)
    opened_by(r, 4), r.sim.run(1500)
    assert said(r) == [[CLOSED, 0]] and r.lib.sc_picture() == 0


def test_a_library_that_starts_over_has_no_list(g):
    opened(g)
    g.pi.restart(), g.sim.run(20_000)
    assert tap(g, NO)[0] != 1
