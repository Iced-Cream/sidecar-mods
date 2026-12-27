# SPDX-License-Identifier: GPL-3.0-or-later
"""Which of core's records belong to which pattern and kit (box/names.c), as Library asks for them when a project bundle is
written or read. The stand-in core's handles are 1000 + 200 + a pattern's number, 1000 + 1 + a kit's, once one was made."""
import ctypes

from test_client import NONE14, on, w  # noqa: F401
from test_sendfx import BASE, WID
from test_users import lib

PATTERNS, KITS = 0, 1


def said(w, since=0):
    out = []
    for m in w.box.sent[since:]:
        d = bytes(m.data) if m.name == "MSG" and m.inst == w.lib.sc_library() else b""
        if d[:2] == b"IN":
            out.append((d[2], d[3], [d[k] | d[k + 1] << 7 for k in range(4, 20, 2)]))
    return out


def ask(w, kind, first, make=0, run=300):
    since = len(w.box.sent)
    lib(w, *b"IG", kind, first, make & 15, make >> 4, run=run)
    return said(w, since)


def test_only_what_is_asked_for_is_made(w):
    makes = w.lib.fc_makes()
    assert ask(w, PATTERNS, 8) == [(PATTERNS, 8, [NONE14] * 8)]
    assert w.lib.fc_makes() == makes
    assert ask(w, PATTERNS, 8, 0b10000101) == [(PATTERNS, 8, [1208, NONE14, 1210, NONE14, NONE14, NONE14, NONE14, 1215])]
    assert w.lib.fc_makes() == makes + 3
    assert ask(w, PATTERNS, 8, 0b100) == ask(w, PATTERNS, 8) == [(PATTERNS, 8, [1208, NONE14, 1210, NONE14, NONE14, NONE14, NONE14, 1215])]
    assert ask(w, KITS, 120, 0x80) == [(KITS, 120, [NONE14] * 7 + [1128])]


def test_the_answer_comes_after_the_runtime_has_heard_of_what_was_made(w):
    """Three ticks of the box's twenty a second; at once where nothing is made"""
    assert ask(w, PATTERNS, 16, 1, run=90) == []
    w.sim.run(200)
    assert said(w)[-1] == (PATTERNS, 16, [1216] + [NONE14] * 7)
    assert len(ask(w, PATTERNS, 24, 0, run=90)) == 1


def test_the_ones_on_the_screen_are_the_box_layers_to_make(w):
    w.lib.sc_patterns(3, -1, 3)
    w.sim.run(500)
    makes = w.lib.fc_makes()
    assert ask(w, PATTERNS, 0, 0b1000) == [(PATTERNS, 0, [ask(w, PATTERNS, 0)[0][2][0], NONE14, NONE14, 1203] + [NONE14] * 4)]
    assert w.lib.fc_makes() == makes


def test_what_is_not_a_question_is_passed_over(w):
    since = len(w.box.sent)
    lib(w, *b"IG", 2, 0, 0, 0), lib(w, *b"IG", 0, 121, 0, 0), lib(w, *b"IG", 0, 0, 0)
    assert said(w, since) == []


def test_a_question_does_not_outlive_the_link(w):
    lib(w, *b"IG", PATTERNS, 0, 1, 0, run=20)
    since = len(w.box.sent)
    w.pi.restart()
    w.sim.run(20_000)
    assert w.lib.sc_library() != NONE14 and said(w, since) == []


# ---- 'I' 'K': the kit's own part of 0.5.3's INSERT settings
OUT, LEV, PAN, TWID = range(4)
RYTM = [0, 3, 1, 4, 6, 5, 7, 2]                                   # BD BT SD LT CH/OH MT/HT CY/CB RS/CP, V1..V8 as upstream has them, in the Rytm's order


def kit_said(w, since=0):
    return [(d[2], list(d[3:])) for m in w.box.sent[since:] if m.name == "MSG" and m.inst == w.lib.sc_library() and (d := bytes(m.data))[:2] == b"IK"]


def kit_ask(w, kit, *values, run=300):
    since = len(w.box.sent)
    lib(w, *b"IK", kit, *values, run=run)
    return kit_said(w, since)


def test_a_kits_own_values_go_out_in_upstreams_order(w):
    for v in range(8):
        for f, x in ((OUT, v % 3), (LEV, 100 + v), (PAN, 10 + v), (TWID, 120 - v)):
            w.lib.sc_out_kit(77, f, RYTM[v], x)
    for f, x in ((BASE, 11), (WID, 90), (8 + BASE, 0), (8 + WID, 127)):
        w.lib.sc_field_set(f, x)
    edits = w.lib.sc_edited()
    assert kit_ask(w, 77) == [(77, [x for v in range(8) for x in (v % 3, 100 + v, 10 + v, 120 - v)] + [11, 90, 0, 127])]
    assert w.lib.sc_edited() == edits                              # asking changes nothing


def test_a_bundles_values_go_into_the_kit_and_no_other(w):
    before = kit_ask(w, 76)
    values = [x for v in range(8) for x in ((v + 1) % 3, 20 + v, 30 + v, 40 + v)] + [5, 100, 6, 101]
    edits = w.lib.sc_edited()
    assert kit_ask(w, 77, *values) == [(77, values)] == kit_ask(w, 77)
    assert w.lib.sc_edited() > edits                               # the project has something to save
    assert [w.lib.sc_field(f) for f in (BASE, WID, 8 + BASE, 8 + WID)] == [5, 100, 6, 101]
    assert [x[:32] for _, x in kit_ask(w, 76)] == [x[:32] for _, x in before]
    assert kit_ask(w, 77, 3, *values[1:]) == [(77, [0] + values[1:])]   # an OUT there is not: TRK


def test_the_kit_that_plays_is_heard_with_a_bundles_values(w):
    on(w, 0, 0)
    kit = ctypes.c_int.in_dll(w.lib, "fc_audio_kit").value
    values = [2, 33, 64, 64] + [0, 100, 64, 64] * 7 + [0, 127] * 2
    since = len(w.box.sent)
    assert kit_ask(w, kit, *values) == [(kit, values)]
    w.sim.run(300)
    heard = [list(m.value) for m in w.box.sent[since:] if m.name == "PARAM" and m.inst == w.lib.sc_trk(0, 0)]
    assert heard[-1] == [33 << 7, 64 << 7, 64 << 7, 1 + 2]         # TRACK OUT's LEV PAN WID, and POST


def test_a_kits_values_that_are_no_message_or_have_no_link(w):
    since = len(w.box.sent)
    lib(w, *b"IK", 1, *range(35))
    assert kit_said(w, since) == []
    lib(w, *b"IK", 1, run=20)
    since = len(w.box.sent)
    w.pi.restart()
    w.sim.run(20_000)
    assert w.lib.sc_library() != NONE14 and kit_said(w, since) == []
