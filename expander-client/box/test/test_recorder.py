# SPDX-License-Identifier: GPL-3.0-or-later
"""The recorder of the client mod (box/recorder.c): RECORDER's request, what is routed into it and out of it, what Library is
told, and the REC page with its shortcut, LEDs and font. Library's part is played by the test. Flashed and on the +Drive."""
import pytest

from test_client import GAIN_UNITY, KEYS, NONE14, REC_REQ, REC_ROUTE, SPARE_REQ, on, w  # noqa: F401
from test_pages import GRID, ON_TOP, OUT, STACK, STOCK, pi, tap
from test_play import told, tracks
from test_play import p as play_answers  # noqa: F401
from test_sendfx import CHORUS, play
from test_trackout import DRY_GAIN, POST, PRE, TRK, UNIT, put
from test_trackout import OUT as OUT_FIELD
from test_users import lib, note, pattern, plays, ui_follows  # noqa: F401

T_ROUTE, FX_ROUTE, PAIR_ROUTE, OUT_ROUTE, AUTO_ROUTE = 12, 36, 44, 48, 50   # from REC_ROUTE
VOICE_L, FX, PAIRS, VOICE_R = 12, 20, 24, 28
VOICE = [0, 2, 7, 1, 3, 5, 4, 6]                             # upstream's number of the Rytm's voices BD SD RS/CP BT LT MT/HT CH/OH CY/CB


def routes(w):  # noqa: F811
    return {r[1] - REC_ROUTE: v for r, v in w.port.sess.routes.items() if r[0] == 0 and r[1] >= REC_ROUTE}


def to_library(w, head, since=0):  # noqa: F811
    got = [bytes(m.data) for m in w.box.sent[since:] if m.name == "MSG" and m.inst == w.lib.sc_library()]
    return [list(b[len(head):]) for b in got if b[:len(head)] == head]


def want(w, on=1, inst=None):  # noqa: F811
    pi(w, "PAGE_WANT", owner=w.lib.sc_place(), inst=w.lib.sc_library() if inst is None else inst, open=on)
    w.sim.run(100)


def leds(w, *colours):  # noqa: F811
    lib(w, 0x34, 1, 1, *colours) if colours else lib(w, 0x34, 1, 0)


@pytest.fixture
def r(w):  # noqa: F811
    """the splash is over"""
    w.sim.run(4000)
    return w


# --- the service and its routes ------------------------------------------------------------------------------------------

def test_the_recorder_is_asked_for_once_from_the_start(w):  # noqa: F811
    req = [m for m in w.box.of("REQUEST") if m.req == REC_REQ]
    assert len(req) == 1 and (req[0].rank, req[0].parts, req[0].least) == (6, 1, [1])
    assert w.port.sess.item_by_label("RECORDER").loaded and w.lib.sc_rec() != NONE14


def test_the_boxs_channels_go_in_and_a_take_comes_out_on_main(w):  # noqa: F811
    rec = w.lib.sc_rec()
    want_ = {k: ((0, k, 0), (1, rec, k), GAIN_UNITY) for k in range(12)}
    want_ |= {OUT_ROUTE + k: ((1, rec, k), (0, k, 0), GAIN_UNITY) for k in range(2)}
    assert {k: v[:3] for k, v in routes(w).items() if not PAIR_ROUTE <= k < OUT_ROUTE} == want_


@pytest.mark.parametrize("track", range(12))
def test_a_voice_goes_in_by_upstreams_number_and_in_stereo_off_its_track(w, track):  # noqa: F811
    on(w, track, 0)
    group, rec, voice = w.lib.sc_req(track, 1), w.lib.sc_rec(), VOICE[UNIT[track]]
    left = ((1, group, 0), (1, rec, VOICE_L + voice), DRY_GAIN)
    right = ((1, group, 1), (1, rec, VOICE_R + voice), DRY_GAIN)
    of = lambda: {k: v[:3] for k, v in routes(w).items() if T_ROUTE <= k < FX_ROUTE}
    assert of() == {T_ROUTE + 2 * track: left}
    bits = [1 << voice & 0x7F, voice == 7]
    for out in (PRE, POST):
        mark = len(w.box.sent)
        put(w, OUT_FIELD, UNIT[track], out)
        assert of() == {T_ROUTE + 2 * track: left, T_ROUTE + 2 * track + 1: right}
        assert to_library(w, b"RV", mark) == ([[*bits, 0]] if out == PRE else [])
    put(w, OUT_FIELD, UNIT[track], TRK)
    assert of() == {T_ROUTE + 2 * track: left} and to_library(w, b"RV")[-1] == [0, 0, 0]
    w.lib.fc_machine(track, 1)                                            # a stock machine: the core keeps the group, silent
    w.sim.run(1000)
    assert w.lib.sc_req(track, 1) == group and of() == {T_ROUTE + 2 * track: left}


def test_a_silent_user_slot_is_not_recorded(plays):  # noqa: F811
    w = plays
    of = lambda: {k for k in routes(w) if T_ROUTE <= k < FX_ROUTE}
    assert of() == {T_ROUTE}
    pattern(w, 1, 36, 0)                                                  # the audio side is at an empty slot, then the UI too
    note(w, 1, 36)
    ui_follows(w, 1, 36, 0)
    assert note(w, 1, 36, 62)[1] == [62] and not of()                     # the machine before plays on, shut
    pattern(w, 0, 35, 0x1234)
    w.sim.run(200)
    assert of() == {T_ROUTE}                                              # before the UI is there


def test_the_pairs_and_the_send_fx_go_in(w):  # noqa: F811
    on(w, 0, 0)
    put(w, OUT_FIELD, 0, PRE)
    ret, rec = w.lib.sc_ret_inst(), w.lib.sc_rec()
    assert ret != NONE14
    for k in range(4):
        assert routes(w)[PAIR_ROUTE + k][:3] == ((1, ret, k), (1, rec, PAIRS + k), GAIN_UNITY)
    fx = [play(w, s, CHORUS) for s in range(2)]
    for s in range(2):
        for k in range(4):                                                # PRE L R and POST L R on the slot's two inputs
            assert routes(w)[FX_ROUTE + 4 * s + k][:3] == ((1, fx[s], k), (1, rec, FX + 2 * s + (k & 1)), GAIN_UNITY)


def test_everything_comes_back_with_a_new_runtime(w):  # noqa: F811
    on(w, 3, 1)
    before = set(routes(w))
    mark = len(w.box.sent)
    w.pi.restart()
    w.sim.run(20_000)
    assert set(routes(w)) == before and routes(w)[0][1] == (1, w.lib.sc_rec(), 0)
    assert to_library(w, b"RV", mark)[-1] == [0, 0, 0] and len(to_library(w, b"\x63", mark)) >= 16


# --- the auto sampler's machine ---------------------------------------------------------------------------------------------

def test_the_auto_samplers_machine_is_there_while_library_wants_it(r):
    """'P' 'V': a machine nobody hears, into RECORDER alone. One that Library takes over with goes with the Library that asked."""
    asked = lambda: [m for m in r.box.of("REQUEST") if m.req == SPARE_REQ]  # noqa: E731
    gone = lambda: [m for m in r.box.of("RELEASE") if m.req == SPARE_REQ]  # noqa: E731
    auto = lambda: routes(r).get(AUTO_ROUTE)  # noqa: E731
    assert not asked() and auto() is None
    lib(r, *b"PV", 1)
    first = auto()
    assert len(asked()) == 1 and asked()[0].rank == 40 and first[1:3] == ((1, r.lib.sc_rec(), 36), GAIN_UNITY) and first[0][0] == 1
    lib(r, *b"PV", 1)
    assert len(asked()) == 1
    lib(r, *b"PV", 2)                                                     # the other machine, in its place
    assert len(asked()) == 2 and auto()[0] != first[0] and asked()[0].part != asked()[1].part
    lib(r, *b"PV", 0)
    assert len(gone()) == 1 and auto() is None
    lib(r, *b"PV", 1)
    assert auto()


# --- what Library is told ------------------------------------------------------------------------------------------------

def test_library_hears_the_voices_once_and_the_fonts_every_character(w):  # noqa: F811
    w.sim.run(3000)
    assert to_library(w, b"RV") == [[0, 0, 0]]
    assert [m[1] for m in to_library(w, b"\x63")] == list(range(0x20, 0x60, 4))


# --- the page ------------------------------------------------------------------------------------------------------------

def test_up_and_t7_ask_for_the_page_and_close_it(r):
    mark = len(r.box.sent)
    assert tap(r, "UP", "T7") == [STOCK, STACK]
    assert to_library(r, b"PO", mark) == [[7]] and r.lib.sc_rec_page() == OUT
    want(r)
    assert r.lib.sc_rec_page() == ON_TOP
    top = [m for m in r.box.sent if m.name == "PAGE_TOP"][-1]
    assert (top.inst, top.page) == (r.lib.sc_library(), 0x7F)
    bits, order = bytearray(16), list(KEYS)                               # the page takes UP and the trig keys
    for n in ("UP", "T7", "T1"):
        bits[order.index(n) >> 3] |= 1 << (order.index(n) & 7)
    pi(r, "PAGE_KEYS", inst=r.lib.sc_library(), encoders=127, mask=bytes(bits))
    r.sim.run(100)
    assert tap(r, "T1") == [STACK]
    assert tap(r, "UP", "T7") == [STACK, STACK]
    assert to_library(r, b"PO", mark) == [[7], [7]]                       # which page shows is Library's to know: it closes it
    want(r, 0)
    assert r.lib.sc_rec_page() == OUT
    assert tap(r, "T7") == [STOCK]


def test_only_library_opens_and_closes_it(r):
    want(r, inst=r.lib.sc_rec())
    assert r.lib.sc_rec_page() == OUT
    want(r)
    want(r, 0, inst=r.lib.sc_rec())
    assert r.lib.sc_rec_page() == ON_TOP and r.lib.sc_page_in() == OUT
    want(r, 0)
    assert r.lib.sc_rec_page() == OUT


def test_the_page_goes_when_the_link_does(r):
    want(r)
    r.lib.fc_port(0)
    r.sim.run(300)
    assert r.lib.sc_rec_page() == OUT


def test_its_leds_show_with_the_page_alone(r):
    colours = [40 + k for k in range(16)]
    shown = lambda: sorted(c for c in (r.lib.sc_led(k) for k in range(128) if k != 100) if c != -1)   # (100: TRK's, test_up_map.py)
    leds(r, *colours)
    assert shown() == []
    want(r)
    assert shown() == colours
    leds(r)
    assert shown() == []


def test_seq_mode_leaves_up_and_t7_alone_and_the_page_has_the_keys(play_answers):  # noqa: F811
    w = play_answers  # noqa: F811
    tracks(w, 1 << 3)
    w.lib.fc_select(3)
    w.sim.run(4000)
    w.lib.sc_mode(GRID, 1)
    w.sim.run(400)
    mark = len(w.box.sent)
    assert tap(w, "UP", "T7") == [STOCK, STACK]
    assert to_library(w, b"PO", mark) == [[7]] and not told(w, mark, 0x31)
    want(w)
    tap(w, "T1")
    assert not told(w, mark, 0x31)                                        # no step while it is open
