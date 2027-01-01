# SPDX-License-Identifier: GPL-3.0-or-later
"""The master FX on the box (box/master.c): when MASTER is asked for, what goes through it instead of straight out, what plays when
it is refused or shed, its two sidechains, and the Rytm's mix it gets. Modulation's part is played by the test. Flashed and on the
+Drive."""
import pytest

from test_client import GAIN_UNITY, NONE14, on, w  # noqa: F401
from test_inserts import KEY, TYPE, ends, have, need
from test_modulation import m, says, to_modulation  # noqa: F401
from test_trackout import params

PLAIN, DEAREST, WITH_AMP = 21, 22, 24                                   # the builds, as items.toml has them
REQ, OUT, STEM = 47, 207, 211                                     # its request, its ways out, the stems' into it
SENDFX = 13                                                       # the first send FX's PRE L R, POST L R
M1, M2, MIX = 11, 12, 2
MAIN, FX = 0, 2


def inst(w):  # noqa: F811
    return w.lib.sc_mst(0)


def core(w):  # noqa: F811
    """expander-core's own routes from BOX RETURN's outputs to the box: PRE to FX, POST to MAIN"""
    r = {n: v[:2] for (own, n), v in w.port.sess.routes.items() if own == 1}
    return [r.get(n) for n in range(4)]


def straight(w):  # noqa: F811
    ret = w.lib.sc_ret_inst()
    return [((1, ret, k), (0, (FX if k < 2 else MAIN) + (k & 1), 0)) for k in range(4)]


def into(w, src):  # noqa: F811
    """from these four outputs, PRE L R and POST L R, into MASTER"""
    return [((1, src, k), (1, inst(w), 2 + k if k < 2 else k - 2)) for k in range(4)]


@pytest.fixture
def s(m):  # noqa: F811
    """a Sidecar track and a send FX: all that plays into the box's outputs"""
    on(m, 0, 0)
    m.lib.sc_field_set(TYPE, 1)
    m.sim.run(1000)
    assert core(m) == straight(m) and m.lib.sc_sfx(0, 0) != NONE14
    return m


def through(w):  # noqa: F811
    assert inst(w) != NONE14
    assert [have(w)[OUT + k][:3] for k in range(4)] == [((1, inst(w), k), (0, k, 0), GAIN_UNITY) for k in range(4)]
    assert core(w) == into(w, w.lib.sc_ret_inst())
    assert [ends(w, SENDFX + k) for k in range(4)] == into(w, w.lib.sc_sfx(0, 0))


def without(w):  # noqa: F811
    assert core(w) == straight(w) and not [n for n in have(w) if OUT <= n < OUT + 12]
    fx = w.lib.sc_sfx(0, 0)
    assert [ends(w, SENDFX + k) for k in range(4)] == [((1, fx, k), (0, (FX if k < 2 else MAIN) + (k & 1), 0)) for k in range(4)]


def test_none_until_a_kit_has_one(s):
    need(s, [0, 8])
    assert inst(s) == NONE14 and REQ not in [x.req for x in s.box.of("REQUEST")]
    without(s)
    need(s, [M2])
    r = [x for x in s.box.of("REQUEST") if x.req == REQ]
    assert len(r) == 1 and r[0].rank == 7
    through(s)
    assert not [n for n in have(s) if STEM <= n < STEM + 8]       # SRC RET: the Rytm's own mix is not in it


def test_its_way_out_is_there_before_anything_goes_into_it(s):
    mark = len(s.box.sent)
    need(s, [M1])
    all_ = [(x.owner, x.route) for x in s.box.sent[mark:] if x.name == "ROUTE"]
    assert set(all_[:4]) == {(0, n) for n in range(OUT, OUT + 4)}
    assert set(all_[4:]) == {*((1, n) for n in range(4)), *((0, n) for n in range(SENDFX, SENDFX + 4))}
    assert not [x for x in s.box.sent[mark:] if x.name == "UNROUTE"]                     # each turns to it, none is taken down
    assert {x.route for x in s.box.of("ROUTE", mark) if x.flags} == set(range(OUT, OUT + 4))


def test_a_send_fx_that_comes_later_goes_through_it_too(m):  # noqa: F811
    on(m, 0, 0)
    need(m, [M1])
    m.lib.sc_field_set(TYPE, 1)
    m.sim.run(1500)
    through(m)


def test_it_stays_half_a_minute_after_the_last_kit_with_one(s):
    need(s, [M1])
    need(s)
    s.sim.run(20_000)
    through(s)
    need(s, [M1])
    need(s)
    s.sim.run(20_000)                                             # from the last one on
    through(s)
    s.sim.run(12_000)
    assert inst(s) == NONE14 and [x.req for x in s.box.of("RELEASE")] == [REQ]
    without(s)


def test_it_is_released_only_once_all_plays_straight_out_again(s):
    """The runtime ends an instance's routes with it: with the RELEASE first, nothing played on MAIN until the others came."""
    need(s, [M1])
    need(s)
    mark = len(s.box.sent)
    s.sim.run(32_000)
    said = [(x.name, x.owner, x.req if x.name == "RELEASE" else x.route) for x in s.box.sent[mark:]
            if x.name in ("RELEASE", "ROUTE", "UNROUTE")]
    at = said.index(("RELEASE", 0, REQ))
    assert {*(("ROUTE", 1, n) for n in range(4)), *(("ROUTE", 0, n) for n in range(SENDFX, SENDFX + 4))} <= set(said[:at])
    assert not [x for x in said if x[0] == "UNROUTE" and x[1] == 1]
    without(s)


def test_a_kit_with_one_as_it_leaves_keeps_it(s):
    need(s, [M1])
    was = inst(s)
    says(s, *b"IN", *[0] * 27)
    assert s.sim.until(lambda: core(s) == straight(s), 40_000)    # all goes round it already
    need(s, [M1])
    assert inst(s) == was
    through(s)
    s.sim.run(5000)
    through(s)
    assert REQ not in [x.req for x in s.box.of("RELEASE")]


def test_refused_all_plays_straight_out_and_the_next_word_asks_again(s):
    room, s.pi.pool = s.pi.pool, 0
    need(s, [M1])
    assert inst(s) == NONE14 and [x.req for x in s.box.of("REQUEST")].count(REQ) == 1
    without(s)
    s.pi.pool = room
    need(s, [M1, M2])
    through(s)


def test_shed_it_is_passed_dry_until_what_plays_into_it_changes(s):
    need(s, [M1], keys={M1: 1})
    assert ends(s, KEY + 4 * 14)
    mark = len(s.box.sent)
    s.pi.shed(1)                                                  # the track's
    while s.lib.sc_mst(1) == 0:
        s.pi.shed(1)
        s.sim.run(300)
        assert len(s.box.sent) - mark < 2000
    assert all(s.lib.sc_route(OUT + k, 0) & 64 for k in range(4))  # XL_RS_DRY
    assert not [x for x in s.box.sent[mark:] if x.name in ("ROUTE", "UNROUTE") and x.owner == 0 and OUT <= x.route < OUT + 4]
    assert not ends(s, KEY + 4 * 14)
    s.lib.sc_field_set(TYPE, 0)                                   # its send FX went first; another comes, and no new route can be made to a dropped one
    s.sim.run(3000)
    s.lib.sc_field_set(TYPE, 1)
    s.sim.run(1500)
    assert s.lib.sc_sfx(0, 0) != NONE14
    without(s)
    need(s, [M1])                                                 # the next word asks again
    through(s)


def test_after_a_restart_of_the_pi_it_is_all_there_again(s):
    need(s, [M1])
    mark = len(s.box.sent)
    s.pi.restart()
    s.sim.run(25_000)
    assert [REQ] in to_modulation(s, b"IG", mark)
    through(s)


def test_the_dearer_build_is_for_a_send_type_on_one_of_its_slots(s):
    need(s, [M1])
    assert s.lib.sc_mst(3) == PLAIN
    need(s, [], [M2])
    assert s.lib.sc_mst(3) == DEAREST
    through(s)
    need(s, [M1])                                                 # another kit: it stays, so nothing of its tail is cut
    assert s.lib.sc_mst(3) == DEAREST


def test_each_of_its_chains_has_a_sidechain(s):
    need(s, [M1, M2], keys={M1: 11, M2: 14})
    r = have(s)
    assert r[KEY + 4 * 14][:3] == ((0, 9, 0), (1, inst(s), 12), GAIN_UNITY)
    assert [r[KEY + 4 * 15 + k][:3] for k in (0, 1)] == [((0, 10 + k, 0), (1, inst(s), 13), GAIN_UNITY // 2) for k in (0, 1)]


# --- SRC MIX -----------------------------------------------------------------------------------------------------------------------

def mixes(w):  # noqa: F811
    return [v for first, v in params(w, inst(w)) if first == 54]


def test_src_mix_alone_brings_the_stems_and_the_rytms_mix(s):
    s.lib.sc_mix(1, 100 << 8, 0b0000_0010)                        # SD's pan, and off main
    need(s, flags=MIX)
    assert [have(s)[STEM + k][:3] for k in range(8)] == [((0, 2 + k, 0), (1, inst(s), 4 + k), GAIN_UNITY) for k in range(8)]
    through(s)
    assert mixes(s) == [[64, 100, 64, 64, 64, 64, 64, 64, 0b0000_0010, 1]]
    assert to_modulation(s, b"IM") == [[0b0000_0010]]
    s.sim.run(1000)
    assert len(mixes(s)) == 1                                     # said once
    need(s, [M1])
    s.lib.sc_mix(1, 20 << 8, 0)
    s.sim.run(500)
    assert len(mixes(s)) == 1 and not ends(s, STEM)               # SRC RET: nothing to say


@pytest.mark.parametrize("stem,track,bit", [(0, 0, 3), (1, 1, 1), (2, 3, 7), (3, 4, 2), (4, 5, 0), (5, 7, 5), (6, 9, 4), (7, 10, 6)])
def test_a_stem_has_its_own_voices_pan_and_route(s, stem, track, bit):
    need(s, flags=MIX)
    s.lib.sc_mix(track, 127 << 8, 1 << bit)
    s.sim.run(500)
    assert mixes(s)[-1] == [127 if k == stem else 64 for k in range(8)] + [1 << stem, 1]
    assert to_modulation(s, b"IM")[-1] == [1 << stem]


def test_an_amp_has_a_build_of_its_own_until_a_send_type_needs_the_dearest(s):  # noqa: F811
    need(s, [M1])
    assert s.lib.sc_mst(3) == PLAIN
    need(s, [M1], amps=[M1])
    assert s.lib.sc_mst(3) == WITH_AMP
    through(s)
    need(s, [M1])                                                 # another kit: it stays
    assert s.lib.sc_mst(3) == WITH_AMP
    need(s, [M1], [M1 + 1], amps=[M1])
    assert s.lib.sc_mst(3) == DEAREST
    need(s, [M1], amps=[M1])                                      # that one has AMP too
    assert s.lib.sc_mst(3) == DEAREST
    through(s)


def test_with_no_room_for_amp_the_rest_of_it_plays(s):  # noqa: F811
    need(s, [M1])
    s.pi.pool = s.pi.used()
    need(s, [M1], amps=[M1])
    s.sim.run(1500)
    assert s.lib.sc_mst(3) == PLAIN
    through(s)
    s.pi.pool += 10
    need(s, [M1])
    need(s, [M1], amps=[M1])                                      # asked for again with the next kit that has one
    assert s.lib.sc_mst(3) == WITH_AMP
    through(s)
