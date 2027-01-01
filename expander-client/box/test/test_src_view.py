# SPDX-License-Identifier: GPL-3.0-or-later
"""The picture over the Rytm's SRC page from the box's side (box/src_view.c): which tracks and pages have one, what Library is told of
the values, and what takes the picture away. Library's part is played by the test. Flashed and on the +Drive."""
import ctypes

import pytest

from test_client import CODEC, SLOTS, on, w  # noqa: F401
from test_midi import MIDI
from test_recorder import r, to_library, want  # noqa: F401

PLAITS, JUNO, DAISYSP, FM, MD, GRANULAR, WAVETABLE, DSPS, SAMPLER, CHOP, MSAMP = 0, 1, 2, 3, 4, 8, 5, 6, 7, 10, 11                      # items.toml's order
U1, STOCKS = 35, 0x100                                  # a slot, and no machine of Sidecar's
CLOSED, WAITS, SHOWS = 0, 1, 2


def src(w, track, machine, page=1):  # noqa: F811
    w.lib.fc_select(track)
    w.lib.sc_set_machine(track, SLOTS[machine] if machine < 20 else machine)
    w.sim.run(1000)
    w.mark = len(w.box.sent)
    w.lib.sc_src(page, 0, -1)
    w.sim.run(100)


def put(w, track, p, value):  # noqa: F811
    """P(p + 1) as 8.8: P8 is sound index 9, P1..P7 are 10..16, P9..P16 17..24"""
    w.lib.core_param_set(track, 9 if p == 7 else 10 + p if p < 7 else 9 + p, value, 1)


def said(w):  # noqa: F811
    got, w.mark = to_library(w, b"PX", w.mark), len(w.box.sent)
    return got


def drawn(w):  # noqa: F811
    w.link.send("pi", CODEC.encode("pi", "DRAW", inst=w.lib.sc_library(), x=0, y=0, w=8, h=1, data=b"\xFF"))
    w.port.tx += 1
    w.sim.run(100)
    return w.lib.sc_picture()


def test_all_sixteen_at_first_and_then_what_changed(r):  # noqa: F811
    for p in range(16):
        put(r, 0, p, (p + 20) << 8 | 0x80)
    src(r, 0, GRANULAR)
    for p in range(16):
        put(r, 0, p, (p + 20) << 8 | 0x80)
    r.sim.run(100)
    said(r), r.lib.sc_src(0, 0, -1), r.sim.run(100)
    assert said(r) == [[0x7F, 0]] and r.lib.sc_picture() == CLOSED
    r.lib.sc_src(1, 0, -1), r.sim.run(100)
    assert said(r) == [[0, 0x38, 0, 16] + [b for p in range(16) for b in (p + 20, 0x40)]]
    r.sim.run(2000)
    assert said(r) == []
    put(r, 0, 2, 99 << 8), r.sim.run(100)
    assert said(r) == [[0, 0x38, 2, 1, 99, 0]]
    put(r, 0, 1, 5 << 8), put(r, 0, 4, 6 << 8), r.sim.run(100)
    assert said(r) == [[0, 0x38, 1, 4, 5, 0, 99, 0, 23, 0x40, 6, 0]]


def test_the_picture_waits_for_its_first_frame(r):  # noqa: F811
    src(r, 0, JUNO)
    top = [m for m in r.box.sent if m.name == "PAGE_TOP"][-1]
    assert (top.inst, top.page) == (r.lib.sc_library(), 0x7F)
    assert r.lib.sc_picture() == WAITS and drawn(r) == SHOWS


@pytest.mark.parametrize("machine", [DAISYSP, MD, U1, MIDI, STOCKS])
def test_the_rest_keep_stocks_page(r, machine):  # noqa: F811
    if machine == STOCKS:
        r.lib.fc_select(0), r.lib.sc_set_machine(0, 0), r.sim.run(500)
        r.mark = len(r.box.sent)
        r.lib.sc_src(1, 0, -1), r.sim.run(200)
    else:
        src(r, 0, machine)
    assert said(r) == [] and r.lib.sc_picture() == CLOSED


def test_another_track_or_machine_starts_over(r):  # noqa: F811
    on(r, 4, WAVETABLE), src(r, 0, JUNO)
    assert [m[:4] for m in said(r)] == [[0, 0x08, 0, 16]]
    r.lib.fc_select(4), r.sim.run(100)
    assert [m[:4] for m in said(r)] == [[4, 0x28, 0, 16]]
    r.lib.fc_select(12), r.sim.run(100)                      # the FX track
    assert said(r) == [[0x7F, 0]] and r.lib.sc_picture() == CLOSED


def test_a_page_of_librarys_takes_it_and_gives_it_back(r):  # noqa: F811
    src(r, 0, JUNO)
    assert drawn(r) == SHOWS
    said(r), want(r)
    assert said(r) == [[0x7F, 1]] and r.lib.sc_picture() == CLOSED
    put(r, 0, 1, 44 << 8), r.sim.run(200)
    assert said(r) == []
    want(r, 0), r.sim.run(100)
    assert [m[:4] for m in said(r)] == [[0, 0x08, 0, 16]] and r.lib.sc_picture() == WAITS


def test_a_bank_key_and_a_menu_show_stock(r):  # noqa: F811
    src(r, 0, JUNO)
    assert drawn(r) == SHOWS
    said(r), r.lib.sc_src(1, 1, -1), r.sim.run(100)
    assert r.lib.sc_picture() == WAITS
    r.lib.sc_src(1, 0, -1), r.sim.run(100)
    assert r.lib.sc_picture() == SHOWS
    r.lib.fc_overlay(1), r.sim.run(100)
    assert r.lib.sc_picture() == WAITS
    r.lib.fc_overlay(0), r.sim.run(100)
    assert r.lib.sc_picture() == SHOWS and said(r) == []


def test_a_held_steps_values_are_marked(r):  # noqa: F811
    src(r, 0, JUNO), said(r)
    r.lib.sc_src_shows(1, 77 << 8)                           # B, P2, as the step has it
    r.lib.sc_src(1, 0, 3), r.sim.run(100)
    got = said(r)
    assert [m[:4] for m in got] == [[0x40, 0x08, 0, 16]] and got[0][4 + 2 * 1] == 77
    r.lib.sc_src_shows(1, -1)
    r.lib.sc_src(1, 0, -1), r.sim.run(100)
    got = said(r)
    assert [m[:4] for m in got] == [[0, 0x08, 0, 16]] and got[0][4 + 2] != 77


@pytest.mark.parametrize("machine,order", [(JUNO, [0, 1, 2, 3, 4, 5, 6, 7]), (DSPS, [10, 1, 2, 3, 4, 5, 6, 7]),
                                           (SAMPLER, [10, 12, 13, 11, 8, 9, 14, 15])])
def test_the_pages_knobs_are_the_parameters_0_5_3_has_there(r, machine, order):  # noqa: F811
    src(r, 0, machine), said(r)
    for k in range(8):
        r.lib.sc_src_shows(k, (100 + k) << 8)
    r.lib.sc_src(1, 0, 0), r.sim.run(100)
    vals = said(r)[0][4::2]
    assert [vals[p] for p in order] == list(range(100, 108))


def test_a_library_that_starts_over_is_told_again(r):  # noqa: F811
    src(r, 0, JUNO), said(r)
    r.pi.restart()
    r.sim.run(20_000)
    assert [m[:4] for m in said(r) if len(m) > 2][-1:] == [[0, 0x08, 0, 16]] and r.lib.sc_picture() == WAITS


def test_a_scene_locks_line_shows_over_it(r):  # noqa: F811
    r.lib.sc_frame_line.restype = ctypes.c_char_p
    src(r, 0, JUNO)
    assert r.lib.sc_frame_line(b"FRQ > A 64") == b""          # core-ar2's own ev_draw has it on stock's screen
    assert drawn(r) == SHOWS and r.lib.sc_frame_line(b"FRQ > A 64") == b"FRQ > A 64"
