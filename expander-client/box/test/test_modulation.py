# SPDX-License-Identifier: GPL-3.0-or-later
"""Modulation's side of the client mod (box/modulation.c): its request and the two note routes for MIDI learn. Flashed and
on the +Drive."""
from test_client import MOD_REQ, NONE14, w  # noqa: F401

BOX, ANY, ALL = 0x7D, 0x7E, 0x7F


def routes(w, since=0):  # noqa: F811
    return [(m.route, m.src, m.chan, m.inst) for m in w.box.of("NOTE_ROUTE", since) if m.route in (1, 2)]


def test_modulation_is_asked_for_and_gets_the_controllers(w):  # noqa: F811
    assert w.sim.until(lambda: w.lib.sc_md() != NONE14, 20_000)
    w.sim.run(200)
    ask = [m for m in w.box.of("REQUEST") if m.req == MOD_REQ][-1]
    assert ask.rank == 3                                          # shed after Play (4)
    inst = w.lib.sc_md()
    assert routes(w) == [(1, BOX, ALL, inst), (2, ANY, ALL, inst)]   # once each, and none for the computer
    mark = len(w.box.sent)
    w.sim.run(3000)
    assert not routes(w, mark)


def test_the_routes_are_made_again_after_a_replay(w):  # noqa: F811
    assert w.sim.until(lambda: w.lib.sc_md() != NONE14, 20_000)
    w.sim.run(200)
    mark = len(w.box.sent)
    w.pi.restart()
    assert w.sim.until(lambda: len(routes(w, mark)) == 2, 30_000)
    assert {r[1:3] for r in routes(w, mark)} == {(BOX, ALL), (ANY, ALL)}
    assert {r[3] for r in routes(w, mark)} == {w.lib.sc_md()}
