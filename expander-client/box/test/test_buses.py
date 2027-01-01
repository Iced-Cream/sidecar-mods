# SPDX-License-Identifier: GPL-3.0-or-later
"""The voices' ways into the insert buses (box/buses.c): TRACK OUT's outputs into the send FX and INSERT BUS, when that is asked
for, where bus 3 returns to, its sidechain, and what Modulation is told. Modulation's part is played by the test. Flashed and on
the +Drive."""
import pytest

from test_client import GAIN_UNITY, NONE14, on, w  # noqa: F401
from test_inserts import KEY, TYPE, ends, have
from test_modulation import m, says, to_modulation  # noqa: F401

REQ, IN, OUT = 46, 431, 503                                       # INSERT BUS's request, the ways into the buses, bus 3's out
B3, M1 = 10, 11
POST = 1
STAGE = 18                                                        # the tracks' TRACK OUT
VOICE = {0: 0, 2: 7, 3: 7, 7: 5}                                  # a track's voice as Modulation counts


def need(w, levels={}, chains=(), key=0, flags=0, ms=1500):  # noqa: F811
    """levels: a voice's buses, 0 to 2; chains: those that do something"""
    n = [int(c in chains) | sum(8 << b for b in levels.get(c, ())) for c in range(13)]
    says(w, *b"IN", *n, *[key if c == B3 else 0 for c in range(13)], flags)
    w.sim.run(ms)


def stage(w, t):  # noqa: F811
    assert w.lib.sc_trk(t, 0) != NONE14
    return w.lib.sc_trk(t, 0)


def ways(w):  # noqa: F811
    return {n: v[:3] for n, v in have(w).items() if n >= IN}


def bus3(w, t):  # noqa: F811
    """track t's into bus 3, L and R"""
    return {IN + 6 * t + 4 + k: ((1, stage(w, t), 8), (1, w.lib.sc_bus(), k), GAIN_UNITY) for k in (0, 1)}


def out(w, first):  # noqa: F811
    return {OUT + k: ((1, w.lib.sc_bus(), k), (0, first + k, 0), GAIN_UNITY) for k in (0, 1)}


def asked(w, since=0):  # noqa: F811
    return [x for x in w.box.of("REQUEST", since) if x.req == REQ]


def test_no_way_and_no_bus_3_while_no_level_is_up(m):  # noqa: F811
    on(m, 0, 0)
    need(m, chains=[B3])
    assert not ways(m) and not asked(m)
    need(m, {5: [2]}, [B3])                                       # MT and HT have no machine of Sidecar's
    assert not [n for n in ways(m) if n < OUT]


def test_a_level_into_bus_1_or_2_plays_into_the_send_fx_there(m):  # noqa: F811
    on(m, 0, 0)
    need(m, {0: [0, 1]})
    assert not ways(m) and not asked(m)                           # no send FX yet
    m.lib.sc_field_set(TYPE, 1)
    m.sim.run(1500)
    assert m.lib.sc_sfx(0, 0) != NONE14
    assert ways(m) == {IN: ((1, stage(m, 0), 6), (1, m.lib.sc_sfx(0, 0), 0), GAIN_UNITY)}
    m.lib.sc_field_set(TYPE, 0)
    m.sim.run(3000)
    assert not ways(m)


def test_bus_3_is_asked_for_with_a_level_and_a_chain(m):  # noqa: F811
    on(m, 0, 0)
    need(m, {0: [2]})
    assert not ways(m) and not asked(m)
    need(m, {0: [2]}, [B3])
    assert len(asked(m)) == 1 and asked(m)[0].rank == 12 and m.lib.sc_bus() != NONE14
    assert ways(m) == {**bus3(m, 0), **out(m, 2)}                 # PRE
    need(m, {0: [2]}, [B3], flags=POST)
    assert ways(m) == {**bus3(m, 0), **out(m, 0)}


def test_both_tracks_of_a_voice_have_its_level(m):  # noqa: F811
    for t in (0, 2, 3):
        on(m, t, 0)
    need(m, {7: [2]}, [B3])                                       # RS and CP
    assert ways(m) == {**bus3(m, 2), **bus3(m, 3), **out(m, 2)}


def test_a_level_gone_keeps_its_way_for_the_glide(m):  # noqa: F811
    on(m, 0, 0)
    need(m, {0: [2]}, [B3])
    need(m, {}, [B3], ms=500)
    assert bus3(m, 0).items() <= ways(m).items()
    m.sim.run(1500)
    assert ways(m) == out(m, 2)


def test_master_leaves_only_once_bus_3_plays_straight_out(m):  # noqa: F811
    on(m, 0, 0)
    need(m, {0: [2]}, [B3, M1], flags=POST)
    assert not out(m, 0).items() <= ways(m).items()               # into MASTER
    need(m, {0: [2]}, [B3], flags=POST, ms=0)
    mark = len(m.box.sent)
    m.sim.run(33_000)
    sent = [(x.name, x.req if x.name == "RELEASE" else x.route) for x in m.box.sent[mark:] if x.name in ("RELEASE", "ROUTE")]
    at = sent.index(("RELEASE", 47))
    assert {("ROUTE", OUT), ("ROUTE", OUT + 1)} <= set(sent[:at])
    assert out(m, 0).items() <= ways(m).items() and bus3(m, 0).items() <= ways(m).items()


def test_bus_3_stays_half_a_minute_after_the_last_kit_with_one(m):  # noqa: F811
    on(m, 0, 0)
    need(m, {0: [2]}, [B3])
    need(m)
    m.sim.run(20_000)
    need(m, {0: [2]}, [B3])
    assert len(asked(m)) == 1 and ways(m) == {**bus3(m, 0), **out(m, 2)}
    need(m)
    m.sim.run(20_000)
    assert m.lib.sc_bus() != NONE14
    m.sim.run(14_000)
    assert m.lib.sc_bus() == NONE14 and not ways(m) and [x.req for x in m.box.of("RELEASE")] == [REQ]


def test_refused_it_is_silent_and_the_next_word_asks_again(m):  # noqa: F811
    on(m, 0, 0)
    m.sim.run(1000)
    room, m.pi.pool = m.pi.pool, 0
    need(m, {0: [2]}, [B3])
    assert asked(m) and m.lib.sc_bus() == NONE14 and not ways(m)
    m.pi.pool = room
    need(m, {0: [2]}, [B3])
    assert ways(m) == {**bus3(m, 0), **out(m, 2)}


def test_it_returns_through_master_while_there_is_one(m):  # noqa: F811
    on(m, 0, 0)
    need(m, {0: [2]}, [B3, M1])
    x = m.lib.sc_mst(0)
    assert x != NONE14 and {k: v for k, v in ways(m).items() if k >= OUT} == {
        OUT + k: ((1, m.lib.sc_bus(), k), (1, x, 2 + k), GAIN_UNITY) for k in (0, 1)}
    need(m, {0: [2]}, [B3, M1], flags=POST)
    assert [ends(m, OUT + k)[1] for k in (0, 1)] == [(1, x, k) for k in (0, 1)]


def test_its_sidechain_listens_to_its_source(m):  # noqa: F811
    on(m, 0, 0)
    need(m, {0: [2]}, [B3], key=2)                                # source 1, the Rytm's SD
    r = have(m)
    assert r[KEY + 4 * 16][:3] == ((0, 3, 0), (1, m.lib.sc_bus(), 2), GAIN_UNITY)
    need(m, {0: [2]}, [B3])
    assert not ends(m, KEY + 4 * 16)


def test_modulation_hears_of_a_new_bus_3_and_of_a_new_track_out(m):  # noqa: F811
    on(m, 7, 0)
    assert [STAGE + 7] in to_modulation(m, b"IG")
    need(m, {5: [2]}, [B3])
    assert to_modulation(m, b"IG").count([REQ]) == 1
    mark = len(m.box.sent)
    m.pi.restart()
    m.sim.run(25_000)
    told = to_modulation(m, b"IG", mark)
    assert [REQ] in told and [STAGE + 7] in told and ways(m) == {**bus3(m, 7), **out(m, 2)}
