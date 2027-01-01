# SPDX-License-Identifier: GPL-3.0-or-later
"""The insert effects on the box (box/inserts.c): which track's INSERT is asked for, the voice's way through it, what plays
when it is refused or shed, its sidechain's sources, SEND FX INS, and what the box and Modulation tell each other. Modulation's
part is played by the test. Flashed and on the +Drive."""
import pytest

from test_client import GAIN_UNITY, KEYS, NONE14, on, w  # noqa: F401
from test_modulation import m, says, to_modulation, want  # noqa: F401
from test_pages import STACK, tap
from test_trackout import DRY_GAIN, LEV, OUT, PAN, POST, PRE, TRK, UNIT, params, put, routes, values

INS, OUT_ST = 34, 25
INS_OUT, SM, KEY = 183, 219, 363                                  # the routes out of the INSERTs, and the sidechains'
RANK = 48
PLAIN, WITH_AMP = 19, 23                                         # the builds, as items.toml has them
BASE, WID, ROUT, TYPE = 2, 3, 1, 0


def need(w, chains=(), sends=(), keys={}, flags=0, amps=()):  # noqa: F811
    """what Modulation says of the kit's chains"""
    n = [int(c in chains or c in sends or c in amps) | (c in sends) << 1 | (c in amps) << 2 for c in range(13)]
    says(w, *b"IN", *n, *[keys.get(c, -1) + 1 for c in range(13)], flags)
    w.sim.run(1500)


def have(w):  # noqa: F811
    return {r[1]: (*v[:3], bool(v[3]) if len(v) > 3 else None) for r, v in w.port.sess.routes.items() if r[0] == 0}


def ends(w, n):  # noqa: F811
    r = have(w).get(n)
    return r and r[:2]


def way(w, t):  # noqa: F811
    """track t's group, its way through its INSERT, and its TRACK OUT's first output"""
    return [ends(w, n) for n in (t, 114 + t, INS_OUT + 2 * t, INS_OUT + 2 * t + 1, 30 + 7 * t)]


def inst(w, t):  # noqa: F811
    return w.lib.sc_ins(t, 0)


def through(w, t):  # noqa: F811
    g, x, s = w.lib.sc_req(t, 1), inst(w, t), w.lib.sc_trk(t, 0)
    assert NONE14 not in (g, x, s)
    return [((1, g, 0), (1, x, 0)), ((1, g, 1), (1, x, 1)), ((1, x, 0), (1, s, 0)), ((1, x, 1), (1, s, 1)), ((1, s, 0), (0, 4 + UNIT[t], 0))]


def round_it(w, t):  # noqa: F811
    g, s = w.lib.sc_req(t, 1), w.lib.sc_trk(t, 0)
    return [((1, g, 0), (1, s, 0)), ((1, g, 1), (1, s, 1)), None, None, ((1, s, 0), (0, 4 + UNIT[t], 0))]


def asked(w, since=0):  # noqa: F811
    return [x.req - INS for x in w.box.of("REQUEST", since) if INS <= x.req < INS + 12]


# --- the way through -----------------------------------------------------------------------------------------------------

def test_no_insert_until_a_kit_has_one_for_a_track_of_sidecars(m):  # noqa: F811
    on(m, 0, 0)
    assert way(m, 0) == round_it(m, 0) and not asked(m)
    need(m, [5])                                                  # MT and HT, neither on a machine of Sidecar's
    assert not asked(m)
    on(m, 7, 0)
    m.sim.run(1000)
    assert set(asked(m)) == {7} and m.box.of("REQUEST")[-1].rank == RANK + 7
    assert way(m, 7) == through(m, 7) and way(m, 0) == round_it(m, 0)


@pytest.mark.parametrize("voice,tracks", enumerate([(0,), (4,), (1,), (5,), (8, 9), (6, 7), (10, 11), (2, 3)]))
def test_the_chains_are_numbered_as_upstream_numbers_the_voices(m, voice, tracks):  # noqa: F811
    """BD BT SD LT CH/OH MT/HT CY/CB RS/CP, not the order of the Rytm's tracks"""
    for t in range(12):
        on(m, t, 0)
    need(m, [voice])
    assert set(asked(m)) == set(tracks)


def test_only_the_routes_out_of_an_insert_have_the_flag(m):  # noqa: F811
    on(m, 0, 0)
    need(m, [0])
    flagged = {x.route for x in m.box.of("ROUTE") if x.flags}
    assert way(m, 0) == through(m, 0) and {INS_OUT, INS_OUT + 1} <= flagged
    assert flagged - {INS_OUT, INS_OUT + 1} <= {144, 145}         # the recorder's of this voice, which comes after its INSERT too


def test_the_voice_is_never_without_a_way_as_it_comes(m):  # noqa: F811
    """its way on is there before the voice goes into it"""
    on(m, 0, 0)
    mark = len(m.box.sent)
    need(m, [0])
    order = [x.route for x in m.box.sent[mark:] if x.name == "ROUTE" and x.route in (0, 114, INS_OUT, INS_OUT + 1)]
    assert order[:2] == [INS_OUT, INS_OUT + 1] and set(order[2:]) == {0, 114}


def test_a_kit_without_it_leaves_it_in_place(m):  # noqa: F811
    on(m, 0, 0)
    need(m, [0])
    mark = len(m.box.sent)
    need(m)
    need(m, [0])
    assert way(m, 0) == through(m, 0) and not asked(m, mark) and not [x for x in m.box.sent[mark:] if x.name in ("ROUTE", "UNROUTE", "RELEASE")]


def test_modulation_hears_of_each_new_one(m):  # noqa: F811
    on(m, 0, 0)
    on(m, 7, 0)
    need(m, [0, 5])
    assert sorted(to_modulation(m, b"IG")) == [[18], [25], [INS], [INS + 7]]      # (and the TRACK OUTs)
    mark = len(m.box.sent)
    m.pi.restart()
    m.sim.run(25_000)
    assert sorted(to_modulation(m, b"IG", mark))[-2:] == [[INS], [INS + 7]] and to_modulation(m, b"IN", mark)
    assert way(m, 0) == through(m, 0) and way(m, 7) == through(m, 7)


def test_it_runs_in_stereo_with_the_machine(m):  # noqa: F811
    on(m, 0, 0)
    need(m, [0])
    st = lambda: [v for first, v in params(m, inst(m, 0)) if first == OUT_ST]   # noqa: E731
    assert st() == [[0]]
    put(m, OUT, 0, PRE)
    put(m, OUT, 0, TRK)
    assert st() == [[0], [1], [0]]


def test_never_granted_the_voice_goes_round_it(m):  # noqa: F811
    on(m, 0, 0)
    m.pi.pool = 0
    need(m, [0])
    assert asked(m) and inst(m, 0) == NONE14 and way(m, 0) == round_it(m, 0)


def test_one_no_kit_needs_makes_room_for_one_that_is(m):  # noqa: F811
    on(m, 0, 0)
    on(m, 1, 0)
    need(m, [0])
    m.pi.pool = m.pi.used()                                       # exactly what is there now
    need(m, [2])                                                  # SD
    m.sim.run(2000)
    assert inst(m, 0) == NONE14 and way(m, 0) == round_it(m, 0) and way(m, 1) == through(m, 1)
    assert [x.req for x in m.box.of("RELEASE")] == [INS]


def test_an_amp_brings_the_build_that_has_it(m):  # noqa: F811
    on(m, 0, 0)
    on(m, 1, 0)
    need(m, [0, 2])
    assert [m.lib.sc_ins(t, 2) for t in (0, 1)] == [PLAIN, PLAIN]
    mark = len(m.box.sent)
    need(m, [0, 2], amps=[0])
    assert [m.lib.sc_ins(t, 2) for t in (0, 1)] == [WITH_AMP, PLAIN] and asked(m, mark) == [0]
    assert way(m, 0) == through(m, 0) and to_modulation(m, b"IG", mark) == [[INS]]
    order = [x.route for x in m.box.sent[mark:] if x.name == "ROUTE" and x.route in (0, 114, INS_OUT, INS_OUT + 1)]
    assert order.index(INS_OUT) < len(order) - 1 - order[::-1].index(0)      # its way out, then the voice into it
    mark = len(m.box.sent)
    need(m, [0, 2])                                               # another kit: it stays
    assert m.lib.sc_ins(0, 2) == WITH_AMP and not asked(m, mark)


def test_with_no_room_for_amp_the_rest_of_the_chain_plays(m):  # noqa: F811
    on(m, 0, 0)
    need(m, [0])
    m.pi.pool = m.pi.used()
    need(m, amps=[0])
    m.sim.run(1500)
    assert m.lib.sc_ins(0, 2) == PLAIN and way(m, 0) == through(m, 0)
    mark = len(m.box.sent)
    m.sim.run(3000)
    assert not asked(m, mark)                                     # and it is not asked for over and over
    m.pi.pool += 10
    need(m, [0])
    need(m, amps=[0])
    assert m.lib.sc_ins(0, 2) == WITH_AMP and way(m, 0) == through(m, 0)


def test_an_amp_no_kit_needs_makes_room_for_an_insert_that_is(m):  # noqa: F811
    on(m, 0, 0)
    on(m, 1, 0)
    need(m, amps=[0])
    need(m, [0])
    m.pi.pool = m.pi.used()
    need(m, [0, 2])
    m.sim.run(1500)
    assert [m.lib.sc_ins(t, 2) for t in (0, 1)] == [PLAIN, PLAIN] and way(m, 0) == through(m, 0) and way(m, 1) == through(m, 1)


def test_a_shed_one_is_passed_dry_on_its_routes(m):  # noqa: F811
    on(m, 0, 0)
    need(m, [0])
    mark = len(m.box.sent)
    m.pi.shed(1)
    m.sim.run(1000)                                               # (the runtime's own tests have what it passes; the model has none of that)
    assert m.lib.sc_ins(0, 1) == 1 and all(m.lib.sc_route(n, 0) & 64 for n in (INS_OUT, INS_OUT + 1))        # XL_RS_DRY
    assert not [x for x in m.box.sent[mark:] if x.name in ("ROUTE", "UNROUTE") and x.route in (0, 114, 30, INS_OUT, INS_OUT + 1)]
    put(m, OUT, 0, PRE)                                           # nothing of its way changes with this
    assert m.lib.sc_ins(0, 1) == 1
    m.pi.shed(1)                                                  # TRACK OUT too: no route can be made to the dropped one
    m.sim.run(1000)
    assert m.lib.sc_ins(0, 1) == 0 and inst(m, 0) == NONE14 and ends(m, 30) == ((1, m.lib.sc_req(0, 1), 0), (0, 4, 0))


def test_without_a_track_out_it_goes_on_at_the_voice_gain(m):  # noqa: F811
    on(m, 0, 0)
    need(m, [0])
    m.pi.shed(3)                                                  # the INSERT first, then TRACK OUT
    m.sim.run(1000)
    assert m.lib.sc_trk(0, 0) == NONE14
    g = m.lib.sc_req(0, 1)
    assert have(m)[30][:3] == ((1, g, 0), (0, 4, 0), DRY_GAIN) and way(m, 0)[:4] == [None] * 4


# --- the sidechains' sources ------------------------------------------------------------------------------------------------

def keyed(w, n):  # noqa: F811
    return [have(w)[KEY + 4 * n + k][:3] for k in range(4) if KEY + 4 * n + k in have(w)]


@pytest.mark.parametrize("source,want_", [(0, [(2, 1)]), (11, [(9, 1)]), (3, [(4, 1)]), (12, [(10, 1)]), (13, [(11, 1)]), (14, [(10, 2), (11, 2)])])
def test_a_source_of_the_rytms_is_its_channel(m, source, want_):  # noqa: F811
    on(m, 0, 0)
    need(m, [0], keys={0: source})
    assert keyed(m, 0) == [((0, ch, 0), (1, inst(m, 0), 2), GAIN_UNITY // part) for ch, part in want_]
    need(m, [0])
    assert keyed(m, 0) == []


def test_a_voice_as_source_is_heard_before_its_chain_from_both_its_tracks(m):  # noqa: F811
    for t in (0, 6, 7):                                           # BD, and MT and HT, which are one voice
        on(m, t, 0)
    need(m, [0, 5], keys={0: 15 + 5})
    groups = [m.lib.sc_req(t, 1) for t in (6, 7)]
    assert keyed(m, 0) == [((1, g, side), (1, inst(m, 0), 2), GAIN_UNITY // 2) for g in groups for side in (0, 1)]


# --- the send FX's chains ------------------------------------------------------------------------------------------------------

def test_bus_1s_sidechain_and_its_dearer_build(m):  # noqa: F811
    m.lib.sc_field_set(TYPE, 1)
    m.sim.run(1000)
    assert m.lib.sc_sfx_item(0) == 0
    need(m, [8], keys={8: 2})
    fx = m.lib.sc_sfx(0, 0)
    assert m.lib.sc_sfx_item(0) == 0 and keyed(m, 12) == [((0, 4, 0), (1, fx, 2), GAIN_UNITY)]
    mark = len(m.box.sent)
    need(m, [], [8], {8: 2})
    assert m.lib.sc_sfx_item(0) == 1 and m.lib.sc_sfx(0, 0) != NONE14 and to_modulation(m, b"IG", mark) == [[16]]
    assert keyed(m, 12)[0][1] == (1, m.lib.sc_sfx(0, 0), 2)
    mark = len(m.box.sent)
    need(m)                                                       # another kit: it stays, so nothing of its tail is cut
    assert m.lib.sc_sfx_item(0) == 1 and 16 not in [x.req for x in m.box.of("REQUEST", mark)]
    m.lib.sc_field_set(TYPE, 0)
    m.sim.run(3000)
    m.lib.sc_field_set(TYPE, 1)
    m.sim.run(1000)
    assert m.lib.sc_sfx_item(0) == 0


def test_the_kits_base_and_width_go_to_the_page_and_back(m):  # noqa: F811
    m.sim.run(300)
    assert to_modulation(m, b"IB") == [[0, 0, 0, 0, 127], [1, 0, 0, 0, 127]]
    mark = len(m.box.sent)
    m.lib.sc_field_set(8 + TYPE, 2)
    m.lib.sc_field_set(8 + ROUT, 1)
    m.lib.sc_field_set(8 + BASE, 30)
    m.sim.run(300)
    assert to_modulation(m, b"IB", mark) == [[1, 2, 1, 30, 127]]
    mark, edits = len(m.box.sent), m.lib.sc_edited()
    says(m, *b"IB", 1, 44, 90)                                    # turned on the INSERT page
    m.sim.run(300)
    assert (m.lib.sc_field(8 + BASE), m.lib.sc_field(8 + WID)) == (44, 90) and m.lib.sc_edited() == edits + 1
    assert not to_modulation(m, b"IB", mark)


def test_the_touchscreens_out_row_sets_the_kit(m):  # noqa: F811
    """'I' 'V' voice field value: the voice as upstream numbers them (SD is 2 there and the box's 1, CH/OH 4 and 6)"""
    def touch(*what):
        says(m, *b"IV", *what)
        m.sim.run(300)
    on(m, 1, 0)
    mark, edits = len(m.box.sent), m.lib.sc_edited()
    for what in ((2, OUT, POST), (2, LEV, 80), (2, PAN, 0), (4, 3, 127)):
        touch(*what)
    assert [m.lib.sc_out(f, 1) for f in (OUT, LEV, PAN)] == [POST, 80, 0] and m.lib.sc_out(3, 6) == 127
    assert m.lib.sc_edited() == edits + 4 and params(m, m.lib.sc_trk(1, 0), mark)[-1] == (0, values(POST, 80, 0))
    for what in ((2, LEV, 80), (2, OUT, 3), (2, LEV, 128), (2, 4, 1), (8, LEV, 1)):       # as it is, or no such thing
        touch(*what)
    assert m.lib.sc_edited() == edits + 4


# --- the pages ---------------------------------------------------------------------------------------------------------------------

def test_yes_goes_from_insert_out_to_insert_and_back(m):  # noqa: F811
    assert tap(m, "UP", "AMP")[1] == STACK
    m.sim.run(200)
    assert m.lib.sc_page_top()
    mark = len(m.box.sent)
    tap(m, "YES")
    assert to_modulation(m, b"PO", mark) == [[35]]
    want(m)
    m.sim.run(200)
    assert not m.lib.sc_page_top() and m.lib.sc_md_page() == 2
    says(m, *b"IO")
    m.sim.run(200)
    assert m.lib.sc_page_top() and m.lib.sc_md_page() == 0
