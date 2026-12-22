# SPDX-License-Identifier: GPL-3.0-or-later
"""The send FX of the client mod (box/sendfx.c): the pages against 0.5.3's labels, texts and steps, the sends and their
locks, a slot's service, routes and PARAM against expander-runtime's model runtime, 0.5.3's kits and patterns, and the
FX return on AUDIO IN. Flashed and on the +Drive."""
import ctypes

import pytest

from test_client import CODEC, NONE14, PLAY_REQ, REQ_GRANTED, w  # noqa: F401

KNOB = 555
SFX1, SFX2 = KNOB, KNOB + 1
TYPE, ROUT, BASE, WID, P2, P3, P4, P5 = range(8)              # a slot's fields, and sc_field's order
FXIN_ASK, FXIN_IS = 0x26, 0x27
CHORUS, COMB, SPACE, RINGS, CLOUDSEED, STUTTER, CRUSH, RINGMOD, HALO = 1, 2, 5, 6, 8, 15, 16, 17, 18


def knob(slot, field):
    return KNOB + (2 + 4 * slot + field if field < P2 else 10 + 4 * slot + field - P2)


def put(w, slot, field, value):
    w.lib.sc_field_set(8 * slot + field, value)


def text(w, slot, field, value=None):
    k = knob(slot, field)
    return w.lib.sc_knob_text(k, w.lib.sc_knob_value(k) if value is None else value << 8).decode()


def play(w, slot, kind, ms=1000):
    put(w, slot, TYPE, kind)
    w.sim.run(ms)
    return w.lib.sc_sfx(slot, 0)


def params(w, inst, since=0):
    return [m for m in w.box.sent[since:] if m.name == "PARAM" and m.inst == inst]


def routes(w):
    """the mod's routes on the model runtime past its tracks': {route: (src, dst)}"""
    return {r[1]: v[:2] for r, v in w.port.sess.routes.items() if r[0] == 0 and r[1] >= 12}


# --- the pages ---------------------------------------------------------------------------------------------------------

def test_the_pages_are_053s_on_the_same_keys(w):
    assert [w.lib.sc_page_name(p).decode() for p in range(3)] == ["AMPLITUDE 2", "SEND FX 1", "SEND FX 2"]
    assert len({w.lib.sc_page_view(p) for p in range(3)}) == 3
    assert [w.lib.sc_page_id(0, k) for k in range(8)] == [SFX1, SFX2, 0, 0, 0, 0, 0, 0]
    for s in range(2):
        assert [w.lib.sc_page_id(1 + s, k) for k in range(8)] == \
            [knob(s, f) for f in (TYPE, ROUT, P2, P3, P4, P5, BASE, WID)]
        assert [w.lib.sc_face_label(knob(s, f)).decode() for f in range(4)] == ["TYPE", "ROUT", "BASE", "WID"]
    assert [w.lib.sc_face_label(k).decode() for k in (SFX1, SFX2)] == ["SFX1", "SFX2"]


# sidecar-firmware 0.5.3 sim/protocol.py SENDFX_LABEL_SETS: labels, and zones (knob, lo, base, show, name, step)
LABEL_SETS = {
    0: ("OFF", ("P2", "P3", "P4", "P5"), []),
    CHORUS: ("CHORUS", ("RATE", "DPTH", "DLY", "FDBK"), []),
    COMB: ("COMB", ("TUNE", "DCY", "DAMP", "SPRD"), [(1, 0, 0, 1, "POS", 0), (1, 64, 0, 1, "NEG", 0)]),
    CRUSH: ("CRUSH", ("RATE", "BITS", "DRV", "TONE"), []),
    RINGMOD: ("RINGMOD", ("FREQ", "SPRD", "SHPE", "LFO"), []),
    HALO: ("HALO", ("DCY", "MOD", "TONE", "SHIM"), [(0, 127, 0, 0, "FRZ", 0)]),
    SPACE: ("SPACE", ("TIME", "RPT", "MODE", "AGE"), [
        (0, 64, 0, 0, "1/16", 0), (0, 80, 0, 0, "1/8T", 0), (0, 96, 0, 0, "1/8", 0), (0, 112, 0, 0, "1/8D", 0),
        (2, 0, 0, 0, "H1", 1), (2, 16, 0, 0, "H2", 1), (2, 32, 0, 0, "H3", 1), (2, 48, 0, 0, "H1+2", 1),
        (2, 64, 0, 0, "H2+3", 1), (2, 80, 0, 0, "H123", 1), (2, 96, 0, 0, "H23+S", 1), (2, 112, 0, 0, "H123S", 1)]),
    RINGS: ("RINGS", ("PTCH", "MODL", "BRIT", "DCY"), [
        (1, 0, 0, 1, "MODAL", 0), (1, 32, 0, 1, "MONO", 0), (1, 64, 0, 1, "STRNG", 0), (1, 96, 0, 1, "CHORD", 0)]),
    CLOUDSEED: ("CLDSEED", ("CHAR", "DCY", "DAMP", "MOD"), [
        (0, 0, 0, 1, "ROOM", 0), (0, 32, 0, 1, "HALL", 0), (0, 64, 0, 1, "PLATE", 0), (0, 96, 0, 1, "AMBNC", 0)]),
    STUTTER: ("STUTTER", ("ENG", "LEN", "D/P", "GATE"), [
        (0, 0, 0, 0, "OFF", 1), (0, 64, 0, 0, "ON", 1), (1, 0, 0, 0, "1/64", 1), (1, 19, 0, 0, "1/32", 1),
        (1, 37, 0, 0, "1/16", 1), (1, 55, 0, 0, "1/8", 1), (1, 74, 0, 0, "1/4", 1), (1, 92, 0, 0, "1/2", 1),
        (1, 110, 0, 0, "1BAR", 1), (2, 0, 0, 0, "NONE", 0), (2, 1, 1, 1, "DCY", 0), (2, 64, 1, 1, "PTCH", 0)]),
}


def shown_053(zones, p, v):
    """protocol.py's sendfx_value_text: the zone's name, with show then the number, a space where 7 characters allow"""
    z = [z for z in zones if z[0] == p and z[1] <= v]
    if not z:
        return str(v)
    _, lo, base, show, name, _ = z[-1]
    if not show:
        return name
    n = str(v - lo + base)
    return name + (" " if len(name) + 1 + len(n) <= 7 else "") + n


@pytest.mark.parametrize("kind", LABEL_SETS)
@pytest.mark.parametrize("slot", [0, 1])
def test_p2_to_p5_follow_the_type_as_on_053s_page(w, slot, kind):
    name, labels, zones = LABEL_SETS[kind]
    put(w, slot, TYPE, kind)
    assert text(w, slot, TYPE).lstrip("!") == name
    for p in range(4):
        k = knob(slot, P2 + p)
        steps = [z for z in zones if z[0] == p and z[5]]
        assert w.lib.sc_face_label(k).decode() == labels[p]
        assert w.lib.sc_face_max(k) >> 8 == (len(steps) - 1 if steps else 127)
        for v in range(128):
            put(w, slot, P2 + p, v)
            assert text(w, slot, P2 + p) == shown_053(zones, p, v), (labels[p], v)


def test_a_stepped_knob_moves_a_zone_a_detent_and_keeps_its_zones_start(w):
    put(w, 0, TYPE, STUTTER)
    put(w, 0, P3, 60)                                             # inside 1/8's zone, from a 0.5.3 kit
    k = knob(0, P3)
    assert w.lib.sc_knob_value(k) == 3 << 8
    w.lib.sc_turn_knob(k, 256)
    assert w.lib.sc_field(P3) == 74                               # 1/4
    w.lib.sc_turn_knob(k, -2 * 256)
    assert w.lib.sc_field(P3) == 37
    w.lib.sc_turn_knob(k, 40 * 256)
    assert w.lib.sc_field(P3) == 110
    # the locks' scale is the same: core shows and takes a lock's value through it
    assert [w.lib.sc_scale(k, v, 0) >> 8 for v in (0, 18, 19, 110, 127)] == [0, 0, 1, 6, 6]
    assert [w.lib.sc_scale(k, s << 8, 1) for s in range(7)] == [0, 19, 37, 55, 74, 92, 110]
    k = knob(0, P5)                                               # GATE: a dial, as it is
    assert (w.lib.sc_scale(k, 77, 0), w.lib.sc_scale(k, 77 << 8, 1)) == (77 << 8, 77)


def test_type_steps_through_053s_list_and_keeps_an_unlisted_one_until_it_is_left(w):
    k, seen = knob(1, TYPE), []
    for _ in range(12):
        seen.append(text(w, 1, TYPE).lstrip("!"))
        w.lib.sc_turn_knob(k, 256)
    assert seen[:10] == ["OFF", "CHORUS", "COMB", "CRUSH", "RINGMOD", "HALO", "SPACE", "RINGS", "CLDSEED", "STUTTER"]
    assert seen[10:] == ["STUTTER"] * 2
    put(w, 1, TYPE, 10)                                           # PLATE, reserved: no build plays it
    assert text(w, 1, TYPE) == "!FX10"
    w.lib.sc_turn_knob(k, 256)
    w.lib.sc_turn_knob(k, -256)
    assert w.lib.sc_field(8 + TYPE) != 10
    put(w, 1, TYPE, 20)                                           # the code of 65, the second user slot
    assert text(w, 1, TYPE) == "!UFX2"


def test_rout_reads_pre_and_post(w):
    assert text(w, 0, ROUT) == "PRE"
    w.lib.sc_turn_knob(knob(0, ROUT), 256)
    assert (text(w, 0, ROUT), w.lib.sc_field(ROUT)) == ("POST", 1)


# --- the sends ---------------------------------------------------------------------------------------------------------

def test_the_sends_turn_in_the_sounds_index_0(w):
    w.lib.fc_select(4)
    w.lib.fc_word(4, 0, 24 << 8 | 12 << 1)
    assert (w.lib.sc_knob_value(SFX1), w.lib.sc_knob_value(SFX2)) == (24 << 8, 12 << 8)
    w.lib.sc_turn_knob(SFX1, 3 * 256)
    w.lib.sc_turn_knob(SFX2, -20 * 256)
    assert w.lib.core_param_value(4, 0) == 27 << 8                # what expander-core sends to BOX RETURN
    w.lib.sc_turn_knob(SFX1, 200 * 256)
    assert w.lib.core_param_value(4, 0) == 127 << 8


def test_a_send_lock_holds_both_halves_and_clears_both(w):
    get, put_, turn, clear = range(4)
    lock = w.lib.sc_send_lock
    w.lib.fc_select(2)
    w.lib.fc_word(2, 0, 10 << 8 | 20 << 1)
    assert lock(get, SFX1, 2, 5, 0) == -1
    assert lock(turn, SFX1, 2, 5, 4 * 256) == 14 << 8
    assert lock(get, SFX2, 2, 5, 0) == 20 << 8                    # the other half took the sound's value
    assert lock(put_, SFX2, 2, 5, 90 << 8) == 1
    assert (lock(get, SFX1, 2, 5, 0), lock(get, SFX2, 2, 5, 0)) == (14 << 8, 90 << 8)
    assert w.lib.core_param_value(2, 0) == 10 << 8 | 20 << 1      # the sound itself did not move
    assert lock(clear, SFX2, 2, 5, 0) == 1
    assert lock(get, SFX1, 2, 5, 0) == -1
    for field in (TYPE, ROUT, BASE, WID):                         # no lock on these, as 0.5.3
        assert lock(turn, knob(0, field), 12, 5, 256) == -1
    assert lock(turn, SFX1, 12, 5, 256) == -1                     # the FX track has no sends


# --- the service -------------------------------------------------------------------------------------------------------

def test_off_asks_for_nothing(w):
    assert w.lib.sc_sfx(0, 0) == w.lib.sc_sfx(1, 0) == NONE14
    assert not [m for m in w.box.of("REQUEST") if m.req > PLAY_REQ]
    assert w.lib.sc_ret_inst() == NONE14
    assert not routes(w)


@pytest.mark.parametrize("slot", [0, 1])
def test_a_type_brings_its_service_box_return_and_the_routes(w, slot):
    inst = play(w, slot, CHORUS)
    ret = w.lib.sc_ret_inst()                                     # with no track on a Sidecar machine
    assert inst != NONE14 and ret != NONE14
    req = [m for m in w.box.of("REQUEST") if m.req == 16 + slot][-1]
    assert (req.rank, req.parts, req.least) == (8 + slot, 1, [1])
    assert not text(w, slot, TYPE).startswith("!")
    got = routes(w)
    assert got[12 + 5 * slot] == ((1, ret, 4 + slot), (1, inst, 0))          # the slot's bus into IN
    assert [got[13 + 5 * slot + k] for k in range(4)] == \
        [((1, inst, k), (0, ch, 0)) for k, ch in enumerate((2, 3, 0, 1))]    # PRE to FX L R, POST to MAIN L R
    assert len(got) == 5


def test_off_keeps_the_service_a_second_for_its_fade_then_lets_it_go(w):
    inst = play(w, 0, CHORUS)
    mark = len(w.box.sent)
    play(w, 0, 0, 300)
    assert w.lib.sc_sfx(0, 0) == inst
    assert params(w, inst, mark)[-1].value[0] == 0                # it was told OFF
    w.sim.run(2000)
    assert w.lib.sc_sfx(0, 0) == NONE14
    assert [m.req for m in w.box.of("RELEASE", mark)] == [16]
    assert not routes(w)
    assert w.lib.sc_ret_inst() == NONE14


def test_another_type_is_a_param_not_another_service(w):
    inst = play(w, 0, CHORUS)
    mark = len(w.box.sent)
    assert play(w, 0, RINGS) == inst
    assert params(w, inst, mark)[-1].value[0] == RINGS
    assert not w.box.of("REQUEST", mark)


def test_the_eight_values_go_in_the_services_order_and_only_on_a_change(w):
    for f, v in ((ROUT, 1), (P2, 11), (P3, 22), (P4, 33), (P5, 44), (BASE, 55), (WID, 66)):
        put(w, 1, f, v)
    inst = play(w, 1, SPACE)
    p = params(w, inst)
    assert (p[-1].first, p[-1].value) == (0, [SPACE, 127, 11, 22, 33, 44, 55, 66])
    mark = len(w.box.sent)
    w.sim.run(1000)
    assert not params(w, inst, mark)
    put(w, 1, P4, 34)
    w.sim.run(100)
    assert [m.value[4] for m in params(w, inst, mark)] == [34]


def test_a_playing_lock_reaches_the_service_and_goes_with_its_trig(w):
    put(w, 0, P2, 5)
    inst = play(w, 0, COMB)
    mark = len(w.box.sent)
    w.lib.sc_field_lock(P2, 100)
    w.sim.run(100)
    w.lib.sc_field_lock(P2, -1)
    w.sim.run(100)
    assert [m.value[2] for m in params(w, inst, mark)] == [100, 5]
    assert w.lib.sc_field(P2) == 5


def test_stutter_takes_the_stems_and_one_slot_at_a_time(w):
    one = play(w, 0, STUTTER)
    two = play(w, 1, STUTTER)
    assert one != NONE14 and two == NONE14
    assert text(w, 0, TYPE) == "STUTTER"
    assert text(w, 1, TYPE) == "!STUTTER"                         # 0.5.3: the second is MISSING
    got = routes(w)
    assert [got[22 + k] for k in range(8)] == [((0, 2 + k, 0), (1, one, 1)) for k in range(8)]
    play(w, 0, CHORUS)                                            # FX 2 gets it
    two = w.lib.sc_sfx(1, 0)
    assert two != NONE14
    got = routes(w)
    assert [got[22 + k][1] for k in range(8)] == [(1, two, 1)] * 8
    play(w, 1, RINGS)
    assert not [r for r in routes(w) if r >= 22]


def test_a_rebooted_runtime_gets_the_service_routes_and_values_again(w):
    put(w, 0, P2, 77)
    play(w, 0, HALO)
    mark = len(w.box.sent)
    w.pi.restart()
    w.sim.run(20_000)
    inst = w.lib.sc_sfx(0, 0)
    assert inst != NONE14 and w.lib.sc_sfx(0, 1) & REQ_GRANTED
    assert params(w, inst, mark)[-1].value[:3] == [HALO, 0, 77]
    assert routes(w)[12] == ((1, w.lib.sc_ret_inst(), 4), (1, inst, 0))


# --- 0.5.3's kits and patterns -----------------------------------------------------------------------------------------

STORE_KIT, STORE_PATTERN = 2, 5


def kit_053():
    """a stored kit as 0.5.3 left it: SEND FX 1 = RINGS POST 10 21 32 43, SEND FX 2 = COMB PRE 54 65 76 87"""
    src = (ctypes.c_uint8 * 0xA00)()
    def word(at, hi, lo):
        src[at], src[at + 1] = hi, lo << 1
    word(0x7CA + 2 * 20, RINGS, 100)
    word(0x7CA + 2 * 37, COMB, 63)
    for k, (hi, lo) in enumerate(((10, 21), (32, 43), (54, 65), (76, 87))):
        word(0x816 + 2 * k, hi, lo)
    return src


def test_a_053_kit_keeps_its_send_fx(w):
    kit = (ctypes.c_uint8 * 16)()
    w.lib.sc_adopt(STORE_KIT, kit, kit_053(), 0)
    assert [w.lib.sc_field(f) for f in range(16)] == \
        [RINGS, 1, 0, 127, 10, 21, 32, 43, COMB, 0, 0, 127, 54, 65, 76, 87]


@pytest.mark.parametrize("core_id", [0, 77])                      # a layout this build knows, and another one's
def test_a_kit_053_saved_over_an_earlier_builds_keeps_its_send_fx(w, core_id):
    src = kit_053()
    src[0x81E + 3] = 77                                           # the ID 0.5.3 left there; its sounds carry none
    w.lib.sc_adopt(STORE_KIT, (ctypes.c_uint8 * 16)(), src, core_id)
    assert [w.lib.sc_field(f) for f in (TYPE, P2, 8 + TYPE, 8 + P5)] == [RINGS, 10, COMB, 87]


def test_a_kit_of_another_layout_of_ours_is_left_alone(w):
    src = kit_053()
    src[0x81E + 3] = 77
    for t in range(12):
        src[46 + 162 * t + 0x73 + 3] = 77
    before = [w.lib.sc_field(f) for f in range(16)]
    w.lib.sc_adopt(STORE_KIT, (ctypes.c_uint8 * 16)(), src, 77)
    assert [w.lib.sc_field(f) for f in range(16)] == before


def test_a_053_patterns_locks_move_to_the_fields_rows(w):
    rows = ((ctypes.c_int16 * 64) * 8)(*[(ctypes.c_int16 * 64)(*[-1] * 64) for _ in range(8)])
    # 42..45: the high halves of FX1 P2|P3, FX1 P4|P5, FX2 P2|P3, FX2 P4|P5; 46..49 the low ones
    where = {42: P2, 43: P4, 44: 8 + P2, 45: 8 + P4, 46: P3, 47: P5, 48: 8 + P3, 49: 8 + P5}
    for code in where:
        rows[code - 42][code - 40] = code
    w.lib.sc_old_rows(rows)
    pat = (ctypes.c_uint8 * 16)()
    w.lib.sc_adopt(STORE_PATTERN, pat, None, 77)
    assert w.lib.sc_put_count() == 0
    w.lib.sc_adopt(STORE_PATTERN, pat, None, 0)
    assert w.lib.sc_put_count() == 8
    for code, field in where.items():
        assert [w.lib.sc_put_at(field, s) for s in range(64)] == [code if s == code - 40 else -1 for s in range(64)]


# --- the FX return on AUDIO IN -----------------------------------------------------------------------------------------

def ask(w, inst, *data):
    mark = len(w.box.sent)
    w.pi._send(w.port, "MSG", owner=0, inst=inst, data=bytes(data))
    w.sim.run(200)
    return [(m.inst, bytes(m.data)) for m in w.box.sent[mark:] if m.name == "MSG" and m.inst == inst]


def swap(w, dly=0, rev=0, gains=(0, 0, 0, 0)):
    """the block's frames after ev_ob_send, every word 7 before: AUDIO IN's pair, and whether another word moved"""
    frames, d, r = (ctypes.c_int32 * (32 * 12))(*[7] * 384), (ctypes.c_int32 * 64)(), (ctypes.c_int32 * 64)()
    for n in range(32):
        d[2 * n], d[2 * n + 1], r[2 * n], r[2 * n + 1] = dly, -dly, rev, 0
    w.lib.sc_fxin(*gains, d, r, frames)
    words = [list(frames[12 * n:12 * n + 12]) for n in range(32)]
    assert all(f == words[0] for f in words)
    return words[0]


def test_audio_in_carries_the_fx_return_only_when_a_service_asked(w):
    HALF = 1 << 30
    inst = play(w, 0, CHORUS)
    idle = swap(w, 1000, 100, (HALF, 0, 0, HALF))
    assert idle == [7] * 12
    assert ask(w, inst, FXIN_ASK, 2) == [(inst, bytes([FXIN_IS, 0]))]
    assert ask(w, inst, FXIN_ASK, 1) == [(inst, bytes([FXIN_IS, 1]))]
    on = swap(w, 1000, 100, (HALF, 0, 0, HALF))                   # half the delay, twice half the reverb
    moved = [k for k in range(12) if on[k] != 7]
    assert len(moved) == 2 and [on[k] for k in moved] == [600, -500]
    loud = swap(w, (1 << 31) - 1, (1 << 31) - 1, (HALF, HALF, 0, 0))
    assert loud[moved[0]] == (1 << 31) - 1                        # it saturates, it does not wrap
    assert ask(w, inst, FXIN_ASK, 1, 1) == []                     # another length: not this message
    assert ask(w, inst, FXIN_ASK, 0) == [(inst, bytes([FXIN_IS, 0]))]
    assert swap(w, 1000, 100, (HALF, 0, 0, HALF)) == [7] * 12


def test_the_fx_return_goes_off_with_the_session(w):
    inst = play(w, 0, CHORUS)
    ask(w, inst, FXIN_ASK, 1)
    w.pi.restart()
    w.sim.run(20_000)
    assert swap(w, 1000, 0, (1 << 30, 0, 0, 0)) == [7] * 12
