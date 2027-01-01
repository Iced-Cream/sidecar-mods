# SPDX-License-Identifier: GPL-3.0-or-later
"""The names a list knob reads (box/row_names.c): asked for when a knob shows, in pieces, a bank at a time. Library's part is played by
the test. Flashed and on the +Drive."""
import ctypes

import pytest

from test_client import on, w  # noqa: F401
from test_samples import SMP
from test_recorder import to_library
from test_users import lib

SAMPLES, TABLES, INSTR, JUNO_LIST, FM_LIST = range(5)
JUNO, FM, WAVETABLE, GRANULAR, CHOP, MSAMP = 1, 3, 5, 8, 10, 11
ROWS = {1: "KICK", 2: "!SNARE", 127: "LAST ONE9"}


def says(w, lst, bank, rows, total=128, skip=()):  # noqa: F811
    """Library's answer, in its pieces"""
    row = 0
    while row < total:
        first, out = row, b""
        while row < total and len(out) + 10 <= 233:
            n = rows.get(row, "").encode()
            out, row = out + bytes([len(n)]) + n, row + 1
        if first not in skip:
            lib(w, *b"PE", lst, bank, total, first, row - first, *out, run=60)
        skip = skip if first not in skip else ()
    if not total:
        lib(w, *b"PE", lst, bank, 0, 0, 0, run=60)


@pytest.fixture
def t(w):  # noqa: F811
    for f in ("sc_smpl_text", "sc_mach_text"):
        getattr(w.lib, f).restype = ctypes.c_char_p
    w.lib.mi_tick(0)
    w.lib.fc_select(1)
    w.text = lambda m, k, row, bank=0: w.lib.sc_mach_text(m, k, row << 8 | bank << 5).decode()
    w.at = len(w.box.sent)
    return w


def asked(t):
    t.sim.run(120)
    got, t.at = [list(b) for b in to_library(t, b"PE", t.at)], len(t.box.sent)
    return got


@pytest.mark.parametrize("m, k, lst", [(GRANULAR, 1, SAMPLES), (CHOP, 1, SAMPLES), (WAVETABLE, 1, TABLES), (MSAMP, 1, INSTR)])
def test_a_list_knob_reads_its_rows_name(t, m, k, lst):
    assert t.text(m, k, 1, 2) == "C001" and asked(t) == [[lst, 2]]
    says(t, lst, 2, ROWS)
    assert [t.text(m, k, r, 2) for r in (0, 1, 2, 3, 127)] == ["OFF", "KICK", "!SNARE", "C003", "LAST ONE9"]
    assert asked(t) == []


def test_smp_reads_its_samples_name(t):
    t.lib.sc_set_machine(1, 45), t.sim.run(100), asked(t)         # DSP SAMPLE
    assert t.lib.sc_smpl_text(SMP, 1 << 8) == b"A001" and asked(t) == [[SAMPLES, 0]]
    says(t, SAMPLES, 0, ROWS)
    assert t.lib.sc_smpl_text(SMP, 1 << 8) == b"KICK"


def test_a_presets_name_is_read_and_a_list_past_its_end_is_its_last(t):
    assert (t.text(JUNO, 1, 9), t.text(FM, 1, 9)) == ("A22", "9") and asked(t) == [[JUNO_LIST, 0], [FM_LIST, 0]]
    says(t, JUNO_LIST, 0, {}, total=0)                            # the factory patches: the 106's buttons
    says(t, FM_LIST, 0, {0: "BRASS", 2: "E.PIANO 1"}, total=3)
    assert (t.text(JUNO, 1, 9), t.text(JUNO, 1, 127)) == ("A22", "B88")
    assert [t.text(FM, 1, v) for v in (0, 1, 2, 90)] == ["BRASS", "---", "E.PIANO 1", "E.PIANO 1"]


def test_a_change_is_asked_for_again_and_the_old_names_stay_meanwhile(t):
    t.text(CHOP, 1, 1), asked(t), says(t, SAMPLES, 0, ROWS)
    lib(t, *b"PS", 1 << TABLES | 1 << JUNO_LIST)
    t.text(CHOP, 1, 1)
    assert asked(t) == []
    lib(t, *b"PS", 1 << SAMPLES, run=20)
    assert t.text(CHOP, 1, 1) == "KICK" and asked(t) == [[SAMPLES, 0]]
    says(t, SAMPLES, 0, {1: "TOM"})
    assert (t.text(CHOP, 1, 1), t.text(CHOP, 1, 2)) == ("TOM", "A002")
    t.sim.run(5000)                                               # no knob shows it: not until one does
    lib(t, *b"PS", 1 << SAMPLES)
    assert asked(t) == [] and t.text(CHOP, 1, 1) == "TOM" and asked(t) == [[SAMPLES, 0]]


def test_a_lost_piece_is_asked_for_again(t):
    t.text(GRANULAR, 1, 1), asked(t)
    says(t, SAMPLES, 0, {r: f"ROW {r}" for r in range(1, 128)}, skip=(0,))
    assert t.text(GRANULAR, 1, 1) == "A001"
    for _ in range(40):
        t.text(GRANULAR, 1, 1), t.sim.run(100)
    assert asked(t) == [[SAMPLES, 0]]
    says(t, SAMPLES, 0, {r: f"ROW {r}" for r in range(1, 128)})
    assert t.text(GRANULAR, 1, 127) == "ROW 127"


def test_two_banks_are_kept(t):
    for bank in (0, 1):
        t.text(WAVETABLE, 1, 1, bank), asked(t), says(t, TABLES, bank, {1: f"T{bank}"})
    assert (t.text(WAVETABLE, 1, 1, 0), t.text(WAVETABLE, 1, 1, 1)) == ("T0", "T1") and asked(t) == []
    t.sim.run(100), t.text(WAVETABLE, 1, 1, 1), t.sim.run(100)
    assert t.text(WAVETABLE, 1, 1, 7) == "H001" and asked(t) == [[TABLES, 7]]
    assert t.text(WAVETABLE, 1, 1, 1) == "T1"


@pytest.mark.parametrize("d", [[9, 0, 1, 0, 1, 1, 65], [0, 9, 1, 0, 1, 1, 65], [0, 0, 200, 0, 1, 1, 65], [0, 0, 4, 2, 9, 1, 65],
                               [0, 0, 128, 0, 3, 200, 65], [0, 0, 128, 0, 30, 1, 65], [0, 0]])
def test_a_broken_answer_is_passed_over(t, d):
    t.text(GRANULAR, 1, 1), asked(t)
    lib(t, *b"PE", *d)
    assert t.text(GRANULAR, 1, 1) == "A001"
    says(t, SAMPLES, 0, ROWS)
    assert t.text(GRANULAR, 1, 1) == "KICK"
