# SPDX-License-Identifier: GPL-3.0-or-later
"""Which of core's records belong to which pattern and kit (box/names.c), as Library asks for them when a project bundle is
written or read. The stand-in core's handles are 1000 + 200 + a pattern's number, 1000 + 1 + a kit's, once one was made."""
from test_client import NONE14, w  # noqa: F401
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
