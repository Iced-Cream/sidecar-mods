# SPDX-License-Identifier: GPL-3.0-or-later
"""A scene locked from the Rytm's own pages (services/modulation/scene_edit.h): what the client mod says, the locks and the line for
the header. The cases and the values are 0.5.3's own (its core/tests/test_scene.cpp, capture_..), said the port's way."""
import pytest

from lib_world import needs_c
from test_mod_pages import ModPages

pytestmark = needs_c
A, B = 0, 1
LET_GO, HELD, PICKED = 0, 1, 2
FRQ, LEV, OWN = 30, 33, 0x80
RS, RA, RFX, V = 12, 13, 14, 1                                    # kinds of a target


def tid(kind, index, par):
    return kind << 11 | index << 5 | par


class Edit(ModPages):
    def __init__(self, card, a=2, b=5):
        super().__init__(card)
        self.say([*b"MA", a, b])

    def answers(self, head):
        return [bytes(m)[len(head):] for _, m in self.mod.msgs if bytes(m[:len(head)]) == bytes(head)]

    def side(self, ev, side, n=0):
        self.say([*b"ME", ev, side, n], 20)

    def turn(self, side, track, p, delta, base, func=0):
        self.say([*b"MT", side, track, p, delta & 255, func, base & 255, base >> 8], 20)

    def push(self, side, track, p):
        self.say([*b"MX", side, track, p], 20)

    def line(self):
        x = self.answers([0x5A, 1, 8])[-1]
        assert x[0] == len(x) - 1 <= 16
        return x[1:].decode()

    def locks(self, n):
        self.say([*b"Mg", n, 0], 20)
        x = self.answers(b"Mg")[-1]
        assert x[0] == n
        return {x[k] | x[k + 1] << 8: x[k + 2] | x[k + 3] << 8 for k in range(3, 3 + 4 * x[2], 4)}


@pytest.fixture
def e(tmp_path):
    return Edit(tmp_path)


def test_turns_lock_from_the_kits_value_then_from_the_lock(e):
    e.side(HELD, A)
    assert e.line() == "EDIT A: SCENE 3"
    frq = tid(RA, 0, FRQ - 25)
    for delta, func, lock, line in ((3, 0, 67 * 128, "A FRQ 67 >64"), (-5, 0, 62 * 128, "A FRQ 62 <64"),
                                    (2, 1, 62 * 128 + 16, "A FRQ 62 <64"), (2, 0, 64 * 128 + 16, "A FRQ 64 =64")):
        e.turn(A, 0, FRQ, delta, 64 * 128, func)
        assert (e.locks(2), e.line()) == ({frq: lock}, line)
    e.turn(A, 0, FRQ, 63, 0), e.turn(A, 0, FRQ, 63, 0)
    assert e.locks(2) == {frq: 16383}


def test_b_is_its_own_scene(e):
    e.side(HELD, B)
    assert e.line() == "EDIT B: SCENE 6"
    e.turn(B, 3, FRQ, 1, 10 * 128)
    assert e.locks(5) == {tid(RA, 3, FRQ - 25): 11 * 128} and not e.locks(2) and e.line() == "B FRQ 11 >10"


def test_a_side_without_a_scene_asks_for_one(tmp_path):
    e = Edit(tmp_path, 255, 255)
    e.side(HELD, A)
    assert e.line() == "SET A: T1-12"
    e.turn(A, 0, FRQ, 3, 64 * 128)
    assert e.line() == "SET A FIRST"
    e.push(A, 0, FRQ)
    assert e.line() == "SET A FIRST"
    e.side(PICKED, A, 7)
    assert e.line() == "EDIT A: SCENE 8"
    e.turn(A, 0, FRQ, 3, 64 * 128)
    assert e.locks(7) == {tid(RA, 0, FRQ - 25): 67 * 128}


def test_a_sidecar_machines_knob_locks_its_voice(e):
    e.side(HELD, A)
    e.turn(A, 0, OWN | 2, 4, 50 * 128)
    assert e.locks(2) == {tid(V, 0, 2): 54 * 128}
    assert e.line().startswith("A ") and e.line().endswith(" 54 >50")


def test_the_fx_track_and_what_is_no_target(e):
    e.side(HELD, A)
    e.turn(A, 12, 9, 2, 30 * 128)
    assert e.locks(2) == {tid(RFX, 0, 0): 32 * 128}
    for track, p in ((12, 4), (12, 29), (12, 38), (0, 4), (0, 0), (0, 42), (0, 0x7F), (13, FRQ), (12, OWN), (0, OWN | 16)):
        e.side(HELD, A)
        e.turn(A, track, p, 2, 0)
        assert e.line() == "NOT LOCKABLE", (track, p)
    assert len(e.locks(2)) == 1


def test_every_word_of_a_track_and_the_fx_track_has_its_target(e):
    e.side(HELD, A)
    words = [w for w in range(1, 42) if w != 4]
    for w in words:
        e.turn(A, 1, w, 1, 0)
    assert set(e.locks(2)) == {tid(RS, 1, w) if w < 25 else tid(RA, 1, w - 25) for w in words[:24]}   # an answer's 24
    e.say([*b"MC", 2])
    for w in range(5, 38):
        e.turn(A, 12, w, 1, 0)
    e.say([*b"Mg", 2, 0], 20)
    first = e.answers(b"Mg")[-1]
    e.say([*b"Mg", 2, 24], 20)
    rest = e.answers(b"Mg")[-1]
    got = {x[k] | x[k + 1] << 8 for x in (first, rest) for k in range(3, 3 + 4 * x[2], 4)}
    assert got == {tid(RFX, 0, p) for p in range(32) if p not in (9, 17, 20)}   # 18, 26 and 29 are none, 5, 6 and 8 the LFO's


def test_a_list_goes_one_entry_a_message(e):
    e.side(HELD, A)
    e.turn(A, 0, 1, 5, 3 * 128)
    assert e.locks(2) == {tid(RS, 0, 1): 4 * 128}
    e.turn(A, 0, 1, -1, 3 * 128, 1)
    assert e.locks(2) == {tid(RS, 0, 1): 3 * 128}


def test_a_push_takes_that_lock_alone(e):
    e.side(HELD, A)
    e.turn(A, 0, FRQ, 3, 64 * 128), e.turn(A, 3, FRQ, 2, 64 * 128)
    e.side(LET_GO, A), e.side(HELD, B)
    e.turn(B, 0, FRQ, 4, 64 * 128)
    e.side(LET_GO, B), e.side(HELD, A)
    e.push(A, 0, FRQ)
    assert e.line() == "A FRQ CLR"
    assert e.locks(2) == {tid(RA, 3, FRQ - 25): 66 * 128} and e.locks(5) == {tid(RA, 0, FRQ - 25): 68 * 128}
    e.push(A, 0, FRQ)
    assert e.line() == "A FRQ NONE" and len(e.locks(2)) == 1


def test_nothing_after_the_side_is_let_go(e):
    e.side(HELD, A)
    e.turn(B, 0, FRQ, 1, 0)                                       # the other side
    assert e.line() == "EDIT ENDED"
    e.side(LET_GO, A)
    e.turn(A, 0, FRQ, 1, 0)
    assert e.line() == "EDIT ENDED" and not e.locks(2) and not e.locks(5)


def test_a_full_scene_says_so(e):
    e.side(HELD, A)
    for t in range(2):
        for w in [w for w in range(1, 42) if w != 4]:
            e.turn(A, t, w, 1, 0)
    assert e.line() == "SCENE FULL"
