# SPDX-License-Identifier: GPL-3.0-or-later
"""The map of Sidecar's shortcuts while UP is held alone (services/library/pages.cpp), which the client mod asks for
(../../box/up_map.c). README.md."""
import pytest

from lib_world import needs_c
from test_box_lists import Box
from test_library_pages import REC, SIDECAR_CODE

pytestmark = needs_c
TITLE = "UP + KEY"


def title(x):
    return x.words(2, 2)


@pytest.fixture
def x(tmp_path):
    return Box(tmp_path)


def up_map(x, on):
    x.tell(bytes([*b"PM", on]))
    x.answer()
    x.w.run(100)


def lit(x):
    return [k + 1 for k, c in enumerate(x.leds() or []) if c]


def test_up_shows_the_map_over_the_rytms_screen_and_takes_it_away(tmp_path):
    x = Box(tmp_path)
    x.press("NO")
    assert x.closed() and x.leds() is None
    up_map(x, 1)
    assert title(x).startswith(TITLE) and not x.closed()
    assert {7, 10, 11, 12, 13} <= set(lit(x))
    up_map(x, 0)
    assert x.closed() and x.leds() is None
    x.tell(b"PM\x01", ms=5), x.tell(b"PM\x00")                    # let go before the box opened it
    x.answer()
    assert x.closed()
    x.open(SIDECAR_CODE)
    assert title(x).startswith("SIDECAR")


def test_the_map_over_a_page_gives_the_page_back(x):
    before = x.picture()
    up_map(x, 1)
    assert title(x).startswith(TITLE)
    up_map(x, 0)
    assert x.picture() == before and x.leds() is None
    up_map(x, 1), x.open(REC), up_map(x, 0)                       # UP + T7 meanwhile: that page stays
    assert title(x).startswith("REC")
    up_map(x, 1), x.press("NO"), up_map(x, 0)
    assert x.closed()


def test_a_page_that_up_scrolls_keeps_up(x):
    x.press("YES")
    before = x.picture()
    up_map(x, 1)
    assert x.picture() == before
    up_map(x, 0)
    assert x.picture() == before and not x.closed()
