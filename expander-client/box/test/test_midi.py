# SPDX-License-Identifier: GPL-3.0-or-later
"""The MIDI machine (box/midi.c): what Play is told of its tracks, trigs and values, and its knobs. The service's part is
played by the test. Flashed and on the +Drive."""
import ctypes

import pytest

from test_client import w  # noqa: F401
from test_play import p, told, tracks  # noqa: F401

MIDI = 50
TRACK, VOICE = 1, 2                                     # SD
OFF = [32, 0, 0, 0, 0, 0, 0, 0] + [0] * 8               # DST DIN, the rest OFF


def words(values):
    """the sound's words 9..24 for P1..P16"""
    v = [x << 8 for x in values]
    return (ctypes.c_uint16 * 16)(v[7], *v[:7], *v[8:])


def wire(values):
    return [b for x in values for b in (x, 0)]


def block(w, values=OFF, note=60, vel=0, seq=1, rel=0, track=TRACK):  # noqa: F811
    w.lib.sc_midi(VOICE, track, note, vel, seq, rel, words(values))


def set_all(w, values):  # noqa: F811
    """P1..P16 as last set, by knobs or a kit"""
    for k, v in enumerate(values):
        w.lib.core_param_set(TRACK, 9 + ((k + 1) % 8 if k < 8 else k), v << 8, 0)


@pytest.fixture
def m(p):  # noqa: F811
    p.lib.sc_midi_text.restype = p.lib.sc_midi_face.restype = ctypes.c_char_p
    p.lib.sc_set_machine(TRACK, MIDI)
    p.sim.run(1000)
    return p


def test_play_is_told_which_tracks_are_midi(p):
    mark = len(p.box.sent)
    p.lib.sc_set_machine(TRACK, MIDI)
    p.lib.sc_set_machine(8, MIDI)
    p.sim.run(400)
    assert told(p, mark, 0x33)[-1] == [127, 2] + [127] * 6 + [4] + [127] * 3 + [2, 2]    # the voices; bits 1 and 8
    p.lib.sc_set_machine(8, 0)
    p.sim.run(400)
    assert told(p, mark, 0x33)[-1][-2:] == [0, 2]


def test_the_rytms_clock_goes_to_play_while_a_track_is_midi(p, monkeypatch):
    """A second note route of the box's own port, for its real-time bytes alone (channel 7E): a stopped project without the machine
    has no 24 messages a beat."""
    from sim.pi import Pi
    monkeypatch.setattr(Pi, "_on_note_unroute", lambda *a: None, raising=False)

    def real(mark=0):
        return [(m.name, m.route) + ((m.src, m.chan, m.inst) if m.name == "NOTE_ROUTE" else ()) for m in p.box.sent[mark:]
                if m.name in ("NOTE_ROUTE", "NOTE_UNROUTE") and m.owner == p.lib.sc_place() and m.route == 3]
    p.sim.run(400)
    assert real() == []
    p.lib.sc_set_machine(TRACK, MIDI)
    p.sim.run(400)
    assert real() == [("NOTE_ROUTE", 3, 125, 0x7E, p.lib.sc_play(1))]
    mark = len(p.box.sent)
    p.lib.sc_set_machine(8, MIDI)
    p.lib.sc_set_machine(TRACK, 0)
    p.sim.run(400)
    assert real(mark) == []
    p.lib.sc_set_machine(8, 0)
    p.sim.run(400)
    assert real(mark) == [("NOTE_UNROUTE", 3)]


def test_a_new_midi_track_starts_with_its_ccs_off_and_quiet(p):
    p.lib.sc_set_machine(TRACK, MIDI)
    assert (p.lib.fc_last_set(0), p.lib.fc_last_set(1), p.lib.fc_last_set(2)) == (TRACK, 24, 0)
    n = p.lib.fc_sets()
    mark = len(p.box.sent)
    block(p, OFF[:15] + [100])                                            # the sample's LEV, still there
    p.sim.run(100)
    block(p, OFF[:15] + [100])
    assert not told(p, mark, 0x43)
    p.sim.run(500)
    block(p)
    assert told(p, mark, 0x43) == [[TRACK, *wire(OFF)]]
    p.lib.sc_set_machine(TRACK, MIDI)                                     # set to what it is: its values stay
    assert p.lib.fc_sets() == n


STOCK = [64 << 8, 64 << 8, 0, 0, 0, 120 << 8, 0, 100 << 8]    # TUN FIN SMP BR STA END LOP LEV


def sample_words(p, values=None):
    """words 17..24 as last set; the sound's own words don't have them yet, as on the box up to a second after a set"""
    if values is None:
        return [p.lib.core_param_value(TRACK, 17 + k) for k in range(8)]
    for k, v in enumerate(values):
        p.lib.core_param_set(TRACK, 17 + k, v, 0)


def name(p, text):
    p.lib.sc_track_sound.restype = ctypes.c_void_p
    ctypes.memmove(p.lib.sc_track_sound(TRACK) + 4, text.ljust(16, b"\0"), 16)


def test_a_track_that_leaves_gets_its_sample_knobs_back(p):
    mine = [70 << 8, 60 << 8, 5 << 8, 1 << 8, 2 << 8, 90 << 8, 1 << 8, (80 << 8) + 128]
    name(p, b"KICK")
    p.lib.sc_set_machine(TRACK, 3)
    n = p.lib.fc_sets()
    p.lib.sc_set_machine(TRACK, 4)                                        # between stock's machines nothing is set
    assert p.lib.fc_sets() == n
    sample_words(p, mine)
    p.lib.sc_set_machine(TRACK, MIDI)
    assert sample_words(p) == [0] * 8
    vals = [k << 8 for k in range(1, 9)]
    sample_words(p, vals)
    p.lib.sc_set_machine(TRACK, MIDI)                                     # again: what is kept stays
    p.lib.sc_set_machine(TRACK, 4)
    assert sample_words(p) == mine
    for _ in range(3):                                                    # the machine list's cursor, and NO
        p.lib.sc_set_machine(TRACK, MIDI)
        assert sample_words(p) == vals
        p.lib.sc_set_machine(TRACK, 3)
        assert sample_words(p) == mine


@pytest.mark.parametrize("change", ["another sound", "another project", "kit loaded", "kit reloaded"])
def test_another_sounds_knobs_are_not_given(p, change):
    name(p, b"KICK")
    p.lib.sc_set_machine(TRACK, 3)
    sample_words(p, [7 << 8] * 8)
    p.lib.sc_set_machine(TRACK, MIDI)
    if change == "another sound":
        name(p, b"SNARE")
    elif change == "another project":
        p.lib.mi_project(1)
    else:
        p.lib.mi_kit(0, 1)
        p.lib.mi_kit(0, 1 if change == "kit loaded" else 4)
    p.lib.sc_set_machine(TRACK, 3)
    assert sample_words(p) == STOCK


def test_a_pattern_with_another_kit_drops_nothing(p):
    name(p, b"KICK")
    p.lib.sc_set_machine(TRACK, 3)
    sample_words(p, [7 << 8] * 8)
    p.lib.sc_set_machine(TRACK, MIDI)
    kit, other = 0, 200                                                   # the stand-in has one kit
    for k in (kit, other, kit):
        p.lib.mi_kit(k, 1)
    p.lib.mi_kit(other, 4)
    p.lib.sc_set_machine(TRACK, 3)
    assert sample_words(p) == [7 << 8] * 8


def test_an_open_sample_list_closes_as_the_track_goes_on_the_machine(p):
    p.lib.sc_set_machine(TRACK, 3)
    sample_words(p, [70 << 8, 60 << 8, 9 << 8] + [1 << 8] * 5)
    p.lib.sc_list_open(TRACK, 5)                                          # opened on 5, turned to 9
    p.lib.sc_set_machine(TRACK, 4)
    assert p.lib.sc_list_track() == TRACK                                 # between stock's machines it is stock's
    p.lib.sc_set_machine(TRACK + 1, MIDI)
    assert p.lib.sc_list_track() == TRACK                                 # another track's stays
    p.lib.sc_set_machine(TRACK, MIDI)
    assert p.lib.sc_list_track() == -1 and sample_words(p) == [0] * 8
    p.lib.sc_set_machine(TRACK, 3)
    assert sample_words(p)[:3] == [70 << 8, 60 << 8, 5 << 8]


def test_an_open_sample_list_over_a_midi_sound_that_came_writes_nothing(p):
    p.lib.sc_set_machine(TRACK, MIDI)
    vals = [k << 8 for k in range(1, 9)]
    sample_words(p, vals)
    p.lib.sc_list_open(TRACK, 5)
    p.lib.fc_select(TRACK + 1)
    p.lib.mi_tick(0)
    assert p.lib.sc_list_track() == TRACK                                 # stock closes it for another track itself
    p.lib.fc_select(TRACK)
    p.lib.mi_tick(0)
    assert p.lib.sc_list_track() == -1 and sample_words(p) == vals


def test_only_midi_sounds_keep_no_sample_reference(p):
    """or loading one would move VAL3 to the slot the sample has then"""
    snd = (ctypes.c_uint8 * 152)()
    snd[104] = MIDI
    assert p.lib.mi_no_sample(snd) == 1
    snd[104] = 3
    assert p.lib.mi_no_sample(snd) == 0


def test_a_trig_carries_its_values_and_its_release_ends_it(m):
    block(m)
    mark = len(m.box.sent)
    v = [96, 17, 1, 2, 3, 64, 5, 6] + list(range(10, 18))
    block(m, v, 50, 99)
    assert told(m, mark, 0x44) == [[TRACK, 50, 99, 0, *wire(v)]]
    block(m, v, rel=1)
    assert told(m, mark, 0x11) == [[TRACK]]
    block(m, v, 51, 80, seq=0)
    assert told(m, mark, 0x44)[-1][:4] == [TRACK, 51, 80, 1]              # a pad
    assert not told(m, mark, 0x04) and m.lib.sc_muted(VOICE) == 1


def test_values_go_as_they_change_with_a_gap(m):
    block(m)
    for _ in range(20):
        block(m)
    mark = len(m.box.sent)
    for k in range(1, 11):
        block(m, OFF[:7] + [k] + OFF[8:])
    assert [b[1 + 14] for b in told(m, mark, 0x43)] == [1]
    for _ in range(16):
        block(m, OFF[:7] + [10] + OFF[8:])
    assert [b[1 + 14] for b in told(m, mark, 0x43)] == [1, 10]            # the newest one


def test_a_pad_on_a_track_play_sequences_goes_as_a_note(m):
    tracks(m, 1 << TRACK)
    block(m)
    mark = len(m.box.sent)
    block(m, OFF, 62, 70, seq=0)
    block(m, OFF, rel=1, seq=0)
    assert told(m, mark, 0x10) == [[TRACK, 62, 70], [TRACK, 62, 0]]


def test_a_full_link_loses_no_trig(m):
    block(m)
    mark = len(m.box.sent)
    m.lib.fc_refuse(1)
    block(m, OFF, 50, 99)
    m.lib.fc_refuse(0)
    block(m)
    assert [b[1:4] for b in told(m, mark, 0x44)] == [[50, 99, 0]]


def test_without_play_nothing_is_sent_or_kept(m):
    m.lib.fc_port(0)
    m.sim.run(200)
    mark = len(m.box.sent)
    block(m, OFF, 50, 99)
    assert not told(m, mark, 0x44)


def test_the_knobs_read_as_on_0_5_3(m):
    def src(k, *vs):
        return [m.lib.sc_midi_text(0, k, v << 8).decode() for v in vs]
    assert src(1, 0, 32, 64, 127) == ["OFF", "DIN", "USBC", "USBA"]
    assert src(2, 0, 8, 127) == ["1", "2", "16"]
    assert src(3, 0, 1, 127) == src(4, 0, 1, 127) == ["OFF", "0", "126"]
    assert src(5, 0, 1, 127) == ["OFF", "1", "127"]
    assert src(6, 0, 1, 64, 127) == ["OFF", "-63", "0", "+63"]
    assert src(7, 0, 1, 127) == src(0, 0, 1, 127) == ["OFF", "0", "127"]
    m.lib.fc_select(TRACK)
    assert [m.lib.sc_midi_face(k).decode() for k in (0, 3, 4, 7)] == ["VAL1", "VAL4", "SEL1", "SEL4"]
    assert [m.lib.sc_midi_text(1, k, 5 << 8).decode() for k in (0, 4)] == ["5", "4"]
    assert [[m.lib.sc_midi_knob(p, k) for k in range(8)] for p in (4, 5)] == [list(range(39, 47))] * 2
    assert [i for i in range(469) if m.lib.sc_midi_no_list(i)] == [41]          # SMP's record: VAL3 opens no list
    m.lib.fc_select(0)
    assert not any(m.lib.sc_midi_knob(p, k) for p in (4, 5) for k in range(8)) and not m.lib.sc_midi_no_list(41)
    assert m.lib.sc_midi_face(0) == m.lib.sc_midi_text(1, 0, 5 << 8) == b""     # stock's on another track


def test_all_eight_knobs_ask_for_records(m):
    """slot 50 has none for PROG and PB: named knobs and the flag are how core-ar2 lends them"""
    assert m.lib.sc_midi_entry(8) == MIDI
    assert m.lib.sc_midi_entry(9) & 0x10 and m.lib.sc_midi_entry(9) & 0x01 and m.lib.sc_midi_entry(9) & 0x04
    assert all(m.lib.sc_midi_entry(k) for k in range(8))


def test_program_and_pitch_bend_reach_play_alone(m):
    block(m)
    for _ in range(20):
        block(m)
    mark = len(m.box.sent)
    v = OFF[:4] + [12, 90] + OFF[6:]
    block(m, v)
    assert told(m, mark, 0x43) == [[TRACK, *wire(v)]]


def test_a_0_5_3_sounds_values_turn_round_with_the_others(m):
    snd = (ctypes.c_uint8 * 152)()
    snd[104] = MIDI
    for k in range(8):
        snd[0x14 + 2 * (9 + k)] = k + 1                                   # P1..P8 at 9..16
    m.lib.sc_adopt(1, snd, None, 0)
    assert [snd[0x14 + 2 * (9 + k)] for k in range(8)] == [8, 1, 2, 3, 4, 5, 6, 7]


def test_a_track_play_plays_gives_its_values_with_no_trig(m):
    """the voice's code runs from its first trig after power-on only"""
    mark = len(m.box.sent)
    one, two = [32, 4] + [0] * 14, [32, 6] + [0] * 13 + [9]
    set_all(m, one)
    m.sim.run(300)
    assert not told(m, mark, 0x43)                                        # the Rytm's own trigs will say them
    tracks(m, mask=1 << TRACK)
    m.sim.run(300)
    assert told(m, mark, 0x43) == [[TRACK, *wire(one)]]                   # once
    set_all(m, two)
    m.sim.run(300)
    assert told(m, mark, 0x43)[1:] == [[TRACK, *wire(two)]]
    for _ in range(40):                                                   # a trig: the voice's code runs, and says its own once
        block(m, two)
        m.lib.sc_blocks_midi(1)
    assert told(m, mark, 0x43)[2:] == [[TRACK, *wire(two)]]


def test_a_new_kits_values_go_before_its_first_trig(m):
    """the voice's code still has the kit's before, and says them again only when a trig has brought the new ones"""
    old, new = [32, 1] + [0] * 14, [32, 2] + [0] * 14
    set_all(m, old)
    tracks(m, mask=1 << TRACK)
    m.sim.run(300)
    block(m, old)
    mark = len(m.box.sent)
    set_all(m, new)
    m.lib.fc_play_kit(1)
    for _ in range(300):
        block(m, old)
        m.sim.run(1)
    assert told(m, mark, 0x43) == [[TRACK, *wire(new)]]
    m.lib.fc_copy_kit(TRACK, 1)
    m.sim.run(20)
    for _ in range(40):
        block(m, new)
        m.lib.sc_blocks_midi(1)
    assert told(m, mark, 0x43)[1:] == [[TRACK, *wire(new)]]
