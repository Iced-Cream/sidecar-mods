# SPDX-License-Identifier: GPL-3.0-or-later
"""DSP SAMPLE and SAMPLER (box/samples.c): their sixteen values to the services, their pages and names against 0.5.3's, and
the sample words as a track changes between a sample, the MIDI machine and these. Flashed and on the +Drive."""
import ctypes

import pytest

from test_client import REQ_GRANTED, SLOTS, blk, on, w  # noqa: F401
from test_midi import MIDI, STOCK, TRACK, name, sample_words
from test_play import p  # noqa: F401

DSPS, SAMPLER = 6, 7                                    # their places among the machines
FRESH = [64 << 8, 64 << 8, 0, 0, 0, 120 << 8, 0, 100 << 8]    # TUN FIN SMP MOD STA END LOP LEV: SMP OFF
SMP = 41


@pytest.fixture
def lib(p):  # noqa: F811
    for f in ("sc_smpl_label", "sc_smpl_text"):
        getattr(p.lib, f).restype = ctypes.c_char_p
    p.lib.mi_tick(0)
    p.lib.fc_select(TRACK)
    return p.lib


def test_the_pool_and_librarys_bytes_are_asked_for(w):  # noqa: F811
    assert w.lib.sc_samples() == 1                      # expander-core asks for BOX POOL while a mod says so
    assert w.lib.sc_lib_inv() == 16                     # XW_INV_BYTES: the pool's answers to Library arrive
    invites = w.box.of("INVITE")
    assert invites and invites[-1].req == 14


@pytest.mark.parametrize("machine", [DSPS, SAMPLER])
def test_a_trig_carries_the_sample_words(w, machine):  # noqa: F811
    on(w, 0, machine)
    assert w.lib.sc_req(0, 0) & REQ_GRANTED
    mark = len(w.box.sent)
    words = [(k + 1) << 8 for k in range(16)]
    words[10] = 5 << 8 | 2 << 5                         # row 5 of bank C
    w.lib.fc_voice(0, 0, 1, 100, 0, blk(*words), 60)
    t = w.box.of("TRIG", mark)[-1]
    got = dict(zip(t.param, t.value))
    want = {8 + k: words[8 + k] >> 1 for k in range(8)}
    if machine == DSPS:
        want |= {7: words[0] >> 1, **{k: words[k + 1] >> 1 for k in range(7)}}
    assert got == want
    index, frac = got[10] >> 7, got[10] & 127
    assert (index, frac >> 4) == (5, 2)                 # as row_of() in services/common/row_slots.h reads it
    assert w.lib.sc_muted(0) == 1                       # the Rytm's own sample stays silent


def test_the_pages_are_0_5_3s(lib):
    assert [lib.sc_src_id(45, k) for k in range(8)] == [SMP, 417, 418, 419, 439, 440, 420, 421]
    assert [lib.sc_src_id(43, k) for k in range(8)] == [41, 43, 44, 42, 39, 40, 45, 46]
    lib.mi_tick(0)                                      # once: ENG is not lost
    lib.sc_set_machine(TRACK, 45)
    for page in (4, 5):
        assert [lib.sc_smpl_id(page, k) for k in range(8)] == [39, 40, 42, 416, 43, 44, 45, 46]
    lib.sc_set_machine(TRACK, 43)
    assert [lib.sc_smpl_id(4, k) for k in range(8)] == [0] * 8
    lib.fc_select(TRACK + 1)
    assert lib.sc_smpl_id(4, 0) == -1 and lib.sc_smpl_label(SMP, None, 0) is None and lib.sc_smpl_text(SMP, 256) is None
    assert [lib.sc_knob(DSPS, k).decode() for k in range(8)] == ["LEV", "ENG", "STR", "BRI", "DMP", "MIX", "SEED", "TUN"]


MODES = {0: "STA END LOP", 1: "STA END LOP", 2: "STA END SLC", 3: "POS SIZ DNS", 4: "STA END SPD", 5: "STA DEC BRI", 6: "POS --- CYC"}


@pytest.mark.parametrize("zone", MODES)
def test_dsp_samples_mode_names_three_knobs(lib, zone):
    lib.sc_set_machine(TRACK, 45)
    value = (zone * 128 + 6) // 7 << 8                  # the zone's first value
    lib.core_param_set(TRACK, 20, value, 0)
    assert lib.sc_smpl_text(42, value).decode() == ["ONE", "LOOP", "SLICE", "GRAIN", "STRCH", "PLUCK", "WAVE"][zone]
    assert [lib.sc_smpl_label(i, None, 0).decode() for i in (43, 44, 45)] == MODES[zone].split()
    assert [lib.sc_smpl_label(i, None, 1).decode() for i in (43, 44, 45)] == MODES[0].split()   # an LFO's list


def test_the_other_values_read_as_0_5_3s(lib):
    lib.sc_set_machine(TRACK, 45)
    text = lambda i, v: lib.sc_smpl_text(i, v).decode()  # noqa: E731
    assert [text(SMP, v) for v in (0, 7 << 5, 1 << 8, 127 << 8 | 7 << 5)] == ["OFF", "OFF", "A001", "H127"]
    assert (lib.sc_smpl_face(SMP, 1) & 0xFF1F, lib.sc_smpl_face(44, 1), lib.sc_smpl_face(44, 2)) == (0x7F00, 120 << 8, 120 << 8)
    lib.sc_set_machine(TRACK, 43)
    assert [text(42, (z * 128 + 8) // 9 << 8) for z in range(9)] == \
        ["FWD", "REV", "FLP", "RLP", "SLICE", "GRAIN", "STRCH", "PLUCK", "WAVE"]
    assert (text(45, 0), text(45, 1 << 8)) == ("OFF", "1")
    assert [lib.sc_smpl_label(i, None, 0).decode() for i in range(39, 47)] == \
        ["TUNE", "FINE", "SMP", "PLAY", "STRT", "END", "LOOP", "LEV"]


def test_the_words_change_hands_with_the_machine(p, lib):  # noqa: F811
    mine = [70 << 8, 60 << 8, 5 << 8, 1 << 8, 2 << 8, 90 << 8, 1 << 8, 80 << 8]
    name(p, b"KICK")
    lib.sc_set_machine(TRACK, 3)
    sample_words(p, mine)
    lib.sc_set_machine(TRACK, 45)
    assert sample_words(p) == FRESH                     # not the project's sample slot 5 as row 5
    row = [64 << 8, 64 << 8, 9 << 8 | 1 << 5] + FRESH[3:]
    sample_words(p, row)
    n = lib.fc_sets()
    lib.sc_set_machine(TRACK, 43)                       # the other of the two: the sample stays, as on 0.5.3
    assert sample_words(p) == row and lib.fc_sets() == n
    lib.sc_set_machine(TRACK, MIDI)
    assert sample_words(p) == [0] * 8
    lib.sc_set_machine(TRACK, 45)
    assert sample_words(p) == row
    lib.sc_set_machine(TRACK, 4)
    assert sample_words(p) == mine and mine != STOCK


def test_smp_is_no_slot_of_the_projects(p, lib):  # noqa: F811
    lib.sc_set_machine(TRACK, 3)
    sample_words(p, [1 << 8] * 8)
    lib.sc_list_open(TRACK, 5)
    lib.sc_set_machine(TRACK, 45)                       # its list, left open, closes as NO does, ahead of the swap
    assert lib.sc_list_track() == -1 and sample_words(p) == FRESH
    assert lib.sc_midi_no_list(SMP) == 1
    lib.sc_list_open(TRACK, 5)
    lib.mi_tick(0)
    assert lib.sc_list_track() == -1 and sample_words(p) == FRESH
    snd = (ctypes.c_uint8 * 152)()
    for slot, own in ((45, 1), (43, 1), (44, 1), (41, 0), (3, 0)):
        snd[104] = slot
        assert lib.mi_no_sample(snd) == own


@pytest.mark.parametrize("machine", [45, 43])
def test_smp_stays_in_its_bank_at_both_ends(lib, machine):
    lib.sc_set_machine(TRACK, machine)
    for bank in (0, 2, 7):
        lib.core_param_set(TRACK, 19, 5 << 8 | bank << 5, 0)
        assert (lib.sc_smpl_face(SMP, 3), lib.sc_smpl_face(SMP, 1)) == (bank << 5, 127 << 8 | bank << 5)


def test_a_saved_lock_keeps_the_bank_only_on_these_machines_and_on_wavetables_table(lib):
    assert lib.sc_fine(430) == 1 and lib.sc_fine(431) == 0
    for machine, fine in ((45, 1), (0, 0), (43, 1), (MIDI, 0)):
        lib.sc_set_machine(TRACK, machine)
        lib.mi_tick(0)
        assert lib.sc_fine(SMP) == fine


@pytest.mark.parametrize("machine,index,param", [(DSPS, 19, 10), (SAMPLER, 19, 10), (5, 10, 0)])
def test_what_names_a_row_or_a_table_goes_out_without_the_glide(w, machine, index, param):  # noqa: F811
    on(w, 0, machine)
    words = [0x0990] * 16
    w.lib.fc_glide(0, index, 0x0A00, 0x0990)
    mark = len(w.box.sent)
    w.lib.fc_voice(0, 0, 1, 100, 0, blk(*words), 60)
    t = w.box.of("TRIG", mark)[-1]
    got = dict(zip(t.param, t.value))
    assert got.pop(param) == 0x0A00 >> 1 and set(got.values()) == {0x0990 >> 1}


def test_wavetables_table_stays_in_its_bank_at_both_ends(lib):
    lib.sc_set_machine(TRACK, SLOTS[5])
    for bank in (0, 2, 7):
        lib.core_param_set(TRACK, 10, 5 << 8 | bank << 5, 0)
        assert (lib.sc_mach_face(5, 1, 0), lib.sc_mach_face(5, 1, 1)) == (bank << 5, 127 << 8 | bank << 5)
    assert lib.sc_mach_face(5, 2, 0) == -1
