# SPDX-License-Identifier: GPL-3.0-or-later
"""Play's pages on the Rytm (box/play_pages.c): the shortcuts, the page Play asks for, SEQ mode's keys and turns, the copy,
paste and clear of held steps, the LEDs, the font and SONG's note route. The service's part is played by the test. Flashed
and on the +Drive."""
import pytest

from test_client import CODEC, KEYS, w  # noqa: F401
from test_play import GRID, STEP, p, tell, told, tracks  # noqa: F401

KEY, TURN, SEQ, PAGE = 0x31, 0x32, 0x30, 0x49
STOCK, MOD, STACK = 0, 1, 2                             # who took a key
OUT, ON_TOP = 0, 2
STOCKS = 127


@pytest.fixture
def q(p):  # noqa: F811
    """Play sequences track 3, which is selected, and the splash is over"""
    tracks(p, 1 << 3)
    p.lib.fc_select(3)
    p.sim.run(4000)
    return p


@pytest.fixture
def s(q):
    """SEQ mode, the page closed"""
    q.lib.sc_mode(GRID, 1)
    q.sim.run(400)
    return q


def key(w, name, down):  # noqa: F811
    return w.lib.sc_key(KEYS[name], down)


def tap(w, *names):  # noqa: F811
    """the names held one after the other and let go in reverse: who took each press"""
    took = [key(w, n, 1) for n in names]
    assert [key(w, n, 0) for n in reversed(names)] == took[::-1]          # a release goes where its press went
    w.sim.run(50)
    return took


def keys(w, since):  # noqa: F811
    names = {v: k for k, v in KEYS.items()}
    return [(names[b[0] << 7 | b[1]], b[2]) for b in told(w, since, KEY)]


def pi(w, name, **f):  # noqa: F811
    w.link.send("pi", CODEC.encode("pi", name, **f))
    w.port.tx += 1


def want(w, on=1, inst=None):  # noqa: F811
    pi(w, "PAGE_WANT", owner=w.lib.sc_place(), inst=w.lib.sc_play(1) if inst is None else inst, open=on)
    w.sim.run(100)


def mask(w, *names):  # noqa: F811
    bits, order = bytearray(16), list(KEYS)
    for n in names:
        bits[order.index(n) >> 3] |= 1 << (order.index(n) & 7)
    pi(w, "PAGE_KEYS", inst=w.lib.sc_play(1), encoders=127, mask=bytes(bits))
    w.sim.run(100)


# --- the page and its shortcuts ------------------------------------------------------------------------------------------

def test_up_with_trig_t6_right_and_fltr_ask_for_the_pages(q):
    mark = len(q.box.sent)
    assert tap(q, "UP", "TRIG") == [STOCK, STACK]
    assert tap(q, "UP", "T6") == [STOCK, STACK]
    assert tap(q, "UP", "RIGHT") == [STOCK, MOD]
    assert tap(q, "UP", "FLTR") == [STOCK, STACK]
    assert told(q, mark, SEQ) == [[0x13]] and told(q, mark, PAGE) == [[1, 6], [1, 16], [1, 38]]
    assert not keys(q, mark)
    assert tap(q, "RIGHT") == tap(q, "T6") == tap(q, "TRIG") == tap(q, "FLTR") == [STOCK]


def test_up_and_right_stay_the_rytms_in_a_menu_and_under_a_held_trig(q):
    mark = len(q.box.sent)
    q.lib.fc_overlay(1)
    assert tap(q, "UP", "RIGHT") == [STOCK, STOCK]
    q.lib.fc_overlay(0)
    assert tap(q, "T3", "UP", "RIGHT") == [STOCK] * 3
    assert tap(q, "FUNC", "UP", "RIGHT") == [STOCK] * 3
    assert not told(q, mark, PAGE)


def test_up_and_fltr_again_goes_to_arp_and_does_not_leave(q):
    tap(q, "UP", "FLTR")
    want(q)
    mark = len(q.box.sent)
    tap(q, "UP", "FLTR")
    q.sim.run(100)
    assert q.lib.sc_page_in() == ON_TOP and told(q, mark, PAGE) == [[1, 38]]


def test_the_track_menus_row_asks_for_the_tracks_poly_config(q):
    mark = len(q.box.sent)
    assert q.lib.sc_track_menu() == b"closed"
    q.sim.run(50)
    assert told(q, mark, SEQ) == [[0x23]]
    want(q)
    q.lib.fc_select(5)
    assert q.lib.sc_track_menu() == b"closed"                             # with a page of Play's open: it goes there
    q.sim.run(50)
    assert told(q, mark, SEQ) == [[0x23], [0x25]] and q.lib.sc_page_in() == ON_TOP


def test_the_track_menus_row_says_why_not(q):
    mark = len(q.box.sent)
    q.lib.fc_select(12)
    assert q.lib.sc_track_menu() == b"SOUND TRACKS ONLY"
    q.lib.fc_select(3)
    q.lib.fc_port(0)
    q.sim.run(300)
    assert q.lib.sc_track_menu() == b"NO SIDECAR"
    assert not told(q, mark, SEQ)


def test_play_opens_and_closes_its_page(q):
    assert q.lib.sc_page_in() == OUT
    want(q)
    assert q.lib.sc_page_in() == ON_TOP
    top = [m for m in q.box.sent if m.name == "PAGE_TOP"][-1]
    assert (top.inst, top.page) == (q.lib.sc_play(1), 0x7F)
    want(q, 0, inst=q.lib.sc_play(1) + 1)                                 # another instance's word
    assert q.lib.sc_page_in() == ON_TOP
    want(q, 0)
    assert q.lib.sc_page_in() == OUT


def test_up_and_trig_again_leaves_the_seq_page_it_opened(q):
    tap(q, "UP", "TRIG")
    want(q)
    mark = len(q.box.sent)
    tap(q, "UP", "TRIG")
    q.sim.run(100)
    assert q.lib.sc_page_in() == OUT and not told(q, mark, SEQ)
    tap(q, "UP", "T6")
    want(q)
    tap(q, "UP", "TRIG")                                                  # from SONG it goes to SEQ
    q.sim.run(100)
    assert q.lib.sc_page_in() == ON_TOP and told(q, mark, SEQ) == [[0x13]]


def test_up_and_right_with_the_page_open_are_the_pages(q):
    want(q)
    mask(q, "UP", "RIGHT")
    mark = len(q.box.sent)
    assert tap(q, "UP", "RIGHT") == [STACK, STACK]
    assert not told(q, mark, PAGE)
    assert [m.code for m in q.box.sent[mark:] if m.name == "PAGE_INPUT"] == [29, 28, 28, 29]


def test_the_page_goes_when_the_link_does(q):
    want(q)
    q.lib.fc_port(0)
    q.sim.run(300)
    assert q.lib.sc_page_in() == OUT


# --- SEQ mode ------------------------------------------------------------------------------------------------------------

def test_outside_seq_mode_the_keys_are_the_rytms(q):
    mark = len(q.box.sent)
    for n in ("T1", "TRIG", "FUNC", "SRC"):
        assert tap(q, n) == [STOCK]
    n = q.lib.fc_stock_keys()
    assert key(q, "PAGE", 1) == MOD and q.lib.fc_stock_keys() == n         # kept until it is let go (scene_lock.c),
    assert key(q, "PAGE", 0) == STOCK and q.lib.fc_stock_keys() > n        # then stock gets its press and its release
    assert q.lib.sc_enc(0, 1) == STOCK
    assert not keys(q, mark) and not told(q, mark, TURN)


def test_seq_mode_gives_play_the_steps_keys(s):
    mark = len(s.box.sent)
    assert tap(s, "T5") == tap(s, "PAGE") == tap(s, "TRIG") == [MOD]
    assert tap(s, "FUNC") == [STOCK]                                      # both have FUNC
    assert tap(s, "SRC") == tap(s, "YES") == tap(s, "RECORD") == tap(s, "PLAY") == [STOCK]
    assert keys(s, mark) == [(n, d) for n in ("T5", "PAGE", "TRIG", "FUNC") for d in (1, 0)]
    mark = len(s.box.sent)
    assert tap(s, "FUNC", "PAGE") == [STOCK, STOCK]                       # SCALE
    assert keys(s, mark) == [("FUNC", 1), ("FUNC", 0)]
    assert tap(s, "UP", "T3") == [STOCK, STACK]                           # the touchscreen's PAT, not a step
    assert keys(s, mark) == [("FUNC", 1), ("FUNC", 0)]


def test_a_held_step_takes_the_page_keys_and_the_knobs(s):
    mark = len(s.box.sent)
    assert key(s, "T2", 1) == MOD
    for n in ("SRC", "SMPL", "FLTR", "AMP", "LFO", "FX", "NO", "YES", "PUSH A", "PUSH H"):
        assert tap(s, n) == [MOD], n
    assert s.lib.sc_enc(0, 3) == s.lib.sc_enc(7, -2) == s.lib.sc_enc(1, 100) == MOD
    assert s.lib.sc_enc(8, 1) == STOCK                                    # LEVEL
    assert tap(s, "FUNC") == [STOCK]
    assert key(s, "T2", 0) == MOD
    s.sim.run(50)
    assert told(s, mark, TURN) == [[0, 67, 0], [7, 62, 0], [1, 127, 0], [1, 101, 0]]
    assert keys(s, mark)[0] == ("T2", 1) and keys(s, mark)[-1] == ("T2", 0)
    assert s.lib.sc_enc(0, 1) == STOCK


def test_a_key_let_go_after_seq_mode_still_ends_at_play(s):
    mark = len(s.box.sent)
    assert key(s, "T2", 1) == MOD
    s.lib.sc_mode(GRID, 0)
    s.sim.run(200)
    assert key(s, "T2", 0) == MOD
    assert keys(s, mark) == [("T2", 1), ("T2", 0)]
    assert tap(s, "T2") == [STOCK]


@pytest.mark.parametrize("page", [False, True])
def test_held_steps_and_the_page_are_copied_pasted_and_cleared(s, page):
    if page:
        want(s)
    mark = len(s.box.sent)
    held = 1 << 1 | 1 << 15
    for n in ("T2", "T16", "FUNC"):
        key(s, n, 1)
    assert [tap(s, n) for n in ("RECORD", "STOP", "PLAY")] == [[MOD]] * 3
    for n in ("FUNC", "T16", "T2"):
        key(s, n, 0)
    bits = [held & 127, held >> 7 & 127, held >> 14]
    assert told(s, mark, STEP, 10) == [[op, 0, 3, 1, 1, *bits] for op in (13, 14, 15)]
    mark = len(s.box.sent)
    assert tap(s, "T1", "UP", "RECORD") == [MOD] * 3                      # one-handed
    assert tap(s, "PAGE", "FUNC", "STOP") == [MOD, STOCK, MOD]            # the page of steps
    assert told(s, mark, STEP, 10) == [[13, 0, 3, 1, 1, 1, 0, 0], [10, 0, 3, 1, 1, 0, 0, 0]]
    mark = len(s.box.sent)
    assert tap(s, "FUNC", "RECORD") == tap(s, "UP", "RECORD") == [STOCK] * 2
    assert not told(s, mark, STEP, 10)


def test_with_the_page_open_the_trig_keys_wait_for_no_key_mask(s):
    want(s)
    mark = len(s.box.sent)
    assert tap(s, "T4") == [MOD] and keys(s, mark) == [("T4", 1), ("T4", 0)]
    assert key(s, "T4", 1) == MOD
    assert tap(s, "SRC") == [STOCK] and s.lib.sc_enc(0, 1) == STOCK       # the rest is as the page's mask says
    mask(s, "SRC")
    assert tap(s, "SRC") == [STACK] and s.lib.sc_enc(0, 1) == STACK
    key(s, "T4", 0)
    s.lib.fc_overlay(1)                                                   # SCALE is up, the page steps aside
    s.sim.run(100)
    assert tap(s, "T4") == [STOCK]


def test_keys_and_turns_wait_for_a_full_link_in_order(s):
    mark = len(s.box.sent)
    s.lib.fc_refuse(1)
    for d in (1, 0, 1):
        assert key(s, "T1", d) == MOD
    assert s.lib.sc_enc(0, 1) == s.lib.sc_enc(0, 2) == s.lib.sc_enc(0, -4) == MOD
    assert key(s, "T1", 0) == MOD
    assert not keys(s, mark)
    s.lib.fc_refuse(0)
    s.sim.run(200)
    assert keys(s, mark) == [("T1", 1), ("T1", 0)] * 2
    assert told(s, mark, TURN) == [[0, 63, 0]]                            # the turns that waited are one
    s.lib.fc_refuse(1)
    mark = len(s.box.sent)
    for _ in range(40):                                                   # no room: a press is dropped, never a release
        key(s, "T1", 1), key(s, "T1", 0)
    s.lib.fc_refuse(0)
    s.sim.run(200)
    got = [d for _, d in keys(s, mark)]
    assert got and got == [1, 0] * (len(got) // 2)


# --- the LEDs ------------------------------------------------------------------------------------------------------------

def test_the_leds_are_plays_in_seq_mode_and_the_rytms_after(s):
    assert s.lib.sc_led(0) == s.lib.sc_led(0x70) == -1
    tell(s, 0x34, 1, 1, *range(40, 56), run=100)
    tell(s, 0x2F, 1, 47, 43, 0, STOCKS, run=100)
    assert [s.lib.sc_led(k) for k in range(17)] == [*range(40, 56), -1]
    assert [s.lib.sc_led(0x70 + k) for k in range(4)] == [47, 43, 0, -1]
    tell(s, 0x34, 1, 0, run=100)
    assert s.lib.sc_led(0) == -1 and s.lib.sc_led(0x70) == 47
    tell(s, 0x34, 1, 1, *[9] * 16, run=100)
    s.lib.sc_mode(GRID, 0)
    s.sim.run(200)
    assert s.lib.sc_led(0) == s.lib.sc_led(0x70) == -1
    s.lib.sc_mode(GRID, 1)
    s.sim.run(200)
    assert s.lib.sc_led(0) == s.lib.sc_led(0x70) == -1                    # what it said before does not come back


# --- the font and the note route -----------------------------------------------------------------------------------------

def test_the_font_goes_once_after_play_answers(p):
    p.sim.run(3000)
    got = {}
    for b in told(p, 0, 0x63):
        c, gap, at = b[0], b[1], 2
        assert gap == 1                                                   # a text ends without its last gap
        while at < len(b):
            width, advance = b[at], b[at + 1]
            got[c] = (advance, b[at + 2:at + 2 + width])
            at, c = at + 2 + width, c + 1
    assert list(got) == list(range(0x20, 0x60))
    assert got[ord("A")] == (5, [(65 + k) & 31 for k in range(4)])
    assert got[ord("W")] == (10, [(87 + k) & 31 for k in range(7)])       # Play takes 7 columns
    assert len(told(p, 0, 0x63)) == 16


def test_the_rytms_own_midi_goes_to_play(p):
    r = p.box.of("NOTE_ROUTE")
    r = [m for m in r if m.owner == p.lib.sc_place() and m.route == 0]    # (1 and 2 are Modulation's)
    assert [(m.route, m.src, m.chan, m.inst) for m in r] == [(0, 125, 127, p.lib.sc_play(1))]
