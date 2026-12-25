# SPDX-License-Identifier: GPL-3.0-or-later
"""The Expander's card in the Rytm's sample browser (box/browse.c): the folder SIDECAR as core-ar2 asks for it, with Library's
part played by the test. Flashed and on the +Drive. With the real Library: test_samples_live.py."""
import ctypes
import struct

import pytest

from test_client import NONE14, w  # noqa: F401
from test_users import lib

FOLDER, NONE16 = 0x8000, 0xFFFF
TOP = [(FOLDER | 7, 0, 0x70007, "JUNO"), (FOLDER | 300, 0, 0xF0000300, "Kits"), (5, 0x1234, 70000, "kick"), (16383, 0xFFFF, 0x12345678, "snare")]


@pytest.fixture
def b(w):  # noqa: F811
    w.lib.sc_drive_entry.restype = w.lib.sc_drive_name.restype = w.lib.sc_drive_said.restype = ctypes.c_char_p
    return w


def said(w, kind, since=0):
    fmt = "<HII" if kind == "D" else "<HHH"
    got = [bytes(m.data) for m in w.box.sent[since:] if m.name == "MSG" and m.inst == w.lib.sc_library()]
    return [struct.unpack(fmt, d[2:]) for d in got if d[:2] == b"P" + kind.encode()]


def pieces(folder, entries, parent=NONE16, digest=99, per=2, up=0):
    out = []
    for first in range(0, max(len(entries), 1), per):
        m = b"PD" + struct.pack("<HIHHHI", folder, digest, len(entries), parent, first, up)
        for i, check, size, name in entries[first:first + per]:
            m += struct.pack("<HHIB", i, check, size, len(name)) + name.encode()
        out.append(m)
    return out


def answers(w, *a, only=None, **k):
    for n, m in enumerate(pieces(*a, **k)):
        if only is None or n in only:
            lib(w, *m, run=60)


def shown(w, folder):
    n, out = w.lib.sc_drive_list(folder), []
    for i in range(max(n, 0)):
        size, to = ctypes.c_uint32(), ctypes.c_int()
        name = w.lib.sc_drive_entry(folder, i, ctypes.byref(size), ctypes.byref(to))
        out.append((name.decode(), size.value, to.value))
    return n, out


def test_a_folder_is_asked_for_and_then_there(b):
    assert b.lib.sc_drive_name() == b"SIDECAR" and said(b, "D") == []
    assert b.lib.sc_drive_list(0) == -1 and b.lib.sc_drive_parent(0) == -1
    b.sim.run(200)
    assert b.lib.sc_drive_list(0) == -1 and said(b, "D") == [(0, 0, 0)]       # once
    assert b.lib.sc_drive_entry(0, 0, ctypes.byref(ctypes.c_uint32()), ctypes.byref(ctypes.c_int())) is None
    answers(b, 0, TOP, only=[0])
    assert (b.lib.sc_drive_list(0), b.lib.sc_drive_refills(0)) == (-1, 0)     # half of it is not shown
    answers(b, 0, TOP, only=[1])
    assert (b.lib.sc_drive_refills(0), b.lib.sc_drive_refills(1)) == (1, 0)
    assert shown(b, 0) == (4, [("JUNO", 0, 7), ("Kits", 0, 300), ("kick", 70000, -1), ("snare", 0x12345678, -1)])
    assert b.lib.sc_drive_entry(0, 4, ctypes.byref(ctypes.c_uint32()), ctypes.byref(ctypes.c_int())) is None


def test_into_a_folder_and_back(b):
    b.lib.sc_drive_list(0)
    answers(b, 0, TOP)
    assert (b.lib.sc_drive_list(300), b.lib.sc_drive_parent(300)) == (-1, 0)
    answers(b, 0, TOP)                                                       # late: not the one asked for
    assert b.lib.sc_drive_list(300) == -1
    answers(b, 300, [], parent=7)
    assert (b.lib.sc_drive_list(300), b.lib.sc_drive_parent(300), b.lib.sc_drive_refills(1)) == (0, 7, 300)
    assert b.lib.sc_drive_list(0) == -1
    b.sim.run(200)
    assert said(b, "D") == [(0, 0, 0), (300, 0, 0xF0000300), (0, 0, 0)]


def test_a_new_look_asks_whether_it_is_the_same(b):
    b.lib.sc_drive_list(0)
    answers(b, 0, TOP, digest=0xABCDEF01)
    since = len(b.box.sent)
    for _ in range(30):                                                      # it is drawn: nothing to ask
        b.lib.sc_drive_list(0)
        b.sim.run(100)
    assert said(b, "D", since) == []
    b.sim.run(3000)
    assert b.lib.sc_drive_list(0) == 4                                       # what is here, meanwhile
    b.sim.run(200)
    assert said(b, "D", since) == [(0, 0xABCDEF01, 0)]
    lib(b, *(b"PD" + struct.pack("<HIHHHI", 0, 0xABCDEF01, NONE16, NONE16, 0, 0)))
    assert (b.lib.sc_drive_list(0), b.lib.sc_drive_refills(0)) == (4, 1)
    b.sim.run(4000)
    assert len(said(b, "D", since)) == 1                                     # answered: not again by itself
    b.lib.sc_drive_list(0)
    answers(b, 0, TOP[:3], digest=5)
    assert (b.lib.sc_drive_list(0), b.lib.sc_drive_refills(0)) == (3, 2)


def test_a_lost_piece_or_answer_is_asked_for_again(b):
    b.lib.sc_drive_list(0)
    answers(b, 0, TOP * 2, only=[0, 2, 3])
    assert b.lib.sc_drive_list(0) == -1
    b.sim.run(3500)
    assert said(b, "D") == [(0, 0, 0)] * 2
    b.sim.run(3500)
    assert said(b, "D") == [(0, 0, 0)] * 3
    answers(b, 0, TOP * 2)
    assert b.lib.sc_drive_list(0) == 8
    b.sim.run(7000)
    assert len(said(b, "D")) == 3


def test_load_to_proj_goes_to_library(b):
    b.lib.sc_drive_list(0)
    answers(b, 0, TOP)
    assert [b.lib.sc_drive_load(0, i) for i in range(4)] == [0, 0, 1, 1] and b.lib.sc_drive_said() is None   # a folder: stock's own
    assert b.lib.sc_drive_load(0, 4) == 0 and b.lib.sc_drive_load(300, 2) == 0
    assert b.lib.sc_drive_said() == b"SIDECAR\nNOT READY"
    b.sim.run(200)
    assert said(b, "L") == [(0, 5, 0x1234), (0, 16383, 0xFFFF)]


def test_many_loads_are_sent_in_order_and_a_full_queue_refuses(b):
    many = [(i, i, 1, f"s{i}") for i in range(200)]
    b.lib.sc_drive_list(0)
    answers(b, 0, many, per=20)
    assert [b.lib.sc_drive_load(0, i) for i in range(200)] == [1] * 128 + [0] * 72
    assert b.lib.sc_drive_said() == b"SIDECAR BUSY\nTRY AGAIN"
    b.sim.run(4000)
    assert said(b, "L") == [(0, i, i) for i in range(128)]
    assert b.lib.sc_drive_load(0, 150) == 1
    b.sim.run(200)
    assert said(b, "L")[-1] == (0, 150, 150)
    for _ in range(3):                                                       # the queue's ends go round
        assert [b.lib.sc_drive_load(0, i) for i in range(130)] == [1] * 128 + [0] * 2
        since = len(b.box.sent)
        b.sim.run(4000)
        assert said(b, "L", since) == [(0, i, i) for i in range(128)]


def test_the_longest_folder_and_what_is_malformed(b):
    b.lib.sc_drive_list(0)
    lib(b, *(b"PD" + struct.pack("<HIHHHI", 0, 1, 513, NONE16, 0, 0)))
    lib(b, *b"PD\0")
    lib(b, *pieces(0, TOP)[0][:-3])
    assert b.lib.sc_drive_list(0) == -1
    names = [(i, i, i, f"a name of 23 characters{i}"[:23]) for i in range(512)]
    answers(b, 0, names, per=11)
    n, got = shown(b, 0)
    assert n == 512 and got[511] == ("a name of 23 characters", 511, -1)


def restarted(b):
    """The Pi starts again: a new Library, whose first question is what the mod asks by itself."""
    since = len(b.box.sent)
    b.pi.restart()
    assert b.sim.until(lambda: b.lib.sc_library() == NONE14, 60_000)
    yield
    assert b.sim.until(lambda: said(b, "D", since), 60_000)
    yield said(b, "D", since)


def test_the_list_stays_without_the_expander_and_loads_nothing(b):
    b.lib.sc_drive_list(0)
    answers(b, 0, TOP)
    b.lib.sc_drive_load(0, 2)
    b.sim.run(200)
    before, was, r = b.lib.sc_drive_refills(0), shown(b, 0), restarted(b)
    since = len(b.box.sent)
    next(r)
    assert shown(b, 0) == was and b.lib.sc_drive_load(0, 2) == 0 and b.lib.sc_drive_said()
    assert next(r) == [(0, 99, 0)]                                           # by itself
    assert shown(b, 0) == was and b.lib.sc_drive_load(0, 2) == 0             # its numbers are not this Library's
    assert b.lib.sc_drive_said() == b"SIDECAR\nNOT READY"
    answers(b, 0, TOP[:3])
    assert (b.lib.sc_drive_list(0), b.lib.sc_drive_refills(0)) == (3, before + 1)
    assert b.lib.sc_drive_load(0, 2) == 1
    b.sim.run(200)
    assert said(b, "L", since) == [(0, 5, 0x1234)]


def test_a_load_without_the_link_says_so(b):
    b.lib.sc_drive_list(0)
    answers(b, 0, TOP)
    was = shown(b, 0)
    b.link.cut()
    b.sim.run(15_000)
    assert shown(b, 0) == was and b.lib.sc_drive_load(0, 2) == 0 and b.lib.sc_drive_said() == b"EXPANDER NOT\nCONNECTED"
    b.link.mend()
    since = len(b.box.sent)
    assert b.sim.until(lambda: said(b, "D", since), 60_000) and said(b, "D", since) == [(0, 99, 0)]
    lib(b, *(b"PD" + struct.pack("<HIHHHI", 0, 99, NONE16, NONE16, 0, 0)))
    assert shown(b, 0) == was and b.lib.sc_drive_load(0, 2) == 1


def test_the_same_list_from_another_library_loads_again(b):
    b.lib.sc_drive_list(0)
    answers(b, 0, TOP)
    r = restarted(b)
    next(r), next(r)
    lib(b, *(b"PD" + struct.pack("<HIHHHI", 0, 99, NONE16, NONE16, 0, 0)))
    assert b.lib.sc_drive_list(0) == 4 and b.lib.sc_drive_load(0, 2) == 1


def test_an_open_subfolder_is_asked_for_by_its_key(b):
    b.lib.sc_drive_list(0)
    answers(b, 0, TOP)
    b.lib.sc_drive_list(300)
    answers(b, 300, [(FOLDER | 9, 0, 0x9999, "808"), (6, 1, 2, "one")], parent=0, up=0xAA)
    r = restarted(b)
    next(r)
    assert next(r) == [(300, 99, 0xF0000300)]
    answers(b, 300, [(FOLDER | 12, 0, 0x9999, "808")], parent=0, up=0xAA)
    assert shown(b, 300) == (1, [("808", 0, 12)])


def test_folders_gone_into_without_the_expander_have_their_keys(b):
    b.lib.sc_drive_list(300)
    answers(b, 300, [(FOLDER | 9, 0, 0x9999, "808")], parent=7, up=0xAAAA5555)
    r = restarted(b)
    next(r)
    b.lib.sc_drive_list(9)
    assert next(r) == [(9, 0, 0x9999)]
    b.lib.sc_drive_list(300)                                                 # back
    b.lib.sc_drive_list(7)
    b.sim.run(200)
    assert said(b, "D")[-1] == (7, 0, 0xAAAA5555)


def test_a_folder_that_is_gone_comes_as_the_first_one(b):
    b.lib.sc_drive_list(300)
    answers(b, 300, [(6, 1, 2, "one")], parent=7)
    assert b.lib.sc_drive_parent(300) == 7
    answers(b, 300, TOP, parent=NONE16)
    assert b.lib.sc_drive_parent(300) == -1 and b.lib.sc_drive_list(300) == 4


def test_no_memory_is_an_empty_folder(b):
    b.lib.sc_no_heap(1)
    assert b.lib.sc_drive_list(0) == -1
    b.sim.run(500)
    assert said(b, "D") == []
    b.lib.sc_no_heap(0)
    b.lib.sc_drive_list(0)
    answers(b, 0, TOP)
    assert b.lib.sc_drive_list(0) == 4
