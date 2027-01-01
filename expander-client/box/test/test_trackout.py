# SPDX-License-Identifier: GPL-3.0-or-later
"""Track OUT of the client mod (box/trackout.c): a track's TRACK OUT service, its routes for TRK, PRE and POST, the mute,
the values it is sent, the kit's fields, and the INSERT OUT page against 0.5.3's texts and steps. Against
expander-runtime's model runtime, flashed and on the +Drive."""
import ctypes

import pytest

from test_client import GAIN_UNITY, KEYS, NONE14, SLOTS, blk, on, w  # noqa: F401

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
    """track t's routes on the model runtime: IN L, IN R, then its outs, TRK, PRE L R, FEED, POST L R, FEED into STUTTER; None where there is none"""
    have = {r[1]: v for r, v in w.port.sess.routes.items() if r[0] == 0}
    return [have.get(n) for n in (t, 114 + t, *range(30 + 7 * t, 37 + 7 * t))]


def ends(w, t):
    return [r and r[:2] for r in routes(w, t)]


def params(w, inst, since=0):
    return [(m.first, list(m.value)) for m in w.box.sent[since:] if m.name == "PARAM" and m.inst == inst]


def values(out, lev=100, pan=64, wid=64):
    return [lev << 7, pan << 7, wid << 7, 1 + out]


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
                              ((1, stage, 0), (0, 4 + UNIT[track], 0))] + [None] * 6
    assert params(w, stage)[-1] == (0, values(TRK))


@pytest.mark.parametrize("out,at,port", [(PRE, 1, RET_PRE), (POST, 4, RET_POST)])
@pytest.mark.parametrize("track", [1, 6])
def test_pre_and_post_leave_by_box_return_with_the_feed(w, track, out, at, port):
    on(w, track, 5)
    put(w, OUT, UNIT[track], out)
    group, stage, ret = handles(w, track)
    want = [((1, group, 0), (1, stage, 0)), ((1, group, 1), (1, stage, 1)), ((1, stage, 0), (0, 4 + UNIT[track], 0))] + [None] * 6
    want[5] = ((1, stage, 3), (1, ret, RET_STEM + UNIT[track]))
    want[2 + at] = ((1, stage, at), (1, ret, port))
    want[3 + at] = ((1, stage, at + 1), (1, ret, port + 1))
    assert ends(w, track) == want
    assert all(r[2] == GAIN_UNITY for r in routes(w, track) if r)
    assert params(w, stage)[-1] == (0, values(out))
    put(w, OUT, UNIT[track], TRK)
    assert params(w, stage)[-1] == (0, values(TRK))
    w.sim.run(15_000)                                             # no kit names it any more: its routes go
    assert ends(w, track)[3:] == [None] * 6


def test_only_the_outs_a_voices_kits_name_have_routes(w):
    on(w, 0, 0)
    w.lib.sc_out_kit(77, OUT, 0, POST)                            # another kit of the project
    w.lib.sc_out_kit(3, OUT, 1, PRE)                              # another voice's
    w.sim.run(15_000)
    _, stage, ret = handles(w, 0)
    assert ends(w, 0)[3:] == [None, None, ((1, stage, 3), (1, ret, RET_STEM)), ((1, stage, 4), (1, ret, RET_POST)),
                              ((1, stage, 5), (1, ret, RET_POST + 1)), None]


def test_no_route_carries_the_insert_flag(w):
    on(w, 0, 0)
    for out in (TRK, PRE, POST):
        put(w, OUT, 0, out)
        assert not [m for m in w.box.of("ROUTE") if m.flags]
        assert all(w.lib.sc_route(n, 4) in (0, 1) for n in range(138))         # XL_RT_ON or off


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
        assert ends(w, t)[6] == ((1, w.lib.sc_trk(t, 0), 4), (1, ret, RET_POST))
        assert params(w, w.lib.sc_trk(t, 0))[-1] == (0, values(POST, 80))


def test_values_are_sent_once_a_change(w):
    on(w, 0, 0)
    stage, mark = w.lib.sc_trk(0, 0), len(w.box.sent)
    w.sim.run(1000)
    assert params(w, stage, mark) == []
    put(w, PAN, 0, 0)
    put(w, WID, 0, 127)
    assert params(w, stage, mark) == [(0, values(TRK, 100, 0)), (0, values(TRK, 100, 0, 127))]


def test_a_track_without_a_machine_keeps_its_service(w):
    on(w, 3, 0)
    put(w, OUT, UNIT[3], PRE)
    stage, before = w.lib.sc_trk(3, 0), ends(w, 3)
    w.lib.fc_machine(3, 1)
    w.sim.run(1000)
    assert not w.box.of("RELEASE") and (w.lib.sc_trk(3, 0), ends(w, 3)) == (stage, before)


def test_a_shed_service_leaves_the_voice_on_its_track_at_the_voice_gain(w):
    on(w, 0, 0)
    put(w, OUT, 0, PRE)
    member = w.lib.sc_req(0, 5)
    w.pi.shed(1)                                                  # the newest of the highest rank: TRACK OUT
    w.sim.run(500)
    group = w.lib.sc_req(0, 1)
    assert w.lib.sc_trk(0, 0) == NONE14 and group != NONE14
    assert routes(w, 0) == [None, None, ((1, group, 0), (0, 4, 0), DRY_GAIN)] + [None] * 6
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
                          ((1, stage, 0), (0, 4, 0)), None, None, ((1, stage, 3), (1, ret, RET_STEM)),
                          ((1, stage, 4), (1, ret, RET_POST)), ((1, stage, 5), (1, ret, RET_POST + 1)), None]
    assert params(w, stage, mark)[-1] == (0, values(POST, 33))
    assert (OUT_ST, [16383]) in params(w, w.lib.sc_trk(0, 1), mark)


# --- a kit change: the new kit's values go with the track's first note in it (decided 2026-12-23) ------------------------

def block(w):
    w.lib.trk_block(1)
    w.lib.fc_blocks(1)


def to_kit(w, kit, machines, copied=False):
    """a pattern takes the box to `kit` while it plays: the UI's side and the audio side's kit, no track's sound yet"""
    w.lib.sc_ui_kit(kit)
    for t, m in machines.items():
        w.lib.fc_kit_machine(t, m)
    w.lib.fc_play_kit(kit)


def trig(w, t, kit, machine, note=60):
    """the track's trig, as stock does it: the kit's sound, ev_param_block, then the voice's engine if it is Sidecar's"""
    w.lib.fc_copy_kit(t, kit)
    w.lib.fc_audio_machine(t, machine)
    block(w)
    if machine in SLOTS:
        w.lib.fc_voice(UNIT[t], t, 1, 100, 0, blk(1 << 8), note)


def out_of(w, since, *insts):
    """what went to these instances: the PARAMs' values and the TRIGs' notes, in order"""
    return [(m.name, m.first, list(m.value)) if m.name == "PARAM" else (m.name, m.note, m.velocity)
            for m in w.box.sent[since:] if m.name in ("PARAM", "TRIG") and m.inst in insts]


@pytest.fixture
def two(w):
    """playing; kit 0: BD on PLAITS, PRE, panned left; kit 1: POST, right, LEV 50"""
    lib = w.lib
    for f, a, b in ((OUT, PRE, POST), (PAN, 10, 110), (LEV, 100, 50)):
        lib.sc_out_kit(0, f, 0, a)
        lib.sc_out_kit(1, f, 0, b)
    lib.xr_kit_ev(0, 2)                                           # CORE_KIT_PUSHED
    on(w, 0, 0)
    lib.fc_play(1)
    trig(w, 0, 0, SLOTS[0])
    w.sim.run(15_000)
    return w


def test_a_new_kits_side_and_level_go_ahead_of_its_first_note(two):
    w = two
    stage, member = w.lib.sc_trk(0, 0), w.lib.sc_req(0, 5)
    mark = len(w.box.sent)
    to_kit(w, 1, {0: SLOTS[0]})
    w.sim.run(3000)                                               # the old kit's note rings on as it was
    assert out_of(w, mark, stage, member) == [] and w.lib.sc_trk(0, 3) == PRE
    trig(w, 0, 1, SLOTS[0], 61)
    assert out_of(w, mark, stage, member) == [("PARAM", 0, values(POST, 50, 110) + [1]), ("TRIG", 61, 100)]
    assert not [m for m in w.box.sent[mark:] if m.name in ("ROUTE", "UNROUTE", "GAIN") and m.owner == 0]
    mark = len(w.box.sent)
    trig(w, 0, 1, SLOTS[0], 62)
    w.sim.run(1000)
    assert out_of(w, mark, stage) == []                           # and once


def test_the_change_and_the_first_note_in_one_block(two):
    w = two
    stage, member = w.lib.sc_trk(0, 0), w.lib.sc_req(0, 5)
    mark = len(w.box.sent)
    to_kit(w, 1, {0: SLOTS[0]})
    trig(w, 0, 1, SLOTS[0], 61)
    assert out_of(w, mark, stage, member) == [("PARAM", 0, values(POST, 50, 110) + [1]), ("TRIG", 61, 100)]


# --- the values are read only when they may have changed: the very next note, with no tick in between, still has them -----

def settle(w):
    """past the ticks in which each track is read once in turn, and a last look at the kit"""
    w.sim.run(3000)
    trig(w, 0, 0, SLOTS[0])


def test_a_note_with_nothing_changed_reads_no_value(two):
    w = two
    settle(w)
    stage = w.lib.sc_trk(0, 0)
    mark, reads = len(w.box.sent), w.lib.sc_out_nreads()
    for note in range(60, 70):
        trig(w, 0, 0, SLOTS[0], note)
    assert w.lib.sc_out_nreads() == reads and out_of(w, mark, stage) == []


@pytest.mark.parametrize("field, value", [(OUT, POST), (OUT, TRK), (LEV, 33), (PAN, 90), (WID, 5)])
def test_other_contents_of_the_same_kit_go_ahead_of_the_next_note(two, field, value):
    """RELOAD KIT, a paste, an undo, a SysEx kit: another record, and the core tells of it a tick later"""
    w = two
    settle(w)
    stage, member = w.lib.sc_trk(0, 0), w.lib.sc_req(0, 5)
    mark = len(w.box.sent)
    w.lib.sc_out_kit(0, field, 0, value)
    now = [100, 10, 64, PRE]
    now[{LEV: 0, PAN: 1, WID: 2, OUT: 3}[field]] = value
    trig(w, 0, 0, SLOTS[0], 61)
    sent = out_of(w, mark, stage, member)
    assert sent[0] == ("PARAM", 0, values(now[3], *now[:3]) + [1]) and sent[-1] == ("TRIG", 61, 100)


def test_a_note_knows_when_box_return_went_and_came_back(two):
    w = two
    settle(w)
    stage = w.lib.sc_trk(0, 0)
    for gone, out in ((1, TRK), (0, PRE)):
        mark = len(w.box.sent)
        w.lib.sc_return_goes(gone)
        w.lib.fc_copy_kit(0, 0)
        w.lib.fc_audio_machine(0, SLOTS[0])
        w.lib.fc_voice(0, 0, 1, 100, 0, blk(1 << 8), 61)          # before any block looked at it
        assert out_of(w, mark, stage) == [("PARAM", 0, values(out, 100, 10) + [1])]


def test_a_look_waits_for_a_block_without_a_trig_and_a_note_leaves_it(two):
    w = two
    settle(w)
    trigs = (ctypes.c_int32 * 12).in_dll(w.lib, "fc_trig_state")
    for _ in range(40):
        w.lib.trk_block(1)
    for _ in range(12):
        w.lib.trk_tick(None)                                      # every track has had its turn; no block since
    reads = w.lib.sc_out_nreads()
    w.lib.fc_copy_kit(0, 0)
    w.lib.fc_audio_machine(0, SLOTS[0])
    trigs[3] = 1
    w.lib.trk_block(1)                                            # a trig's block
    w.lib.fc_voice(0, 0, 1, 100, 0, blk(1 << 8), 61)              # and a note
    assert w.lib.sc_out_nreads() == reads
    trigs[3] = 0
    for _ in range(12):
        w.lib.trk_block(1)
    assert w.lib.sc_out_nreads() > reads                          # the next blocks do it


def test_a_trig_in_every_block_does_not_hold_a_look_for_ever(two):
    w = two
    settle(w)
    stage = w.lib.sc_trk(0, 0)
    trigs = (ctypes.c_int32 * 12).in_dll(w.lib, "fc_trig_state")
    mark = len(w.box.sent)
    w.lib.sc_out_inside(0, LEV, 0, 77)
    trigs[3] = 1
    for _ in range(12):
        w.lib.trk_tick(None)
        for _ in range(130):
            w.lib.trk_block(1)
    trigs[3] = 0
    assert out_of(w, mark, stage) == [("PARAM", 0, values(PRE, 77, 10))]


def test_there_and_back_between_two_kits_reads_each(two):
    w = two
    settle(w)
    stage = w.lib.sc_trk(0, 0)
    mark = len(w.box.sent)
    for kit, v in ((1, values(POST, 50, 110)), (0, values(PRE, 100, 10)), (1, values(POST, 50, 110))):
        to_kit(w, kit, {0: SLOTS[0]})
        trig(w, 0, kit, SLOTS[0])
        assert out_of(w, mark, stage) == [("PARAM", 0, v + [1])]
        mark = len(w.box.sent)


def test_a_projects_load_is_read_though_the_handle_is_the_same(two):
    w = two
    settle(w)
    stage = w.lib.sc_trk(0, 0)
    mark = len(w.box.sent)
    w.lib.sc_adopt(2, 0, 0, 1)                                    # the load hands its items over ...
    trig(w, 0, 0, SLOTS[0])                                       # ... a note in the middle of it ...
    w.lib.sc_out_inside(0, LEV, 0, 42)                            # ... and then its records are in
    trig(w, 0, 0, SLOTS[0])
    assert out_of(w, mark, stage) == [("PARAM", 0, values(PRE, 42, 10) + [1])]


def test_a_turn_between_two_notes_is_heard_by_the_second(two):
    w = two
    press_open(w)
    settle(w)
    stage, member = w.lib.sc_trk(0, 0), w.lib.sc_req(0, 5)
    mark = len(w.box.sent)
    w.lib.fc_enc(B, -7)                                           # inside the kit's own record: no other handle
    w.lib.fc_voice(0, 0, 1, 100, 0, blk(1 << 8), 61)              # before any block looked at it
    assert out_of(w, mark, stage, member) == [("PARAM", 0, values(PRE, 93, 10) + [1]), ("TRIG", 61, 100)]


def test_a_bundles_values_are_heard_by_the_next_note(two):
    """names.c writes them into the kit's own record: no other handle"""
    w = two
    settle(w)
    stage, member = w.lib.sc_trk(0, 0), w.lib.sc_req(0, 5)
    v = (ctypes.c_uint8 * 32)()
    w.lib.sc_out_carry(0, v, 0)
    first = list(v)[:4]
    assert sorted(first) == sorted([PRE, 100, 10, 64])
    v[first.index(100)] = 42                                      # the first voice's LEV
    mark = len(w.box.sent)
    w.lib.sc_out_carry(0, v, 1)
    w.lib.fc_voice(0, 0, 1, 100, 0, blk(1 << 8), 61)              # before any block looked at it
    assert out_of(w, mark, stage, member) == [("PARAM", 0, values(PRE, 42, 10) + [1]), ("TRIG", 61, 100)]


def test_a_write_nobody_told_of_is_heard_within_a_second(two):
    w = two
    settle(w)
    stage = w.lib.sc_trk(0, 0)
    mark = len(w.box.sent)
    w.lib.sc_out_inside(0, LEV, 0, 77)
    w.sim.run(1000)
    assert out_of(w, mark, stage) == [("PARAM", 0, values(PRE, 77, 10))]


def test_a_refused_value_goes_with_the_next_note(two):
    w = two
    settle(w)
    stage, member = w.lib.sc_trk(0, 0), w.lib.sc_req(0, 5)
    mark = len(w.box.sent)
    w.lib.sc_out_kit(0, LEV, 0, 20)
    w.lib.fc_refuse(1)
    trig(w, 0, 0, SLOTS[0], 61)
    w.lib.fc_refuse(0)
    assert out_of(w, mark, stage, member) == []
    w.lib.fc_voice(0, 0, 0, 0, 0, blk(1 << 8), 61)
    assert out_of(w, mark, stage, member) == [("PARAM", 0, values(PRE, 20, 10) + [1]), ("TRIG", 61, 100)]


def test_the_machine_is_told_mono_or_stereo_ahead_of_the_note(two):
    w = two
    w.lib.sc_out_kit(1, OUT, 0, TRK)
    member = w.lib.sc_req(0, 5)
    mark = len(w.box.sent)
    to_kit(w, 1, {0: SLOTS[0]})
    trig(w, 0, 1, SLOTS[0], 61)
    assert out_of(w, mark, member) == [("PARAM", OUT_ST, [0]), ("TRIG", 61, 100)]


def test_a_refused_send_holds_the_note_and_not_the_other_way_round(two):
    w = two
    stage, member = w.lib.sc_trk(0, 0), w.lib.sc_req(0, 5)
    mark = len(w.box.sent)
    to_kit(w, 1, {0: SLOTS[0]})
    w.lib.fc_refuse(1)
    trig(w, 0, 1, SLOTS[0], 61)
    w.lib.fc_refuse(0)
    assert out_of(w, mark, stage, member) == []
    w.lib.fc_voice(0, 0, 0, 0, 0, blk(1 << 8), 61)
    assert out_of(w, mark, stage, member) == [("PARAM", 0, values(POST, 50, 110) + [1]), ("TRIG", 61, 100)]


def test_a_knob_turned_before_the_first_note_is_heard(two):
    w = two
    stage = w.lib.sc_trk(0, 0)
    press_open(w)
    to_kit(w, 1, {0: SLOTS[0]})
    w.sim.run(300)
    mark = len(w.box.sent)
    w.lib.fc_enc(B, 7)
    w.sim.run(100)
    assert out_of(w, mark, stage) == [("PARAM", 0, values(POST, 57, 110))]


def test_a_kit_loaded_whole_counts_at_once(two):
    w = two
    stage = w.lib.sc_trk(0, 0)
    mark = len(w.box.sent)
    to_kit(w, 1, {0: SLOTS[0]})
    w.lib.xr_kit_ev(1, 2)                                         # LOAD KIT, RELOAD KIT: stock gives every track the kit
    w.sim.run(100)
    assert out_of(w, mark, stage) == [("PARAM", 0, values(POST, 50, 110))]


def test_stopped_the_new_kit_counts_after_a_second(two):
    w = two
    w.lib.fc_play(0)
    w.sim.run(100)
    stage = w.lib.sc_trk(0, 0)
    mark = len(w.box.sent)
    to_kit(w, 1, {0: SLOTS[0]})
    w.sim.run(500)
    assert out_of(w, mark, stage) == []
    w.sim.run(1500)
    assert out_of(w, mark, stage) == [("PARAM", 0, values(POST, 50, 110))]


def test_a_kit_change_tells_the_tracks_that_have_a_service_alone(two):
    """the other eleven never had one: what they would send went to instance 0, which is another's"""
    w = two
    w.lib.fc_play(0)
    mark = len(w.box.sent)
    to_kit(w, 1, {0: SLOTS[0]})
    w.sim.run(3000)
    assert {m.inst for m in w.box.sent[mark:] if m.name == "PARAM" and m.first == 0} == {w.lib.sc_trk(0, 0)}


def test_a_track_whose_new_kit_has_a_stock_machine_goes_quiet_at_its_first_trig(two):
    w = two
    stage, member = w.lib.sc_trk(0, 0), w.lib.sc_req(0, 5)
    mark = len(w.box.sent)
    to_kit(w, 2, {0: 1})
    w.sim.run(3000)
    assert out_of(w, mark, stage, member) == []
    trig(w, 0, 2, 1)
    assert out_of(w, mark, stage, member) == [("TRIG", 60, 0), ("PARAM", 3, [4])]
    w.sim.run(3000)
    assert len(out_of(w, mark, stage, member)) == 2
    mark = len(w.box.sent)
    to_kit(w, 0, {0: SLOTS[0]})                                   # back: the first note is there, on its side
    trig(w, 0, 0, SLOTS[0], 63)
    assert out_of(w, mark, stage, member) == [("PARAM", 0, values(PRE, 100, 10) + [1]), ("TRIG", 63, 100)]


def test_between_two_machines_each_has_its_kits_side(two):
    w = two
    to_kit(w, 1, {0: SLOTS[3]})
    trig(w, 0, 1, SLOTS[3], 61)
    w.sim.run(3000)                                               # 6-OP FM loaded, PLAITS beside it
    stage, fm = w.lib.sc_trk(0, 0), w.lib.sc_req(0, 5)
    to_kit(w, 0, {0: SLOTS[0]})
    trig(w, 0, 0, SLOTS[0], 62)
    w.sim.run(3000)
    mark = len(w.box.sent)
    to_kit(w, 1, {0: SLOTS[3]})
    trig(w, 0, 1, SLOTS[3], 63)
    got = out_of(w, mark, stage, fm)
    assert ("PARAM", 0, values(POST, 50, 110) + [1]) in got and got[-1] == ("TRIG", 63, 100)


# --- mute (expander-core's xr_outs) -------------------------------------------------------------------------------------

def test_a_mute_takes_the_pair_and_the_feed(w):
    on(w, 0, 0)
    put(w, OUT, 0, PRE)
    w.lib.fc_mutes(1)
    w.sim.run(300)
    assert [r and r[2] for r in routes(w, 0)] == [GAIN_UNITY] * 2 + [0] * 4 + [None] * 3
    w.lib.fc_mutes(0)
    w.sim.run(300)
    assert [r and r[2] for r in routes(w, 0)] == [GAIN_UNITY] * 6 + [None] * 3


@pytest.mark.parametrize("out", [PRE, POST])
def test_stutter_hears_a_track_past_the_rytm_s_channel(w, out):
    on(w, 1, 0)
    w.lib.sc_field_set(0, 15)                                     # SEND FX 1 on STUTTER
    w.sim.run(1000)
    stutter = w.lib.sc_sfx(0, 0)
    assert stutter != NONE14 and routes(w, 1)[8] is None          # on TRK the Rytm's own stem has it
    put(w, OUT, 1, out)
    assert routes(w, 1)[8] == ((1, w.lib.sc_trk(1, 0), 3), (1, stutter, 1), GAIN_UNITY)
    w.lib.fc_mutes(2)
    w.sim.run(300)
    assert routes(w, 1)[8][2] == 0
    w.lib.fc_mutes(0)
    w.sim.run(300)
    w.lib.sc_field_set(0, 1)                                      # another TYPE: it goes
    w.sim.run(1000)
    assert routes(w, 1)[8] is None and routes(w, 1)[5][2] == GAIN_UNITY


def test_an_out_changed_while_muted_stays_silent(w):
    on(w, 0, 0)
    w.lib.fc_mutes(1)
    w.sim.run(300)
    mark = len(w.box.sent)
    put(w, OUT, 0, POST)
    sent = [m for m in w.box.of("ROUTE", mark) if m.route in range(30, 37)]
    assert len(sent) == 3 and all(m.gain == 0 for m in sent)
    w.lib.fc_mutes(0)
    w.sim.run(300)
    assert [r[2] for r in routes(w, 0) if r] == [GAIN_UNITY] * 6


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
    assert t[19] == "A: TRK PRE POST  YES: BACK"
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
    assert ends(w, 0)[3][1] == (1, w.lib.sc_ret_inst(), RET_PRE)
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
    w.lib.trk_block(1)                                            # the next audio block
    assert params(w, w.lib.sc_trk(0, 0), mark) == [(0, values(TRK, 90))]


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
