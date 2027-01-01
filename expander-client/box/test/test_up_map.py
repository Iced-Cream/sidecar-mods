# SPDX-License-Identifier: GPL-3.0-or-later
"""UP held alone asks Library for the map of the shortcuts, and TRK's LED blinks while a page of Sidecar's has the keys
(box/up_map.c). Library's part is played by the test. Flashed and on the +Drive."""
from test_client import w  # noqa: F401
from test_pages import key
from test_recorder import r, to_library, want  # noqa: F401

TRK_LED, WHITE = 100, 0x6F                              # sidecar_host.c's


def told(r, since):  # noqa: F811
    return to_library(r, b"PM", since)


def hold(r, ms, *names):  # noqa: F811
    """what Library heard while the keys are down, and as they are let go"""
    since = len(r.box.sent)
    for n in names:
        key(r, n, 1)
    r.sim.run(ms)
    down, since = told(r, since), len(r.box.sent)
    for n in reversed(names):
        key(r, n, 0)
    r.sim.run(200)
    return down, told(r, since)


def test_up_held_alone_asks_for_the_map_until_it_is_let_go(r):  # noqa: F811
    assert hold(r, 600, "UP") == ([[1]], [[0]])
    assert hold(r, 300, "UP") == ([], [])
    want(r)                                             # over a page too
    assert hold(r, 2000, "UP") == ([[1]], [[0]])


def test_up_with_another_key_is_no_map(r):  # noqa: F811
    assert hold(r, 900, "UP", "T7")[0] == hold(r, 900, "FUNC", "UP")[0] == hold(r, 900, "T1", "UP")[0] == []
    assert hold(r, 600, "UP") == ([[1]], [[0]])


def test_up_is_the_cursor_of_stocks_menus(r):  # noqa: F811
    r.lib.fc_overlay(1), r.sim.run(100)
    assert hold(r, 900, "UP") == ([], [])
    since = len(r.box.sent)
    key(r, "UP", 1), r.sim.run(600)
    r.lib.fc_overlay(0), r.sim.run(900)                 # it was the menu's: none as the menu goes, either
    key(r, "UP", 0), r.sim.run(100)
    assert told(r, since) == []


def test_trks_led_blinks_while_a_page_has_the_keys(r):  # noqa: F811
    def seen():
        got = []
        for _ in range(40):
            got.append(r.lib.sc_led(TRK_LED)), r.sim.run(50)
        return got
    assert set(seen()) == {-1}
    want(r)
    got = seen()
    assert set(got) == {0, WHITE} and abs(got.count(WHITE) - 20) <= 2
    assert 3 <= sum(a != b for a, b in zip(got, got[1:])) <= 5
    r.lib.fc_overlay(1), r.sim.run(100)
    assert set(seen()) == {-1}
    r.lib.fc_overlay(0), want(r, 0)
    assert set(seen()) == {-1}
