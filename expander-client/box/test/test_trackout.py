# SPDX-License-Identifier: GPL-3.0-or-later
"""Track OUT of the client mod (box/trackout.c): a track's TRACK OUT service, its routes for TRK, PRE and POST, the mute,
the values it is sent, the kit's fields, and the INSERT OUT page against 0.5.3's texts and steps. Against
expander-runtime's model runtime, flashed and on the +Drive."""
import ctypes

import pytest

from test_client import GAIN_UNITY, KEYS, NONE14, on, w  # noqa: F401

OUT, LEV, PAN, WID = range(4)
TRK, PRE, POST = range(3)
RET_PRE, RET_POST, RET_STEM = 0, 2, 4
OUT_ST = 16
DRY_GAIN = 2867                                                   # 0.35: the voice gain TRACK OUT would apply
UNIT = [0, 1, 2, 2, 3, 4, 5, 5, 6, 6, 7, 7]
A, B, C, D, E = range(5)


def put(w, field, voice, value):
    w.lib.sc_out_set(field, voice, value)
    w.sim.run(300)


def routes(w, t):
    """track t's routes on the model runtime: IN L, IN R, then its three outs; None where there is none"""
    have = {r[1]: v for r, v in w.port.sess.routes.items() if r[0] == 0}
    return [have.get(n) for n in (t, 66 + t, 30 + 3 * t, 31 + 3 * t, 32 + 3 * t)]


def ends(w, t):
    return [r and r[:2] for r in routes(w, t)]


def params(w, inst, since=0):
    return [(m.first, list(m.value)) for m in w.box.sent[since:] if m.name == "PARAM" and m.inst == inst]


def handles(w, t):
    return w.lib.sc_req(t, 1), w.lib.sc_trk(t, 0), w.lib.sc_ret_inst()


# --- the service and its routes ----------------------------------------------------------------------------------------

@pytest.mark.parametrize("track", [0, 3, 11])
def test_trk_runs_through_the_service_into_the_tracks_own_channel(w, track):
    on(w, track, 0)
    req = [m for m in w.box.of("REQUEST") if m.req == 18 + track][-1]
    assert (req.rank, req.parts, req.least) == (16 + track, 1, [1])          # with its voice, at its rank
    assert w.port.sess.item_by_label("TRACK OUT").loaded
    group, stage, _ = handles(w, track)
    assert NONE14 not in (group, stage)
    assert ends(w, track) == [((1, group, 0), (1, stage, 0)), ((1, group, 1), (1, stage, 1)),
                              ((1, stage, 0), (0, 4 + UNIT[track], 0)), None, None]
    assert params(w, stage)[-1] == (0, [100 << 7, 64 << 7, 64 << 7])


@pytest.mark.parametrize("out,port", [(PRE, RET_PRE), (POST, RET_POST)])
@pytest.mark.parametrize("track", [1, 6])
def test_pre_and_post_leave_by_box_return_with_the_feed(w, track, out, port):
    on(w, track, 5)
    put(w, OUT, UNIT[track], out)
    group, stage, ret = handles(w, track)
    assert ends(w, track) == [((1, group, 0), (1, stage, 0)), ((1, group, 1), (1, stage, 1)),
                              ((1, stage, 1), (1, ret, port)), ((1, stage, 2), (1, ret, port + 1)),
                              ((1, stage, 3), (1, ret, RET_STEM + UNIT[track]))]
    assert [r[2] for r in routes(w, track)] == [GAIN_UNITY] * 5
    put(w, OUT, UNIT[track], TRK)
    assert ends(w, track)[2:] == [((1, stage, 0), (0, 4 + UNIT[track], 0)), None, None]


def test_no_route_carries_the_insert_flag(w):
    on(w, 0, 0)
    for out in (TRK, PRE, POST):
        put(w, OUT, 0, out)
        assert not [m for m in w.box.of("ROUTE") if m.flags]
        assert all(w.lib.sc_route(n, 4) in (0, 1) for n in range(78))         # XL_RT_ON or off


def test_the_machine_renders_in_stereo_on_pre_and_post_only(w):
    on(w, 0, 0)
    member = w.lib.sc_req(0, 5)
    st = lambda: [v for first, v in params(w, member) if first == OUT_ST]
    assert st() == [[0]]
    put(w, OUT, 0, PRE)
    put(w, OUT, 0, POST)
    assert st() == [[0], [16383]]                                 # on from 8192 (services/common/svc.h)
    put(w, OUT, 0, TRK)
    assert st()[-1] == [0]
    put(w, OUT, 0, POST)
    on(w, 0, 4)                                                   # another machine: a new instance has to be told
    fresh = w.lib.sc_trk(0, 1)
    assert fresh != member and (OUT_ST, [16383]) in params(w, fresh)


def test_tracks_that_share_a_voice_share_its_settings(w):
    on(w, 6, 0)                                                   # MT and HT
    on(w, 7, 1)
    put(w, OUT, 5, POST)
    put(w, LEV, 5, 80)
    ret = w.lib.sc_ret_inst()
    for t in (6, 7):
        assert ends(w, t)[2] == ((1, w.lib.sc_trk(t, 0), 1), (1, ret, RET_POST))
        assert params(w, w.lib.sc_trk(t, 0))[-1] == (0, [80 << 7, 64 << 7, 64 << 7])


def test_values_are_sent_once_a_change(w):
    on(w, 0, 0)
    stage, mark = w.lib.sc_trk(0, 0), len(w.box.sent)
    w.sim.run(1000)
    assert params(w, stage, mark) == []
    put(w, PAN, 0, 0)
    put(w, WID, 0, 127)
    assert params(w, stage, mark) == [(0, [100 << 7, 0, 64 << 7]), (0, [100 << 7, 0, 127 << 7])]


def test_a_track_leaving_sidecars_machines_gives_its_service_back(w):
    on(w, 3, 0)
    put(w, OUT, UNIT[3], PRE)
    w.lib.fc_machine(3, 1)
    w.sim.run(1000)
    assert 21 in [m.req for m in w.box.of("RELEASE")]
    assert routes(w, 3) == [None] * 5
    on(w, 3, 0)                                                   # and back: PRE again, from the kit
    assert ends(w, 3)[2][1] == (1, w.lib.sc_ret_inst(), RET_PRE)
    assert (OUT_ST, [16383]) in params(w, w.lib.sc_trk(3, 1))


def test_a_shed_service_leaves_the_voice_on_its_track_at_the_voice_gain(w):
    on(w, 0, 0)
    put(w, OUT, 0, PRE)
    member = w.lib.sc_req(0, 5)
    w.pi.shed(1)                                                  # the newest of the highest rank: TRACK OUT
    w.sim.run(500)
    group = w.lib.sc_req(0, 1)
    assert w.lib.sc_trk(0, 0) == NONE14 and group != NONE14
    assert routes(w, 0) == [None, None, ((1, group, 0), (0, 4, 0), DRY_GAIN), None, None]
    assert params(w, member)[-1] == (OUT_ST, [0])
    w.lib.fc_mutes(1)
    w.sim.run(300)
    assert routes(w, 0)[2][2] == 0
    w.lib.fc_mutes(0)
    w.sim.run(300)
    assert routes(w, 0)[2][2] == DRY_GAIN


def test_a_rebooted_runtime_gets_the_routes_and_values_again(w):
    on(w, 0, 0)
    put(w, OUT, 0, POST)
    put(w, LEV, 0, 33)
    mark = len(w.box.sent)
    w.pi.restart()
    w.sim.run(20_000)
    group, stage, ret = handles(w, 0)
    assert ends(w, 0) == [((1, group, 0), (1, stage, 0)), ((1, group, 1), (1, stage, 1)),
                          ((1, stage, 1), (1, ret, RET_POST)), ((1, stage, 2), (1, ret, RET_POST + 1)),
                          ((1, stage, 3), (1, ret, RET_STEM))]
    assert params(w, stage, mark)[-1] == (0, [33 << 7, 64 << 7, 64 << 7])
    assert (OUT_ST, [16383]) in params(w, w.lib.sc_trk(0, 1), mark)


# --- mute (expander-core's xr_outs) -------------------------------------------------------------------------------------

def test_a_mute_takes_the_pair_and_the_feed(w):
    on(w, 0, 0)
    put(w, OUT, 0, PRE)
    w.lib.fc_mutes(1)
    w.sim.run(300)
    assert [r[2] for r in routes(w, 0)] == [GAIN_UNITY] * 2 + [0] * 3
    w.lib.fc_mutes(0)
    w.sim.run(300)
    assert [r[2] for r in routes(w, 0)] == [GAIN_UNITY] * 5


def test_an_out_changed_while_muted_stays_silent(w):
    on(w, 0, 0)
    w.lib.fc_mutes(1)
    w.sim.run(300)
    mark = len(w.box.sent)
    put(w, OUT, 0, POST)
    sent = [m for m in w.box.of("ROUTE", mark) if m.route in (30, 31, 32)]
    assert len(sent) == 3 and all(m.gain == 0 for m in sent)
    w.lib.fc_mutes(0)
    w.sim.run(300)
    assert [r[2] for r in routes(w, 0)] == [GAIN_UNITY] * 5


# --- the page ----------------------------------------------------------------------------------------------------------

def key(w, name, down):
    return w.lib.fc_key(KEYS[name], down)


@pytest.fixture
def page(w):
    """the page open on BD, past the splash the core shows as the session opens"""
    w.lib.fc_text_log.restype = ctypes.c_char_p
    assert w.sim.until(lambda: w.lib.xb_screen_state() == 0, 20_000)
    w.lib.fc_select(0)
    press_open(w)
    assert w.lib.sc_page_top()
    return w


def press_open(w):
    key(w, "UP", 1)
    key(w, "AMP", 1)
    key(w, "AMP", 0)
    key(w, "UP", 0)
    w.sim.run(100)


def texts(w):
    w.lib.fc_text_clear()
    buf = (ctypes.c_uint8 * 1024)()
    w.lib.fc_draw(buf, 0)
    return w.lib.fc_text_log().decode().split("|")[:-1]


def turn(w, knob, delta, wait=500):
    assert w.lib.fc_enc(knob, delta) == 1
    w.sim.run(wait)


def cells(t):
    return dict(zip(t[3:19:2], t[4:19:2]))


def test_up_and_amp_open_it_and_no_leaves(page):
    w = page
    t = texts(w)
    assert t[:3] == ["INSERT OUT", "BD", "THROUGH THE RYTM'S TRACK"]
    assert t[3:19] == ["OUT", "TRK", "LEV", "100", "PAN", "C", "WID", "64"] + ["-"] * 8
    assert t[19] == "A: TRK PRE POST  NO: BACK"
    key(w, "NO", 1)
    key(w, "NO", 0)
    w.sim.run(100)
    assert not w.lib.sc_page_top() and w.lib.xb_screen_state() == 0


def test_keys_that_open_a_stock_screen_do_nothing_under_it(page):
    """0.5.3's mask: stock would change its screen unseen, and a YES could answer it."""
    names = ["TRIG", "SRC", "SMPL", "FLTR", "AMP", "LFO", "FX", "LEFT", "RIGHT", "UP", "DOWN", "YES", "PAGE", "SONG", "CHAIN",
             "GLOBAL", "QPER", "SAMPLER"] + ["PUSH " + c for c in "ABCDEFGH"]
    for name in names:
        assert (name, key(page, name, 1), key(page, name, 0)) == (name, 1, 1)
        assert page.lib.sc_page_top(), name
    press_open(page)                                              # UP + AMP again: still there
    assert page.lib.sc_page_top()
    key(page, "NO", 1)
    key(page, "NO", 0)
    page.sim.run(100)
    assert not page.lib.sc_page_top()
    assert key(page, "AMP", 1) == 0                               # closed: stock's again
    key(page, "AMP", 0)


def test_pads_trigs_modes_and_transport_stay_stocks(page):
    for name in ("T1", "BD", "TRK", "MUTE", "CHRO", "SCNE", "PERF", "FUNC", "PLAY", "STOP", "RECORD", "PUSH LEVEL"):
        assert (name, key(page, name, 1), key(page, name, 0)) == (name, 0, 0)
    assert page.lib.sc_page_top()


def test_out_steps_as_a_list_and_moves_the_routes(page):
    w = page
    on(w, 0, 0)
    edits = w.lib.sc_edited()
    turn(w, A, 1)                                                 # after a rest a nudge steps at once
    assert w.lib.sc_out(OUT, 0) == PRE and w.lib.sc_edited() == edits + 1
    assert ends(w, 0)[2][1] == (1, w.lib.sc_ret_inst(), RET_PRE)
    t = texts(w)
    assert t[2] == "RYTM FLTR AMP DEL REV OFF" and t[-1] == "PRE: 2/3, MASTER FX ON"
    turn(w, A, 9)
    assert texts(w)[-1] == "POST: 0/1, NOTHING AFTER"
    turn(w, A, 9)
    assert w.lib.sc_out(OUT, 0) == POST and w.lib.sc_edited() == edits + 2   # it clamps, and that is no edit
    turn(w, A, -1, 20)
    turn(w, A, -2, 20)                                            # within a turn: six counts a step
    assert w.lib.sc_out(OUT, 0) == PRE


def test_lev_and_wid_move_a_count_a_step_and_func_by_eight(page):
    w = page
    for knob, f, at in ((B, LEV, 100), (D, WID, 64)):
        turn(w, knob, -3)
        assert w.lib.sc_out(f, 0) == at - 3
        key(w, "FUNC", 1)
        turn(w, knob, -2)
        key(w, "FUNC", 0)
        assert w.lib.sc_out(f, 0) == at - 19
        turn(w, knob, 127)
        turn(w, knob, 127)
        assert w.lib.sc_out(f, 0) == 127
        turn(w, knob, -127)
        assert w.lib.sc_out(f, 0) == 0
    assert texts(w)[-1] == "BD WID:0"


def test_pan_holds_on_its_centre(page):
    w = page
    turn(w, C, 3)                                                 # three counts into the detent
    assert w.lib.sc_out(PAN, 0) == 64
    turn(w, C, 2)                                                 # and out of it by the rest
    assert w.lib.sc_out(PAN, 0) == 66
    assert texts(w)[-1] == "BD PAN:R2" and cells(texts(w))["PAN"] == "R2"
    turn(w, C, -40)                                               # a turn across it stops there
    assert (w.lib.sc_out(PAN, 0), texts(w)[-1]) == (64, "BD PAN:C")
    key(w, "FUNC", 1)
    turn(w, C, -4)
    key(w, "FUNC", 0)
    assert (w.lib.sc_out(PAN, 0), texts(w)[-1]) == (32, "BD PAN:L32")


def test_a_turn_plays_at_once(page):
    w = page
    on(w, 0, 0)
    mark = len(w.box.sent)
    w.lib.fc_enc(B, -10)
    assert params(w, w.lib.sc_trk(0, 0), mark) == [(0, [90 << 7, 64 << 7, 64 << 7])]


def test_it_follows_the_selected_track_and_keeps_the_last_drum_on_the_fx_track(page):
    w = page
    turn(w, B, -1)
    w.lib.fc_select(9)                                            # OH: CH/OH's voice
    w.sim.run(100)
    t = texts(w)
    assert t[1] == "CH/OH" and cells(t)["LEV"] == "100" and t[-1].startswith("A: ")
    turn(w, B, -50)
    assert (w.lib.sc_out(LEV, 6), w.lib.sc_out(LEV, 0)) == (50, 99)
    w.lib.fc_select(12)
    w.sim.run(100)
    assert texts(w)[1] == "CH/OH"


def test_the_empty_knobs_do_nothing_and_stay_the_pages(page):
    edits = page.lib.sc_edited()
    for knob in range(E, 8):
        turn(page, knob, 5)
    assert page.lib.sc_edited() == edits
