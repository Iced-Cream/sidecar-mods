# SPDX-License-Identifier: GPL-3.0-or-later
"""Messages in a box over the Rytm's screen (box/msg_box.c): Library's offers and how long they stay, what a shortcut without its page
says, and the touchscreen's. Library's part is played by the test. Flashed and on the +Drive."""
import ctypes

import pytest

from test_client import NONE14, w  # noqa: F401
from test_display import plugged
from test_pages import STACK, tap
from test_recorder import r, to_library, want  # noqa: F401
from test_src_view import CLOSED, GRANULAR, SHOWS, drawn, src

OFFER = b"PZ"
UP_AGAIN, SEEN, REFUSED = [1], [2, 1], [2, 0]


def popup(w):  # noqa: F811
    w.lib.sc_popup.restype = ctypes.c_char_p
    return w.lib.sc_popup().decode()


def offer(w):  # noqa: F811
    w.pi._send(w.port, "MSG", owner=0, inst=w.lib.sc_library(), data=OFFER)
    w.sim.run(100)


def said(w, mark):  # noqa: F811
    return to_library(w, b"PZ", mark)


def test_a_box_comes_up_for_0_8_s_over_stocks_screen(r):  # noqa: F811
    mark = len(r.box.sent)
    offer(r)
    assert said(r, mark) == [UP_AGAIN] and r.lib.sc_picture() != CLOSED and r.lib.xb_screen_state() == 0
    assert drawn(r) == SHOWS
    r.sim.run(500)
    assert r.lib.sc_picture() == SHOWS
    r.sim.run(400)
    assert r.lib.sc_picture() == CLOSED and said(r, mark) == [UP_AGAIN, SEEN]


def test_the_newest_takes_the_place_of_the_one_before(r):  # noqa: F811
    mark = len(r.box.sent)
    offer(r), drawn(r), r.sim.run(500), offer(r), r.sim.run(500)
    assert r.lib.sc_picture() == SHOWS and said(r, mark) == [UP_AGAIN, UP_AGAIN]
    r.sim.run(500)
    assert said(r, mark) == [UP_AGAIN, UP_AGAIN, SEEN]


def test_one_without_a_frame_is_given_up(r):  # noqa: F811
    mark = len(r.box.sent)
    offer(r), r.sim.run(2500)
    assert r.lib.sc_picture() == CLOSED and said(r, mark) == [UP_AGAIN, REFUSED]


def test_a_page_of_an_expanders_keeps_the_screen(r):  # noqa: F811
    want(r, 1), r.sim.run(200)
    mark = len(r.box.sent)
    offer(r)
    assert said(r, mark) == [REFUSED]
    want(r, 0), r.sim.run(200), offer(r), drawn(r)
    want(r, 1), r.sim.run(200)                                    # and one that opens takes it away
    assert said(r, mark) == [REFUSED, UP_AGAIN, SEEN] and r.lib.sc_picture() == CLOSED


def test_over_the_src_view_the_picture_stays_when_the_box_goes(r):  # noqa: F811
    src(r, 0, GRANULAR), drawn(r)
    mark = len(r.box.sent)
    offer(r), r.sim.run(1000)
    assert said(r, mark) == [UP_AGAIN, SEEN] and r.lib.sc_picture() == SHOWS
    offer(r), r.lib.sc_src(0, 0, -1), r.sim.run(200)              # the page goes under it
    assert r.lib.sc_picture() == SHOWS
    r.sim.run(1000)
    assert r.lib.sc_picture() == CLOSED


def test_a_link_that_goes_takes_it_away(r):  # noqa: F811
    offer(r), drawn(r)
    r.pi.restart()
    assert r.sim.until(lambda: r.lib.sc_picture() == CLOSED, 600)
    assert r.sim.until(lambda: r.lib.sc_library() != NONE14, 60_000)
    r.sim.run(300)
    mark = len(r.box.sent)
    r.sim.run(1500)
    assert not said(r, mark)


@pytest.mark.parametrize("key, code", [("T1", 1), ("T8", 8)])
def test_a_key_of_the_touchscreens_without_one_says_so(r, key, code):  # noqa: F811
    mark = len(r.box.sent)
    assert tap(r, "UP", key)[1] == STACK
    r.sim.run(300)
    assert said(r, mark) == [[0, code, 1]] and not popup(r)


@pytest.mark.parametrize("key, code", [("T1", 1), ("T6", 6), ("T7", 7), ("T10", 10)])
def test_with_a_touchscreen_the_rytm_names_the_page_there(w, key, code):  # noqa: F811
    plugged(w)
    mark = len(w.box.sent)
    tap(w, "UP", key), w.sim.run(300)
    assert said(w, mark) == [[0, code, 0]]


@pytest.mark.parametrize("key", ["T1", "T6", "T7", "T11", "T14", "YES"])
def test_without_an_expander_a_shortcut_says_no_sidecar(w, key):  # noqa: F811
    w.sim.run(500)
    w.link.cut(), w.sim.run(5000)                                 # (the box hears nothing for a while, and gives it up)
    popup(w)
    tap(w, "UP", key), w.sim.run(200)
    assert popup(w) == "NO SIDECAR"
    assert popup(w) == ""
