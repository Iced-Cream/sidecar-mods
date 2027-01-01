# SPDX-License-Identifier: GPL-3.0-or-later
"""JUNO's knobs follow a preset a hand chose, and no other (box/juno.c). The voice's and Library's parts are played by the test.
Flashed and on the +Drive."""
import ctypes

import pytest

from test_client import SLOTS, w  # noqa: F401
from test_users import lib

JUNO, PLAITS, T = 1, 0, 0
SIX, OWN = [10, 20, 30, 40, 50, 60], [7, 8, 9, 11, 12, 13]


def put(w, pat=None, six=None):  # noqa: F811
    for i, v in ([(0, pat)] if pat is not None else []) + list(enumerate(six or [], 1)):
        w.lib.core_param_set(T, 10 + i, v << 8, 0)


def on(w, track, machine):  # noqa: F811
    w.lib.sc_patterns(0, 0, 0)
    w.lib.sc_set_machine(track, SLOTS[machine])
    w.sim.run(1000)


def knobs(w):  # noqa: F811
    return [w.lib.core_param_word(T, 10 + i) >> 8 for i in range(7)]


def name(w, text):  # noqa: F811
    w.lib.sc_track_sound.restype = ctypes.c_void_p
    ctypes.memmove(w.lib.sc_track_sound(T) + 4, text.ljust(16, b"\0"), 16)


def said(w, ms=100):  # noqa: F811
    at = len(w.box.sent)
    w.sim.run(ms)
    return [(m.inst, m.data[2]) for m in w.box.sent[at:] if m.name == "MSG" and bytes(m.data[:2]) == b"JH"]



def answer(w, inst, six, pat):  # noqa: F811
    lib(w, *b"JK", inst & 127, inst >> 7, *six, pat)
    w.sim.run(100)


@pytest.fixture
def j(w):  # noqa: F811
    """a sound on JUNO with knobs of its own, and nothing chosen; its voice"""
    name(w, b"PAD")
    on(w, T, JUNO)
    put(w, 5, OWN)
    w.sim.run(1000)
    w.lib.mi_project(1)                                           # as it was loaded
    assert said(w, 1000) == []
    put(w, 6)
    (w.inst, pat), = said(w)
    assert pat == 6
    answer(w, w.inst, OWN, 6)
    assert said(w, 1000) == []
    return w


def test_a_chosen_preset_sets_the_six_knobs(j):
    put(j, 20)
    assert said(j) == [(j.inst, 20)]
    answer(j, j.inst, SIX, 20)
    assert knobs(j) == [20] + SIX
    assert said(j, 1000) == [] and knobs(j) == [20] + SIX
    put(j, 21)                                                    # and the next, on top of the ones just set
    assert said(j) == [(j.inst, 21)]


def test_it_is_said_again_until_it_is_answered(j):
    put(j, 20)
    assert 4 <= len(said(j, 1000)) <= 6


def test_an_answer_that_comes_late_or_twice_moves_nothing(j):
    put(j, 20), said(j)
    put(j, 21), j.sim.run(100)
    answer(j, j.inst, SIX, 20)                                    # of the preset before
    assert knobs(j) == [21] + OWN
    answer(j, j.inst, SIX, 21)
    put(j, six=[99]), j.sim.run(100)
    answer(j, j.inst, SIX, 21)
    assert knobs(j) == [21, 99] + SIX[1:]


def test_a_knob_turned_before_the_answer_stays(j):
    put(j, 20), said(j)
    put(j, six=[99]), j.sim.run(100)
    answer(j, j.inst, SIX, 20)
    assert knobs(j) == [20, 99] + OWN[1:] and said(j, 1000) == []


@pytest.mark.parametrize("change", ["kit loaded", "kit reloaded", "project", "sound", "sound of the same name"])
def test_what_is_loaded_keeps_its_own_knobs(j, change):
    new = [v + 1 for v in OWN] if "same" in change else OWN
    put(j, 30, new)
    if change == "sound":
        name(j, b"BASS")
    elif change == "project":
        j.lib.mi_project(1)
    elif "kit" in change:
        j.lib.mi_kit(0, 1), j.lib.mi_kit(0, 1 if change == "kit loaded" else 4)
    assert said(j, 1000) == []
    answer(j, j.inst, SIX, 30)
    assert knobs(j) == [30] + new


def test_an_edited_row_sets_the_knobs_of_the_tracks_on_it(j):
    answer(j, j.inst, SIX, 6 | 0x80)
    assert knobs(j) == [6] + SIX
    answer(j, j.inst, OWN, 7 | 0x80)                              # a lock's PAT: the sound has another
    assert knobs(j) == [6] + SIX


def test_an_answer_for_another_voice_or_machine_moves_nothing(j):
    put(j, 20), said(j)
    answer(j, j.inst + 200, SIX, 20)
    assert knobs(j) == [20] + OWN
    on(j, T, PLAITS)
    now = knobs(j)
    answer(j, j.inst, SIX, 20 | 0x80)
    assert knobs(j) == now


def test_juno_chosen_gets_the_patchs_knobs_when_the_list_has_closed(w):  # noqa: F811
    on(w, T, PLAITS)
    w.sim.run(1000)
    w.lib.sc_machine_list(1), w.lib.fc_overlay(1), w.sim.run(200)
    w.lib.sc_set_machine(T, SLOTS[JUNO]), put(w, 0, [64] * 6)
    assert said(w, 1000) == []                                    # the cursor may move on
    w.lib.sc_key(0x44, 1), w.lib.sc_key(0x44, 0)
    w.lib.sc_machine_list(0), w.lib.fc_overlay(0)
    got = said(w, 1000)
    assert got and {p for _, p in got} == {0}


def test_no_in_the_machine_list_leaves_junos_knobs(j):
    j.lib.sc_machine_list(1), j.lib.fc_overlay(1), j.sim.run(200)
    j.lib.sc_set_machine(T, SLOTS[PLAITS]), put(j, 45, [64] * 6), j.sim.run(200)
    j.lib.sc_key(0x45, 1), j.lib.sc_machine_list(0), j.lib.fc_overlay(0)
    j.lib.sc_set_machine(T, SLOTS[JUNO]), put(j, 6, OWN)
    j.sim.run(60), j.lib.sc_key(0x45, 0)
    assert said(j, 3000) == [] and knobs(j) == [6] + OWN
