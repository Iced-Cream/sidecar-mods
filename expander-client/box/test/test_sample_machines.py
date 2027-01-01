# SPDX-License-Identifier: GPL-3.0-or-later
"""GRANULAR, LIVE IN, CHOP and MULTISAMPLE, and PLAITS', WAVETABLE's and MD's second pages (box/samples.c, sidecar.c): their two pages, defaults and texts against 0.5.3's
own tables (mods/0026-remote-ui/rui.c), their sixteen values to the services, and the inputs of the two that hear the Rytm.
Flashed and on the +Drive."""
import ctypes
import re
from pathlib import Path

import pytest

from test_client import GAIN_UNITY, REC_ROUTE, REQ_GRANTED, SLOTS, blk, on, w  # noqa: F401
from test_midi import MIDI, TRACK, sample_words
from test_play import p, told  # noqa: F401

GRANULAR, LIVEIN, CHOP, MSAMP = 8, 9, 10, 11            # their places among the machines
TABLES = {GRANULAR: ("cu_grk", "cu_grp2k"), LIVEIN: ("cu_lik", "cu_lip2k"), CHOP: ("cu_cpk", "cu_cpp2k"), MSAMP: ("cu_srck", "cu_p2k")}
FM = 3                                                  # 6-OP FM: MULTISAMPLE's second page, its chord alone
PLAITS, MD, WAVETABLE = 0, 4, 5
SECOND = {**{m: names[1] for m, names in TABLES.items()}, FM: "cu_p2k", WAVETABLE: "cu_wtp2k", PLAITS: None, MD: None}
SHOWN = {LIVEIN: [0], FM: [None] * 4 + [4, 5, 6, 7], MD: [0, 1, 2], PLAITS: [3, 4, 0, 2, 1, 5, 6, 7]}   # the word on each knob
SMPL = 39                                               # stock's records of the sample page
SHARE = 0x0020                                          # CORE_MACHINE_SHARE
MODS = Path(__file__).resolve().parents[3] / "mods"
RUI = (MODS / "0026-remote-ui" / "rui.c").read_text()
EXT = (MODS / "0021-ext" / "ext.c").read_text()
MDT = (Path(__file__).resolve().parents[2] / "upstream" / "engines" / "MDKit" / "glue" / "md_tables.h").read_text()


def table(name):
    """0.5.3's struct cu_knob list: long name, label, look, text kind, default, steps"""
    row = r'\{"([^"]+)",\s*"([^"]+)",\s*CU_(\w+),\s*(\d+),\s*(\d+),\s*(\w+)\}'
    body = re.search(rf"cu_knob {name}\[8\] = \{{(.*?)\}};", RUI, re.S).group(1) + "}"
    chord = re.search(r"#define CU_CHORD(.*?)\n/\*", RUI, re.S).group(1)
    rows = re.findall(row, body.replace("CU_CHORD", chord))
    assert len(rows) == 8, name
    return [(a, b, look, int(kind), int(d), 0xB80 if s == "CU_BANKED" else int(s, 0)) for a, b, look, kind, d, s in rows]


def strings(name):
    return re.findall(r'"([^"]*)"', re.search(rf"{name}\[[^=]*= \{{(.*?)\}};", MDT, re.S).group(1))


DRUMS = strings("mdt_type_names")                       # FM's eight, PI's nine, TRX's thirteen
LABELS = [[(t[2 * k], t[2 * k + 1]) for k in range(8)] for t in (lambda s: [s[i:i + 16] for i in range(0, len(s), 16)])(strings("mdt_label"))]
ENGINES = [("FM", 0, 8), ("PI", 8, 9), ("TRX", 17, 13)]


def rows(m):
    """a second page's knobs in the words' order, as table() has them. PLAITS' are 0021's own records, MD's its host's labels"""
    if m == PLAITS:
        text = lambda c, n: re.search(rf'ext_{c}{n}\[\] EXT3 = "([^"]+)"', EXT).group(1)
        looks = ["BIPOLAR", "BIPOLAR", "DIAL", "DIAL", "DIAL", "DIAL", "DIAL", "LEVEL"]
        return [(text("n", 9 + k), text("s", 9 + k), looks[k], 0, d, 0) for k, d in enumerate([64, 64, 0, 0, 0, 120, 0, 100])]
    if m == MD:
        return [("Engine", "ENG", "DIAL", 99, 0, 0x103), ("Type", "TYPE", "DIAL", 98, 0, 0x108), ("Level", "LEV", "DIAL", 0, 100, 0)] + [("-", "-", "DIAL", 0, 0, 0)] * 5
    return table(SECOND[m])


def words(name):
    return re.findall(r'"([^"]*)"', re.search(rf"cu_{name}\[\d+\]\[\d+\] = \{{(.*?)\}};", RUI, re.S).group(1))


def signed(v):
    return f"+{v}" if v > 0 else str(v)


def reads(kind, value):
    """0.5.3's cu_text for a value (8.8), with no names from the pool; None: the look's own"""
    v, zone = value >> 8, lambda name, n: words(name)[v * n >> 7]
    if kind in (9, 12):
        return f"{'ABCDEFGH'[value >> 5 & 7]}{v:03}" if v else "OFF"
    if kind == 17:
        return signed(((v - 64) * 48 + 63) // 126 if v >= 64 else -(((64 - v) * 48 + 63) // 126))
    return {0: lambda: None, 1: lambda: "ON" if v >= 64 else "OFF", 2: lambda: zone("loop", 3), 3: lambda: words("chd")[v if v < 16 else 0],
            4: lambda: f"INV{v if v < 4 else 0}", 5: lambda: f"SPR{v if v < 3 else 0}", 6: lambda: str(v) if 1 <= v <= 6 else "AUTO",
            8: lambda: zone("win", 4), 10: lambda: str(v * 99 // 119) if v < 120 else "FRZ", 11: lambda: words("anim")[v >> 4] if v else "OFF",
            13: lambda: zone("inpt", 4), 14: lambda: zone("mon", 2), 15: lambda: f"{-80 + ((v - 1) * 60 + 63) // 126}DB" if v else "OFF",
            16: lambda: str(v // 2 + 1), 18: lambda: f"{(v * 100 + 63) // 127}%", 19: lambda: str(v) if v else "OFF",
            20: lambda: f"X{(v >> 3) + 1}" if v >> 3 else "SLC", 22: lambda: zone("tape", 4), 23: lambda: zone("dir", 3),
            24: lambda: zone("cloop", 4), 25: lambda: str(v) if v else "SLC",
            34: lambda: zone("ftyp", 8), 99: lambda: ENGINES[v * 3 >> 7][0], 98: lambda: DRUMS[v * 8 >> 7],
            26: lambda: "HOLD" if v == 127 else str(v) if v else "SLC"}[kind]()


@pytest.fixture
def lib(p):  # noqa: F811
    for f in ("sc_smpl_label", "sc_smpl_text", "sc_smpl_name", "sc_mach_name", "sc_mach_text", "sc_mach_face_text"):
        getattr(p.lib, f).restype = ctypes.c_char_p
    p.lib.mi_tick(0)
    p.lib.fc_select(TRACK)
    return p.lib


# --- the pages ------------------------------------------------------------------------------------------------------------

@pytest.mark.parametrize("m", TABLES)
def test_the_src_page_is_0_5_3s(lib, m):
    lib.sc_set_machine(TRACK, SLOTS[m])
    assert lib.sc_entry(m, 4) & SHARE                               # no records of its own: core-ar2's shared set
    for n, (name, label, look, kind, default, steps) in enumerate(table(TABLES[m][0])):
        k = (n + 1) & 7                                             # knobs[0] is P8
        assert (lib.sc_mach_name(m, k).decode(), lib.sc_knob(m, k).decode()) == (name, label)
        assert (lib.sc_mach_knob(m, k, 0), lib.sc_mach_knob(m, k, 3)) == (default, 127), label
        banked = steps == 0xB80
        assert lib.sc_mach_knob(m, k, 2) == banked, label            # a saved lock keeps the bank
        want = 41 if banked or steps & 0x100 and steps < 0x110 else {"BIPOLAR": 40, "LEVEL": 101, "DIAL": 103}[look]
        assert lib.sc_mach_knob(m, k, 1) == want, label
        for v in [v << 8 | b << 5 for v in range(128) for b in ((0, 7) if banked else (0,))]:
            assert (lib.sc_mach_text(m, k, v) or b"?").decode() == (reads(kind, v) or "?"), (label, v)


@pytest.mark.parametrize("m", SECOND)
def test_the_smpl_page_is_0_5_3s_second_page(lib, m):
    lib.sc_set_machine(TRACK, SLOTS[m])
    shown = SHOWN.get(m, range(8))
    for page in (4, 5):
        assert [lib.sc_smpl_id(page, k) for k in range(8)] == [0 if w is None else SMPL + w for w in [*shown, *[None] * 8][:8]]
    for k, (name, label, look, kind, default, steps) in enumerate(rows(m)):
        if m == FM and k not in shown:                              # stock's sample knobs in 0.5.3, not heard
            continue
        i, end = SMPL + k, (steps & 0xFF) - 1 if steps & 0x400 else 127
        assert (lib.sc_smpl_name(i).decode(), lib.sc_smpl_label(i, None, 0).decode()) == (name, label)
        assert (lib.sc_smpl_face(i, 3), lib.sc_smpl_face(i, 1), lib.sc_smpl_face(i, 2)) == (0, end << 8, default << 8), label
        assert lib.sc_smpl_face(i, 0) == (41 if steps or label == "ANIM" else {"BIPOLAR": 40, "LEVEL": 101}.get(look, 410)), label
        for v in range(end + 1):
            plain = signed(v - 64) if look == "BIPOLAR" else str(v)
            assert lib.sc_smpl_text(i, v << 8).decode() == (reads(kind, v << 8) or plain), (label, v)
    lib.fc_select(TRACK + 1)
    assert lib.sc_smpl_id(4, 0) == -1 and lib.sc_smpl_label(SMPL, None, 0) is None and lib.sc_smpl_text(SMPL, 256) is None


@pytest.mark.parametrize("m,index", [(GRANULAR, 10), (CHOP, 10), (MSAMP, 10), (WAVETABLE, 10)])
def test_the_row_stays_in_its_bank_at_both_ends(lib, m, index):
    lib.sc_set_machine(TRACK, SLOTS[m])
    for bank in (0, 2, 7):
        lib.core_param_set(TRACK, index, 5 << 8 | bank << 5, 0)
        assert (lib.sc_mach_face(m, 1, 0), lib.sc_mach_face(m, 1, 1)) == (bank << 5, 127 << 8 | bank << 5)
    assert lib.sc_mach_face(m, 2, 0) == -1


def test_table_b_stays_in_its_bank_too(lib):
    lib.sc_set_machine(TRACK, SLOTS[WAVETABLE])
    for bank in (0, 2, 7):
        lib.core_param_set(TRACK, 21, 5 << 8 | bank << 5, 0)
        assert (lib.sc_smpl_face(SMPL + 4, 3), lib.sc_smpl_face(SMPL + 4, 1)) == (bank << 5, 127 << 8 | bank << 5)
        assert lib.sc_smpl_text(SMPL + 4, 5 << 8 | bank << 5).decode() == f"{'ABCDEFGH'[bank]}005"


@pytest.mark.parametrize("m,first", [(GRANULAR, 10 << 8), (CHOP, 10 << 8), (MSAMP, 0)])
def test_a_machine_starts_in_bank_a_whatever_the_one_before_left(lib, m, first):
    lib.sc_set_machine(TRACK, 44)
    lib.core_param_set(TRACK, 10, 0x3880, 0)                         # PLAITS' knob, with a fraction
    lib.sc_set_machine(TRACK, SLOTS[m])
    assert lib.core_param_word(TRACK, 10) == first
    lib.core_param_set(TRACK, 10, 5 << 8 | 2 << 5, 0)                # and then a turn stays in its bank again
    assert lib.sc_mach_face(m, 1, 0) == 2 << 5


def test_plaits_second_page_is_in_0_5_3s_order():
    order = [int(n) for n in re.search(r"ext_p2_order\[8\] EXT3 = \{([^}]*)\}", EXT).group(1).split(",")]
    assert [n - 422 for n in order] == SHOWN[PLAITS]


@pytest.mark.parametrize("engine", range(3))
def test_mds_knobs_are_the_drums(lib, engine):
    lib.sc_set_machine(TRACK, SLOTS[MD])
    name, base, count = ENGINES[engine]
    lib.core_param_set(TRACK, 17, (engine * 128 + 2) // 3 << 8, 0)
    assert lib.sc_smpl_text(SMPL, lib.core_param_word(TRACK, 17)).decode() == name
    for v in range(128):
        drum = base + (v * count >> 7)
        lib.core_param_set(TRACK, 18, v << 8 | 0xFF, 0)                # the fraction picks nothing
        assert lib.sc_smpl_text(SMPL + 1, v << 8).decode() == DRUMS[drum]
        for p, (long, short) in enumerate(LABELS[drum]):
            k = (p + 1) & 7
            assert (lib.sc_mach_face_text(MD, k, 1).decode(), lib.sc_mach_face_text(MD, k, 0).decode()) == (long or "-", short or "-")
        lib.mi_tick(0)
        assert [lib.sc_src_id(42, p) for p in range(8)] == [390 + p if LABELS[drum][p][1] else 0 for p in range(8)]


def test_md_starts_as_0_5_3s_fm_bd(lib):
    first = [int(n) for n in re.search(r"mdt_default\[[^=]*= \{\s*\{([^}]*)\}", MDT).group(1).split(",")]
    assert [lib.sc_mach_knob(MD, (p + 1) & 7, 0) for p in range(8)] == first
    assert second(MD)[:3] == [0, 0, 100 << 8]


# --- the words ------------------------------------------------------------------------------------------------------------

def second(m):
    return [row[4] << 8 if m != FM or k > 3 else 0 for k, row in enumerate(rows(m))]


@pytest.mark.parametrize("m", [*SECOND, None])
def test_a_cleared_sound_has_the_machines_own_sample_words(lib, m):
    snd = (ctypes.c_uint16 * 76)(*[77 << 8] * 76)
    lib.mi_fresh(snd, 45)
    assert set(snd) == {77 << 8}                                     # DSP SAMPLE's are stock's defaults
    lib.mi_fresh(snd, MIDI if m is None else SLOTS[m])
    assert list(snd[27:35]) == ([0] * 8 if m is None else second(m))
    assert set(snd[:27]) | set(snd[35:]) == {77 << 8}


@pytest.mark.parametrize("m", SECOND)
def test_the_sample_words_change_hands_with_the_machine(p, lib, m):  # noqa: F811
    mine = [70 << 8, 60 << 8, 5 << 8, 1 << 8, 2 << 8, 90 << 8, 1 << 8, 80 << 8]
    lib.sc_set_machine(TRACK, 3)
    sample_words(p, mine)
    lib.sc_set_machine(TRACK, SLOTS[m])
    assert sample_words(p) == second(m)                              # its defaults, not the sample's words
    lib.mi_tick(0)
    assert lib.sc_fine(SMPL + 2) == 0 and lib.sc_midi_no_list(SMPL + 2) == 1   # P11 is no slot and no row here
    snd = (ctypes.c_uint8 * 152)()
    snd[104] = SLOTS[m]
    assert lib.mi_no_sample(snd) == 1
    turned = [(k + 1) << 8 for k in range(8)]
    sample_words(p, turned)
    for other in [o for o in SECOND if o != m]:                      # each has its own
        lib.sc_set_machine(TRACK, SLOTS[other])
        assert sample_words(p) == second(other)
    lib.sc_set_machine(TRACK, 45)
    assert sample_words(p)[2] == 0                                   # DSP SAMPLE: SMP OFF
    lib.sc_set_machine(TRACK, MIDI)
    assert sample_words(p) == [0] * 8
    lib.sc_set_machine(TRACK, SLOTS[m])
    assert sample_words(p) == turned
    lib.sc_set_machine(TRACK, 4)
    assert sample_words(p) == mine


def test_a_trig_on_6_op_fm_carries_its_chord_and_no_sample_words(w):  # noqa: F811
    on(w, 0, FM)
    assert w.lib.sc_req(0, 0) & REQ_GRANTED
    mark = len(w.box.sent)
    values = [(k + 1) << 8 for k in range(16)]
    w.lib.fc_voice(0, 0, 1, 100, 0, blk(*values), 60)
    t = w.box.of("TRIG", mark)[-1]
    want = {7: values[0] >> 1, **{k: values[k + 1] >> 1 for k in range(7)}, **{k: values[k] >> 1 for k in range(12, 16)}}
    assert dict(zip(t.param, t.value)) == want


@pytest.mark.parametrize("m", [*TABLES, PLAITS, WAVETABLE, MD])
def test_a_trig_carries_both_pages(w, m):  # noqa: F811
    on(w, 0, m)
    assert w.lib.sc_req(0, 0) & REQ_GRANTED
    mark = len(w.box.sent)
    values = [(k + 1) << 8 for k in range(16)]
    values[1] = 5 << 8 | 2 << 5                                      # row 5 of bank C
    w.lib.fc_voice(0, 0, 1, 100, 0, blk(*values), 60)
    t = w.box.of("TRIG", mark)[-1]
    want = {7: values[0] >> 1, **{k: values[k + 1] >> 1 for k in range(7)}, **{8 + k: values[8 + k] >> 1 for k in range(8)}}
    if m in (LIVEIN, MD):
        want = {k: v for k, v in want.items() if k <= (8 if m == LIVEIN else 10)}
    assert dict(zip(t.param, t.value)) == want
    assert w.lib.sc_muted(0) == 1                                    # the Rytm's own sample stays silent


@pytest.mark.parametrize("m,index,p", [(GRANULAR, 10, 0), (CHOP, 10, 0), (MSAMP, 10, 0), (WAVETABLE, 10, 0), (WAVETABLE, 21, 12)])
def test_the_row_goes_out_without_the_glide(w, m, index, p):  # noqa: F811
    on(w, 0, m)
    w.lib.fc_glide(0, index, 0x0A00, 0x0990)
    mark = len(w.box.sent)
    w.lib.fc_voice(0, 0, 1, 100, 0, blk(*[0x0990] * 16), 60)
    t = w.box.of("TRIG", mark)[-1]
    got = dict(zip(t.param, t.value))
    assert got.pop(p) == 0x0A00 >> 1 and set(got.values()) == {0x0990 >> 1}


def told_src(w, mark=0):  # noqa: F811
    """each instance that was told a row without a trig, with the row's word"""
    return [(m.inst, list(m.value)) for m in w.box.of("PARAM", mark) if m.first == 0 and len(m.value) == 1]


def test_chop_hears_its_src_before_the_first_trig(w):  # noqa: F811
    """0.5.3's waveform before the first trig (its test_chop.cpp, test_before_trig)"""
    w.lib.sc_set_machine(2, SLOTS[CHOP])                             # (which gives the track the machine's first row)
    w.lib.fc_word(2, 10, 5 << 8 | 2 << 5)                            # row 5 of bank C is in the kit
    w.sim.run(1000)
    inst = w.lib.sc_req(2, 5)
    assert told_src(w) == [(inst, [(5 << 8 | 2 << 5) >> 1])]
    mark = len(w.box.sent)
    w.sim.run(2000)
    assert told_src(w, mark) == []                                   # once
    w.lib.fc_word(2, 10, 6 << 8)
    w.sim.run(200)
    assert told_src(w, mark) == [(inst, [6 << 7])]


def test_the_others_hear_theirs_with_the_trig(w):  # noqa: F811
    for t, m in enumerate((GRANULAR, LIVEIN, MSAMP)):
        w.lib.fc_word(t, 10, 5 << 8)
        w.lib.sc_set_machine(t, SLOTS[m])
    w.sim.run(1000)
    assert told_src(w) == []


def test_a_new_instance_hears_src_again(w):  # noqa: F811
    w.lib.sc_set_machine(2, SLOTS[CHOP])
    w.lib.fc_word(2, 10, 5 << 8)
    w.sim.run(1000)
    mark = len(w.box.sent)
    w.lib.sc_told_again()
    w.sim.run(200)
    assert told_src(w, mark) == [(w.lib.sc_req(2, 5), [5 << 7])]


@pytest.mark.parametrize("m,flag", [(GRANULAR, 0x38), (LIVEIN, 0x78), (CHOP, 0x18), (MSAMP, 0x30)])
def test_play_is_told_0_5_3s_byte(p, m, flag):  # noqa: F811
    mark = len(p.box.sent)
    on(p, 4, m)                                                      # BT plays on voice 1
    assert any(flag | 1 in msg for msg in told(p, mark))


# --- what they hear ---------------------------------------------------------------------------------------------------------

IN_ROUTE = 219                               # after the INSERTs' own (test_inserts.py)
CHANNELS = [10, 11, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9]       # ports 0 up: AUDIO IN L R, MAIN L R, the eight voices


def heard(w):  # noqa: F811
    return {r[1] - IN_ROUTE: v[:3] for r, v in w.port.sess.routes.items() if r[0] == 0 and IN_ROUTE <= r[1] < IN_ROUTE + 144}


@pytest.mark.parametrize("m,ports", [(GRANULAR, 12), (LIVEIN, 2)])
def test_the_rytms_channels_reach_the_machine_while_the_track_has_it(w, m, ports):  # noqa: F811
    assert heard(w) == {}
    on(w, 3, m)
    group = w.lib.sc_req(3, 1)
    assert heard(w) == {12 * 3 + k: ((0, CHANNELS[k], 0), (1, group, k), GAIN_UNITY) for k in range(ports)}
    w.lib.fc_kit_machine(3, SLOTS[MSAMP])                            # another kit: it stays loaded, and hears on for the way back
    w.sim.run(2000)
    assert len(heard(w)) == ports
    w.pi.pool = 0                                                    # no room for a third: the core lets the oldest go
    w.lib.fc_kit_machine(3, SLOTS[CHOP])
    w.sim.run(5000)
    assert heard(w) == {}


def test_five_granular_tracks_fit_beside_the_rest(w):  # noqa: F811
    w.pi.max_routes = 256                                            # as the Pi has it (platform/circle/runtime/kernel.cpp)
    for t in (0, 1, 2, 4, 6):
        on(w, t, GRANULAR)
    w.sim.run(1000)
    assert len(heard(w)) == 60 and not w.box.of("ERROR")
