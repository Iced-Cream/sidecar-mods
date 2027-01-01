# SPDX-License-Identifier: GPL-3.0-or-later
"""Modulation's side of the client mod (box/modulation.c): its request, the two note routes for MIDI learn, its LFO and MORPH
pages with their shortcuts, LEDs and font, the selected track and the QUICK PERF knob. Modulation's part is played by the test. Flashed
and on the +Drive."""
import pytest

from test_client import CODEC, MOD_REQ, NONE14, on, w  # noqa: F401
from test_pages import GRID, ON_TOP, OUT, STACK, STOCK, pi, tap
from test_play import p as play_answers  # noqa: F401
from test_play import told, tracks
from test_recorder import want as library_wants
from test_users import lib

BOX, ANY, ALL = 0x7D, 0x7E, 0x7F


def routes(w, since=0):  # noqa: F811
    return [(m.route, m.src, m.chan, m.inst) for m in w.box.of("NOTE_ROUTE", since) if m.route in (1, 2)]


def test_modulation_is_asked_for_and_gets_the_controllers(w):  # noqa: F811
    assert w.sim.until(lambda: w.lib.sc_md() != NONE14, 20_000)
    w.sim.run(200)
    ask = [m for m in w.box.of("REQUEST") if m.req == MOD_REQ][-1]
    assert ask.rank == 3                                          # shed after Play (4)
    inst = w.lib.sc_md()
    assert routes(w) == [(1, BOX, ALL, inst), (2, ANY, ALL, inst)]   # once each, and none for the computer
    mark = len(w.box.sent)
    w.sim.run(3000)
    assert not routes(w, mark)


def test_the_routes_are_made_again_after_a_replay(w):  # noqa: F811
    assert w.sim.until(lambda: w.lib.sc_md() != NONE14, 20_000)
    w.sim.run(200)
    mark = len(w.box.sent)
    w.pi.restart()
    assert w.sim.until(lambda: len(routes(w, mark)) == 2, 30_000)
    assert {r[1:3] for r in routes(w, mark)} == {(BOX, ALL), (ANY, ALL)}
    assert {r[3] for r in routes(w, mark)} == {w.lib.sc_md()}


# --- the pages -----------------------------------------------------------------------------------------------------------

SHORTCUT = {"LFO": 33, "T14": 14, "FX": 35}                     # INSERT; MASTER, 36, is the MENU's alone


def to_modulation(w, head, since=0):  # noqa: F811
    got = [bytes(m.data) for m in w.box.sent[since:] if m.name == "MSG" and m.inst == w.lib.sc_md()]
    return [list(b[len(head):]) for b in got if b[:len(head)] == head]


def says(w, *b):  # noqa: F811
    pi(w, "MSG", owner=w.lib.sc_place(), inst=w.lib.sc_md(), data=bytes(b))
    w.sim.run(100)


def want(w, on=1, inst=None):  # noqa: F811
    pi(w, "PAGE_WANT", owner=w.lib.sc_place(), inst=w.lib.sc_md() if inst is None else inst, open=on)
    w.sim.run(100)


@pytest.fixture
def m(w):  # noqa: F811
    """Modulation is there and the splash is over"""
    assert w.sim.until(lambda: w.lib.sc_md() != NONE14, 20_000)
    w.sim.run(4000)
    return w


@pytest.mark.parametrize("key", SHORTCUT)
def test_up_and_a_key_ask_for_a_page_open_or_not(m, key):
    mark = len(m.box.sent)
    assert tap(m, "UP", key) == [STOCK, STACK]
    want(m)
    assert m.lib.sc_md_page() == ON_TOP
    top = [x for x in m.box.sent if x.name == "PAGE_TOP"][-1]
    assert (top.inst, top.page) == (m.lib.sc_md(), 0x7F)
    assert tap(m, "UP", key)[1] == STACK
    assert to_modulation(m, b"PO", mark) == [[SHORTCUT[key]]] * 2
    want(m, 0, inst=m.lib.sc_md() + 1)                            # another instance's word
    assert m.lib.sc_md_page() == ON_TOP
    want(m, 0)
    assert m.lib.sc_md_page() == OUT
    assert tap(m, key) == [STOCK]


def test_the_page_goes_when_the_link_does(m):
    want(m)
    m.lib.fc_port(0)
    m.sim.run(300)
    assert m.lib.sc_md_page() == OUT


def test_its_leds_show_with_the_page_alone(m):
    shown = lambda: sorted(c for c in (m.lib.sc_led(k) for k in range(128) if k != 100) if c != -1)   # noqa: E731  (100: TRK's, test_up_map.py)
    says(m, 0x34, 1, 1, *range(40, 56))
    assert not shown()
    want(m)
    assert shown() == [*range(40, 56)]
    says(m, 0x34, 1, 0)
    assert not shown()


def test_librarys_menu_opens_them_over_its_page(m):
    library_wants(m)
    for code in (*SHORTCUT.values(), 36):
        mark = len(m.box.sent)
        lib(m, *b"PO", code)
        m.sim.run(100)
        assert to_modulation(m, b"PO", mark) == [[code]]
        want(m)
        assert m.lib.sc_md_page() == ON_TOP
        want(m, 0)
        assert m.lib.sc_md_page() == OUT and m.lib.sc_rec_page() == ON_TOP


def test_seq_mode_leaves_the_shortcuts_alone(play_answers):  # noqa: F811
    w = play_answers  # noqa: F811
    tracks(w, 1 << 3)
    w.lib.fc_select(3)
    w.sim.run(4000)
    w.lib.sc_mode(GRID, 1)
    w.sim.run(400)
    for key, code in SHORTCUT.items():
        mark = len(w.box.sent)
        assert tap(w, "UP", key) == [STOCK, STACK]
        assert to_modulation(w, b"PO", mark) == [[code]] and not told(w, mark, 0x31)


def test_it_hears_the_track_and_the_font_once_and_again_after_a_replay(m):
    font = lambda since=0: b"".join(bytes(x[1:2]) for x in to_modulation(m, b"\x63", since))   # noqa: E731
    assert font() == bytes(range(0x20, 0x60, 4)) and len(to_modulation(m, b"LK")) == 1
    for t in (5, 12):                                             # 12: the FX track
        m.lib.fc_select(t)
        m.sim.run(200)
        assert to_modulation(m, b"LK")[-1] == [t]
    n = len(m.box.sent)
    m.sim.run(2000)
    assert not to_modulation(m, b"LK", n)
    m.pi.restart()
    m.sim.run(20_000)
    assert to_modulation(m, b"LK", n) == [[12]] and font(n) == bytes(range(0x20, 0x60, 4))


# --- the QUICK PERF knob ---------------------------------------------------------------------------------------------------

def test_the_knob_is_told_when_it_moves_and_the_last_position_never_left_out(m):
    knob = lambda since=0: to_modulation(m, b"MQ", since)         # noqa: E731
    m.lib.sc_qp(0, 0, 0, 30)
    assert knob() and [k for k in knob() if k != [0, 0]] == []    # it has not moved since the Rytm booted
    n = len(m.box.sent)
    m.lib.sc_qp(0, 0, 0, 100)
    assert knob(n) == []
    m.lib.sc_qp(0, 9, 0, 30)                                      # sent, and at 0
    assert knob(n) == [[0, 2]]
    n = len(m.box.sent)
    for pos in range(1, 201):                                     # a position a block: one report in 12
        m.lib.sc_qp(pos, 9, 0, 1)
    m.lib.sc_qp(200, 9, 0, 12)
    got = knob(n)
    assert got[-1] == [200, 2] and 200 // 12 <= len(got) <= 200 // 12 + 2
    n = len(m.box.sent)
    m.lib.sc_qp(255, 9, 1, 12)                                    # FUNC + QPER
    m.lib.sc_qp(255, 9, 0, 12)
    assert knob(n) == [[255, 6], [255, 2]]


def test_the_knob_is_told_again_after_a_replay(m):
    m.lib.sc_qp(77, 1, 0, 30)
    n = len(m.box.sent)
    m.pi.restart()
    m.sim.run(20_000)
    m.lib.sc_qp(77, 1, 0, 30)
    told = to_modulation(m, b"MQ", n)
    assert told and [k for k in told if k != [77, 2]] == []


# --- the trigs of the Rytm's own machines, for the send FX's LFOs ----------------------------------------------------------------

def test_the_rytms_trigs_are_told_while_they_are_wanted(m):
    notes = lambda since=0: to_modulation(m, b"N", since)         # noqa: E731
    m.lib.sc_md_trig(1 << 0)
    assert not notes()                                            # nobody asked
    says(m, ord("N"), 1, 0)
    m.lib.sc_md_trig(1 << 0)
    m.lib.sc_md_trig(1 << 11)
    assert notes() == [[0, 100, 1, 0], [0, 100, 0, 8]]                 # the tracks, a bit each
    on(m, 3, 0)                                                   # PLAITS on LT: the runtime tells of its trigs
    m.lib.sc_md_trig(1 << 3)
    assert len(notes()) == 2
    says(m, ord("N"), 0, 0)
    m.lib.sc_md_trig(1 << 0)
    assert len(notes()) == 2
    says(m, ord("N"), 1, 0)
    m.lib.sc_md_trig(0xFFF)                                       # all in one block: one note
    assert len(notes()) == 3 and notes()[-1] == [0, 100, 0xF7, 0x0F]
