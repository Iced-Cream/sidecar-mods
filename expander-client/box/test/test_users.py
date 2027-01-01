# SPDX-License-Identifier: GPL-3.0-or-later
"""The user slots of the client mod (box/users.c, sendfx.c): what Library says a slot plays is offered by its hash, played as a
machine or a send FX, and reported back; a sound's fingerprint; what the project's sounds use. Library's part is played by
the test, the card's library by the model runtime's cache. Flashed and on the +Drive."""
import ctypes

import pytest

from test_client import GAIN_UNITY, LIB_REQ, NONE14, REC_ROUTE, blk, make_blob, on, sha, w  # noqa: F401
from test_sendfx import P2, TYPE, knob, params, play, put, routes, text

PLAITS, JUNO, U1, U2 = 0, 1, 12, 13
USER_ROUTE = 12 + 18 + 7 * 12 + 12                                # SFX_ROUTE_USER
EMPTY, PLAYS, GONE = 0, 1, 2
NONE, RUNS, ABSENT, REFUSED = 0, 1, 2, 3
UFX = 64


def plugin(salt, ins=0):
    return make_blob("render", ins=ins, outs=2, cost=2, size=1500, salt=100 + salt)


def lib(w, *data, run=300):
    assert w.lib.sc_library() != NONE14
    w.pi._send(w.port, "MSG", owner=0, inst=w.lib.sc_library(), data=bytes(data))
    w.sim.run(run)


def says(w, slot, state, blob=b"", tag=0, label="ACID", name="ACID", version=1, card=True, run=1000):
    """Library's 'U' 'S'; card: the card's library has the file"""
    if blob and card:
        w.pi.cache[sha(blob)] = blob
    le = [version & 255, version >> 8, tag & 255, tag >> 8]
    lib(w, *b"US", slot, state, *le, *(sha(blob) if blob else bytes(32)),
        len(label), *label.encode(), len(name), *name.encode(), run=run)


def heard(w, kind, since=0):
    """the mod's messages to Library of a kind, without their first two bytes"""
    got = [bytes(m.data) for m in w.box.sent[since:] if m.name == "MSG" and m.inst == w.lib.sc_library()]
    return [list(b[2:]) for b in got if b[:2] == b"U" + kind.encode()]


def name(w, m):
    return w.lib.sc_name(m).decode()


def set_machine(w, track, number):
    w.lib.sc_set_machine(track, number)
    w.sim.run(1000)


def shut(w, track, since=0):
    """whether TRACK OUT was last told that no port plays (its fourth value), or None"""
    said = [m.value[3 - m.first] for m in w.box.sent[since:]
            if m.name == "PARAM" and m.inst == w.lib.sc_trk(track, 0) and m.first <= 3 < m.first + len(m.value)]
    return said[-1] == 4 if said else None


def item_of(w, track):
    """the label of the service that plays a track, None while its group reaches nothing"""
    if not w.lib.sc_route(track, 4) or shut(w, track):
        return None
    inst = w.lib.sc_req(track, 5)
    key, part = w.port.sess.inst[inst]
    return w.port.sess.items[w.port.sess.reqs[key].asked[part][0]].label


# --- the link ----------------------------------------------------------------------------------------------------------

def test_library_runs_from_the_start_and_is_asked_for_the_slots(w):
    req = [m for m in w.box.of("REQUEST") if m.req == LIB_REQ]
    assert len(req) == 1 and (req[0].rank, req[0].parts) == (5, 0)
    assert w.port.sess.item_by_label("LIBRARY").loaded
    assert heard(w, "G") == [[]]


def test_an_empty_slot_is_never_offered(w):
    assert not [m for m in w.box.of("OFFER") if m.hash == bytes(32) or m.label.startswith("U")]
    says(w, 0, EMPTY, label="", name="")
    w.pi.restart()
    w.sim.run(20_000)
    assert not [m for m in w.box.of("OFFER") if m.hash == bytes(32)]
    assert heard(w, "G")                                          # the new Library is asked again


def test_a_slots_service_is_offered_by_hash_and_reported(w):
    b = plugin(1)
    says(w, 2, PLAYS, b, version=1)
    o = w.box.of("OFFER")[-1]
    assert (o.hash, o.size, o.version, o.label) == (sha(b), 0, 1, "ACID")
    assert heard(w, "R")[-1] == [2, RUNS, *sha(b)[:4]]
    n = len(heard(w, "R"))
    w.sim.run(2000)
    assert len(heard(w, "R")) == n                                # once


def test_a_service_the_card_lacks_is_reported_and_plays_once_it_is_there(w):
    b = plugin(2)
    says(w, 0, PLAYS, b, card=False)
    assert heard(w, "R")[-1] == [0, ABSENT, *sha(b)[:4]]
    set_machine(w, 0, 35)
    assert name(w, U1) == "!ACID" and item_of(w, 0) is None
    says(w, 0, PLAYS, b)                                          # installed: Library says it again
    assert heard(w, "R")[-1] == [0, RUNS, *sha(b)[:4]]
    assert name(w, U1) == "ACID" and item_of(w, 0) == "ACID"


def test_a_plugins_new_version_takes_its_name_over(w):
    one, two = plugin(3), plugin(4)
    says(w, 0, PLAYS, one)
    set_machine(w, 0, 35)
    on(w, 3, PLAITS)
    old = w.lib.sc_req(3, 5)
    mark = len(w.box.sent)
    says(w, 0, PLAYS, two, version=1, run=8000)
    assert REFUSED not in [r[1] for r in heard(w, "R", mark)]     # not said while it is being put right
    assert heard(w, "R", mark)[-1] == [0, RUNS, *sha(two)[:4]]
    assert w.port.sess.item_by_label("ACID").hash == sha(two)
    assert item_of(w, 0) == "ACID"
    assert len(w.box.of("REPLAY_END", mark)) == 1
    assert w.lib.sc_req(3, 5) == old and item_of(w, 3) == "PLAITS"   # the other tracks played on


def asked_again(w, slots, n):
    """Library as it is: it says what the slots play each time the mod asks, which is at every new grant. Runs n seconds"""
    for _ in range(10 * n):
        mark = len(w.box.sent)
        w.sim.run(100)
        if any(m.name == "MSG" and bytes(m.data) == b"UG" for m in w.box.sent[mark:]):
            for s in slots:
                says(w, *s, run=0)


def test_two_plugins_of_one_name_dont_restart_the_link_again_and_again(w):
    """the second can't play: the runtime has one service a name. It is told once, and plays when the first one goes"""
    a, b, c = (0, PLAYS, plugin(1), 11), (1, PLAYS, plugin(2), 12), (2, PLAYS, plugin(3), 13, "VOX", "VOX", 1, False)
    for s in (c, a, b):                                           # c is not on the card, and is offered at every answer
        says(w, *s)
    asked_again(w, (a, b, c), 5)
    assert [r[1] for r in heard(w, "R") if r[0] == 1][-1] == REFUSED
    mark = len(w.box.sent)
    asked_again(w, (a, b, c), 30)
    assert not w.box.of("REPLAY_END", mark)
    says(w, 0, EMPTY)
    asked_again(w, ((0, EMPTY), b, c), 5)
    assert [r[1] for r in heard(w, "R") if r[0] == 1][-1] == RUNS
    mark = len(w.box.sent)
    asked_again(w, ((0, EMPTY), b, c), 30)
    assert not w.box.of("REPLAY_END", mark)


def test_one_plugin_in_two_slots_is_one_service(w):
    b = plugin(5)
    says(w, 0, PLAYS, b)
    says(w, 1, PLAYS, b)
    set_machine(w, 0, 35)
    set_machine(w, 1, 36)
    assert item_of(w, 0) == item_of(w, 1) == "ACID"


def test_a_rebooted_runtime_gets_the_slots_again(w):
    b = plugin(6)
    says(w, 0, PLAYS, b)
    set_machine(w, 0, 35)
    mark = len(w.box.sent)
    w.pi.restart()
    w.sim.run(20_000)
    assert heard(w, "G", mark) and heard(w, "R", mark)[-1] == [0, RUNS, *sha(b)[:4]]
    assert item_of(w, 0) == "ACID"


@pytest.mark.parametrize("data", [b"", b"US", b"US\x09\x01" + bytes(40), b"US\x00\x03" + bytes(40), b"US\x00\x01" + bytes(36) + b"\x11" + bytes(20),
                                  b"US\x00\x01" + bytes(36) + b"\x00\x0b" + bytes(20), b"US\x00\x01" + bytes(36) + b"\x05AB", b"JK" + bytes(8)])
def test_a_message_that_is_not_right_changes_nothing(w, data):
    mark = len(w.box.sent)
    lib(w, *data)
    assert not w.box.of("OFFER", mark) and name(w, U1) == "USER 1"


# --- the machines ------------------------------------------------------------------------------------------------------

def test_the_slots_are_053s_machines(w):
    for k in range(5):
        assert (w.lib.sc_entry(U1 + k, 0), w.lib.sc_entry(U1 + k, 1), w.lib.sc_entry(U1 + k, 2)) == (35 + k, -1, 0xFF)
        assert w.lib.sc_entry(U1 + k, 4) & 0x000E == 0x000E
        assert [w.lib.sc_knob(U1 + k, i).decode() for i in range(8)] == ["P8", "P1", "P2", "P3", "P4", "P5", "P6", "P7"]


def test_a_slots_name_says_what_it_holds(w):
    assert name(w, U1) == "USER 1" and w.lib.sc_label_is(U1, b"U1")       # nothing heard yet
    says(w, 0, EMPTY, label="", name="")
    assert name(w, U1) == "USER 1 ---" and w.lib.sc_label_is(U1, b"U1--")
    says(w, 0, PLAYS, plugin(1), name="WAVEPADXYZ")
    assert name(w, U1) == "WAVEPADXYZ" and w.lib.sc_label_is(U1, b"U1")
    says(w, 0, GONE, name="VOX")
    assert name(w, U1) == "!VOX" and w.lib.sc_label_is(U1, b"!U1")
    assert name(w, U2) == "USER 2"


def test_a_track_on_a_slot_plays_its_plugin_with_p1_to_p8(w):
    says(w, 1, PLAYS, plugin(1))
    set_machine(w, 0, 36)
    assert item_of(w, 0) == "ACID"
    inst, mark = w.lib.sc_req(0, 5), len(w.box.sent)
    w.lib.fc_voice(0, 0, 1, 100, 0, blk(*[(k + 1) << 8 for k in range(8)]), 60)
    t = w.box.of("TRIG", mark)[-1]
    assert (t.inst, t.note, t.velocity) == (inst, 60, 100)
    assert dict(zip(t.param, t.value)) == {7: 1 << 7, **{k: (k + 2) << 7 for k in range(7)}}


def test_a_track_moved_to_an_empty_slot_is_silent_and_moves_on_from_it(w):
    says(w, 0, EMPTY, label="", name="")
    on(w, 0, PLAITS)
    assert item_of(w, 0) == "PLAITS"
    set_machine(w, 0, 35)
    assert item_of(w, 0) is None                                  # not PLAITS under another name
    on(w, 0, JUNO)
    assert item_of(w, 0) == "JUNO"
    assert not w.port.sess.item_by_label("U1")                     # the core leaves the empty slot out of the parts


def test_a_slot_filled_while_a_track_that_had_another_machine_is_on_it_plays(w):
    on(w, 0, PLAITS)                                              # it stays loaded beside
    set_machine(w, 0, 35)
    assert item_of(w, 0) is None
    says(w, 0, PLAYS, plugin(1))
    assert item_of(w, 0) == "ACID"
    says(w, 0, PLAYS, plugin(2), label="VOX", name="VOX")
    assert item_of(w, 0) == "VOX"
    on(w, 0, PLAITS)
    says(w, 0, PLAYS, plugin(3), label="ODD", name="ODD")         # while the track is elsewhere, the slot's machine kept
    assert item_of(w, 0) == "PLAITS"
    set_machine(w, 0, 35)
    assert item_of(w, 0) == "ODD"


def test_a_slot_filled_while_a_track_is_on_it_plays(w):
    set_machine(w, 0, 35)
    assert item_of(w, 0) is None
    says(w, 0, PLAYS, plugin(1))
    assert item_of(w, 0) == "ACID"
    says(w, 0, PLAYS, plugin(2), label="VOX", name="VOX")         # another plugin takes the slot
    assert item_of(w, 0) == "VOX"
    says(w, 0, EMPTY, label="", name="")
    assert item_of(w, 0) is None


# --- a sound's fingerprint ----------------------------------------------------------------------------------------------

def test_a_sound_made_with_another_plugin_is_silent_until_its_slot_is_chosen_again(w):
    says(w, 0, PLAYS, plugin(1), tag=0x1234)
    set_machine(w, 0, 35)
    assert w.lib.sc_tag(0) == 0x1234 and item_of(w, 0) == "ACID"
    w.lib.sc_tag_set(0, 0x0777)
    w.sim.run(500)
    assert item_of(w, 0) is None and name(w, U1) == "!ACID"
    w.lib.fc_select(1)                                            # the mark is the selected track's
    w.sim.run(500)
    assert name(w, U1) == "ACID"
    w.lib.fc_select(0)
    set_machine(w, 0, 35)
    assert w.lib.sc_tag(0) == 0x1234 and item_of(w, 0) == "ACID" and name(w, U1) == "ACID"
    w.lib.sc_tag_set(0, 0)                                        # an untagged sound plays on any plugin
    w.sim.run(500)
    assert item_of(w, 0) == "ACID"


def pattern(w, kit, machine, tag):
    """a pattern takes the audio side to a kit; the UI is still at the one before"""
    w.lib.fc_play_kit(kit)
    w.lib.sc_heard_sound(0, machine, tag)


def ui_follows(w, kit, machine, tag):
    w.lib.sc_ui_kit(kit)
    w.lib.fc_kit_machine(0, machine)
    w.lib.sc_tag_set(0, tag)
    w.sim.run(1000)


def note(w, kit, machine, n=60):
    """the track's trig in that kit; what went out: whether TRACK OUT was shut ahead of it, and the notes"""
    mark = len(w.box.sent)
    w.lib.fc_copy_kit(0, kit)
    w.lib.fc_audio_machine(0, machine)
    w.lib.trk_block(1)
    w.lib.fc_blocks(1)
    w.lib.fc_voice(0, 0, 1, 100, 0, blk(1 << 8), n)
    w.sim.run(50)
    return shut(w, 0, mark), [m.note for m in w.box.of("TRIG", mark) if m.velocity]


@pytest.fixture
def plays(w):
    """playing: kit 0 has ACID, in U1, on BD; U2 is empty"""
    says(w, 0, PLAYS, plugin(1), tag=0x1234)
    says(w, 1, EMPTY, label="", name="")
    w.lib.xr_kit_ev(0, 2)
    set_machine(w, 0, 35)
    w.lib.fc_play(1)
    assert note(w, 0, 35)[1] == [60] and item_of(w, 0) == "ACID"
    return w


@pytest.mark.parametrize("machine,tag", [(35, 0x0777), (36, 0x0777), (36, 0)], ids=["another", "empty", "untagged"])
def test_a_pattern_change_to_a_silent_slot_and_back_is_right_from_the_first_note(plays, machine, tag):
    w = plays
    for _ in range(2):                                            # the second time the core has kept what it loaded
        pattern(w, 1, machine, tag)
        assert note(w, 1, machine)[0] is True                     # shut ahead of it
        assert note(w, 1, machine, 62)[0] is None                 # and once
        ui_follows(w, 1, machine, tag)
        assert item_of(w, 0) is None
        mark = len(w.box.sent)
        pattern(w, 0, 35, 0x1234)
        assert note(w, 0, 35, 64) == (False, [64])                # its routes had stayed: heard at once
        ui_follows(w, 0, 35, 0x1234)
        assert item_of(w, 0) == "ACID"
        assert not [m for m in w.box.sent[mark:] if m.name in ("ROUTE", "UNROUTE") and m.route < REC_ROUTE]


def test_the_last_note_rings_on_until_the_silent_slots_first(plays):
    w = plays
    mark = len(w.box.sent)
    pattern(w, 1, 36, 0)
    w.lib.fc_blocks(40)
    ui_follows(w, 1, 36, 0)
    assert shut(w, 0, mark) is None
    assert note(w, 1, 36)[0] is True


def test_a_silent_track_is_still_silent_after_a_replay_and_opens_when_its_slot_is_filled(w):
    says(w, 1, EMPTY, label="", name="")
    on(w, 0, PLAITS)
    set_machine(w, 0, 36)
    assert item_of(w, 0) is None
    mark = len(w.box.sent)
    w.pi.restart()
    w.sim.run(20_000)
    assert shut(w, 0, mark) is True
    assert item_of(w, 0) is None
    says(w, 1, PLAYS, plugin(1))
    assert item_of(w, 0) == "ACID" and shut(w, 0, mark) is False


# Stock's machine list, as measured in the emulator (2026-12-23): the setter runs at each move of the cursor; NO closes the list
# and puts the first machine back some ticks later, if the cursor is on another; YES closes it and calls nothing; GLOBAL
# closes it and leaves the machine.
YES, NO = 0x44, 0x45


def shows(w, up):
    w.lib.sc_machine_list(up)
    w.lib.fc_overlay(up)
    w.sim.run(500)


def list_opens(w):
    """on a sound made with ACID, whose slot now holds BASS"""
    says(w, 0, PLAYS, plugin(1), tag=0x1234)
    set_machine(w, 0, 35)
    says(w, 0, PLAYS, plugin(2), tag=0x0777, label="BASS", name="BASS")
    says(w, 1, PLAYS, plugin(3), tag=0x0111, label="KEYS", name="KEYS")
    assert w.lib.sc_tag(0) == 0x1234 and name(w, U1) == "!BASS"
    shows(w, 1)


def list_ends(w, key, back=None, after=0, hold=60):
    """the key that closes the list; stock sets the machine `back`, `after` ms later"""
    w.lib.sc_key(key, 1)
    w.lib.sc_machine_list(0)
    w.lib.fc_overlay(0)
    if back and not after:
        w.lib.sc_set_machine(0, back)
    w.sim.run(hold)
    w.lib.sc_key(key, 0)
    if back and after:
        w.sim.run(after)
        w.lib.sc_set_machine(0, back)
    w.sim.run(1000)


@pytest.mark.parametrize("after, hold", ((0, 60), (40, 60), (400, 60), (1200, 60), (40, 5000)))
@pytest.mark.parametrize("moves", ((36,), (36, 44), (36, 35, 36), (50,)))
def test_no_in_the_machine_list_leaves_the_fingerprint(w, moves, after, hold):
    list_opens(w)
    for m in moves:
        set_machine(w, 0, m)
    if moves[-1] == 36:
        assert item_of(w, 0) == "KEYS"                            # the one under the cursor is heard
    list_ends(w, NO, 35, after, hold)
    assert w.lib.sc_tag(0) == 0x1234 and name(w, U1) == "!BASS" and item_of(w, 0) is None
    w.sim.run(3000)
    set_machine(w, 0, 35)                                         # with no list open, as by CC 15: a choice
    assert w.lib.sc_tag(0) == 0x0777 and item_of(w, 0) == "BASS"


@pytest.mark.parametrize("moves", ((), (36, 35), (35,)))
def test_no_with_the_cursor_on_the_sounds_own_machine(w, moves):
    list_opens(w)
    for m in moves:
        set_machine(w, 0, m)
    assert w.lib.sc_tag(0) == 0x1234 and name(w, U1) == "!BASS"
    list_ends(w, NO)
    assert w.lib.sc_tag(0) == 0x1234 and item_of(w, 0) is None


@pytest.mark.parametrize("moves, tag, plays", (((), 0x0777, "BASS"), ((36, 35), 0x0777, "BASS"), ((36,), 0x0111, "KEYS")))
def test_yes_in_the_machine_list_takes_the_slots(w, moves, tag, plays):
    list_opens(w)
    for m in moves:
        set_machine(w, 0, m)
    list_ends(w, YES)
    assert w.lib.sc_tag(0) == tag and item_of(w, 0) == plays


def test_yes_on_another_machine_and_back_is_a_choice(w):
    list_opens(w)
    set_machine(w, 0, 44)
    list_ends(w, YES)
    shows(w, 1)
    set_machine(w, 0, 35)
    list_ends(w, YES)
    assert w.lib.sc_tag(0) == 0x0777


def test_a_list_left_on_another_slot_keeps_that_ones(w):
    list_opens(w)
    set_machine(w, 0, 36)
    shows(w, 0)                                                   # GLOBAL
    w.sim.run(3000)
    assert w.lib.sc_tag(0) == 0x0111 and item_of(w, 0) == "KEYS"
    set_machine(w, 0, 35)
    assert w.lib.sc_tag(0) == 0x0777


def test_a_second_list_starts_from_what_the_first_left(w):
    list_opens(w)
    set_machine(w, 0, 36)
    list_ends(w, YES)
    shows(w, 1)
    set_machine(w, 0, 35)
    list_ends(w, NO, 36, 40)
    assert w.lib.sc_tag(0) == 0x0111 and item_of(w, 0) == "KEYS"


def test_yes_and_no_in_another_menu_change_nothing(w):
    list_opens(w)
    shows(w, 0)
    w.lib.fc_overlay(1)
    for key in (YES, NO):
        w.lib.sc_key(key, 1)
        w.sim.run(60)
        w.lib.sc_key(key, 0)
        w.sim.run(500)
    assert w.lib.sc_tag(0) == 0x1234 and name(w, U1) == "!BASS"
    set_machine(w, 0, 36)                                         # the sound menu's MACHINE row: each step is a choice
    set_machine(w, 0, 35)
    assert w.lib.sc_tag(0) == 0x0777


def test_a_machine_under_the_cursor_is_not_told_to_library(w):
    list_opens(w)
    w.sim.run(6000)
    n = len(w.box.sent)
    set_machine(w, 0, 36)
    w.sim.run(8000)
    assert heard(w, "P", n) == []
    list_ends(w, NO, 35, 40)
    w.sim.run(8000)
    assert heard(w, "P", n) and all(p[2:6] == [1, 1, 0x1234 >> 7, 0x1234 & 0x7F] for p in heard(w, "P", n))


def test_a_053_sound_keeps_its_fingerprint_and_is_turned_round(w):
    snd, src = (ctypes.c_uint8 * 152)(), (ctypes.c_uint8 * 162)()
    word = lambda i: ctypes.c_uint16.from_buffer(snd, 0x14 + 2 * i)  # noqa: E731
    snd[104], src[0x7A], src[0x7B] = 37, 0x92, 0x34               # the top two bits are not the fingerprint's
    for k in range(8):
        word(9 + k).value = (k + 1) << 8
    w.lib.sc_adopt(1, snd, src, 0)
    assert snd[110] << 8 | snd[111] == 0x1234
    assert [word(9 + k).value >> 8 for k in range(8)] == [8, 1, 2, 3, 4, 5, 6, 7]
    snd[104], snd[110], snd[111] = 3, 0, 0                        # a stock machine's bytes are its own
    w.lib.sc_adopt(1, snd, src, 0)
    assert not snd[110] and not snd[111]


def test_what_the_sounds_use_is_told_sorted_and_counted(w):
    w.sim.run(5000)
    assert heard(w, "P")[-1][1:] == [0, 0]
    mark = len(w.box.sent)
    for i, (m, tag) in enumerate([(39, 5), (35, 0x1234), (36, 300), (35, 7), (35, 0x1234), (35, 0), (44, 9)]):
        w.lib.sc_pool_sound(i, m, tag)
    w.sim.run(4000)
    seq = heard(w, "P")[-1][0]
    said = heard(w, "P", mark)
    assert said[0][1:] == [0, 4, 1, 0, 7, 1, 1, 0x24, 0x34, 2, 2, 2, 44, 1, 5, 0, 5, 1]
    assert {s[0] for s in said} == {seq}
    w.lib.sc_pool_sound(3, 0, 0)
    w.sim.run(4000)
    assert heard(w, "P")[-1][0] == seq + 1 and heard(w, "P")[-1][2] == 3
    mark = len(w.box.sent)
    w.sim.run(16_000)                                             # the same again, every five seconds or so
    assert 2 <= len(heard(w, "P", mark)) <= 4


def test_more_than_sixteen_fingerprints_are_the_lowest_with_a_flag(w):
    w.sim.run(5000)
    for i in range(20):
        w.lib.sc_pool_sound(i, 35 + i % 5, 100 - i)
    w.sim.run(4000)
    s = heard(w, "P")[-1]
    got = [(s[3 + 4 * i], s[4 + 4 * i] << 7 | s[5 + 4 * i]) for i in range(16)]
    assert s[1:3] == [1, 16] and got == sorted((1 + i % 5, 100 - i) for i in range(20))[:16]


def test_a_new_projects_sounds_are_told_after_it_settled(w):
    w.lib.sc_pool_sound(0, 35, 9)
    w.sim.run(6000)
    mark = len(w.box.sent)
    w.lib.fc_project(0x77, b"OTHER")
    w.sim.run(400)
    assert not heard(w, "P", mark)
    w.sim.run(3000)
    assert heard(w, "P", mark)[0][1:] == [0, 1, 1, 0, 9, 1]


# --- the send FX ---------------------------------------------------------------------------------------------------------

def fx(w, slot, u, ms=1500):
    return play(w, slot, 19 + u, ms)                              # TYPE 64 + u as the kit keeps it


def user_part(w, slot):
    """the instance of a send FX's plugin, None while it has none"""
    got = [i for i, (key, part) in w.port.sess.inst.items() if key == (0, 31 + slot)]
    return got[0] if got else None


@pytest.mark.parametrize("slot", [0, 1])
def test_a_user_effect_plays_the_slots_bus_into_the_send_fx(w, slot):
    says(w, 6, PLAYS, plugin(1, ins=1), label="BBD", name="BBD")
    put(w, slot, P2, 77)
    inst = fx(w, slot, 1)
    user, ret = user_part(w, slot), w.lib.sc_ret_inst()
    assert inst != NONE14 and user is not None
    req = [m for m in w.box.of("REQUEST") if m.req == 31 + slot][-1]
    assert (req.rank, req.parts, req.least) == (10 + slot, 1, [1])
    r = USER_ROUTE + 3 * slot
    got = routes(w)
    assert [got[r + k] for k in range(3)] == [((1, ret, 4 + slot), (1, user, 0)), ((1, user, 0), (1, inst, 3)), ((1, user, 1), (1, inst, 4))]
    assert w.lib.sc_route(r, 3) == GAIN_UNITY
    assert params(w, inst)[-1].value[0] == UFX + 1
    assert (params(w, user)[-1].first, params(w, user)[-1].value) == (0, [77 << 7, 0, 0, 0])
    assert text(w, slot, TYPE) == "BBD"
    put(w, slot, P2, 5)
    w.sim.run(100)
    assert params(w, user)[-1].value[0] == 5 << 7


def test_leaving_a_user_effect_keeps_it_a_second_for_the_fade(w):
    says(w, 5, PLAYS, plugin(1, ins=1), label="BBD", name="BBD")
    inst = fx(w, 0, 0)
    assert user_part(w, 0) is not None
    assert play(w, 0, 1, 400) == inst and user_part(w, 0) is not None   # CHORUS
    w.sim.run(1500)
    assert user_part(w, 0) is None and w.lib.sc_sfx(0, 0) == inst
    assert not [r for r in routes(w) if r >= USER_ROUTE]


def test_one_user_effect_after_another(w):
    says(w, 5, PLAYS, plugin(1, ins=1), label="BBD", name="BBD")
    says(w, 6, PLAYS, plugin(2, ins=1), label="PHASER", name="PHASER")
    fx(w, 0, 0)
    fx(w, 0, 1)
    key, part = w.port.sess.inst[user_part(w, 0)]
    assert w.port.sess.items[w.port.sess.reqs[key].asked[part][0]].label == "PHASER"
    assert routes(w)[USER_ROUTE][1] == (1, user_part(w, 0), 0)


def test_the_type_list_has_the_filled_slots_and_marks_what_cannot_play(w):
    says(w, 6, PLAYS, plugin(1, ins=1), label="BBD", name="BBD")
    says(w, 8, GONE, label="", name="NIMBUS")
    k, seen = knob(0, TYPE), []
    for _ in range(13):
        seen.append(text(w, 0, TYPE).lstrip("!"))
        w.lib.sc_turn_knob(k, 256)
    assert seen[9:] == ["STUTTER", "BBD", "NIMBUS", "NIMBUS"]
    fx(w, 0, 3)
    assert text(w, 0, TYPE) == "!NIMBUS" and user_part(w, 0) is None
    fx(w, 0, 0)
    assert text(w, 0, TYPE) == "!UFX1" and user_part(w, 0) is None   # nothing in it
    fx(w, 0, 1)
    assert text(w, 0, TYPE) == "BBD" and user_part(w, 0) is not None


def test_a_user_effect_that_goes_and_comes_back(w):
    b = plugin(1, ins=1)
    says(w, 5, PLAYS, b, label="BBD", name="BBD")
    inst = fx(w, 0, 0)
    says(w, 5, GONE, label="", name="BBD")
    assert text(w, 0, TYPE) == "!BBD" and user_part(w, 0) is None and w.lib.sc_sfx(0, 0) == inst
    says(w, 5, PLAYS, b, label="BBD", name="BBD")
    assert text(w, 0, TYPE) == "BBD" and user_part(w, 0) is not None
    w.pi.restart()
    w.sim.run(20_000)
    assert text(w, 0, TYPE) == "BBD" and user_part(w, 0) is not None and len([r for r in routes(w) if r >= USER_ROUTE]) == 3
