# SPDX-License-Identifier: GPL-3.0-or-later
"""The SCOPE page on the box's screen (services/library/scope_page.cpp) with the RECORDER service, which hears the channels: the sound
and turns of golden/scope.script give the pictures 0.5.3's own page draws for them (golden/scope.txt, scope_oracle.cpp)."""
from pathlib import Path

import pytest

from lib_world import needs_c
from test_box_lists import Box
from test_library_pages import GOLDEN, SIDECAR_CODE, same

pytestmark = needs_c
HERE = Path(__file__).with_name("golden")
GOLDEN.update({f"scope {n}": bytes.fromhex(h) for n, h in map(str.split, open(HERE / "scope.txt"))})
SCOPE, REC = 9, 7
A, B, C = range(3)
WAVE, METERS = (11, 32), (34, 48)


@pytest.fixture
def x(tmp_path):
    x = Box(tmp_path, code=SCOPE)                                 # (from REC, which Page opens)
    x.w.run(300)
    return x


def title(x):
    x.w.run(300)
    return x.words(2, 2).split()[0]


def click(x, period, amp=-0.8):
    x.pi.input(x.w.port, 0, period, amp)


def rows(picture, y0, y1):
    return picture[16 * y0:16 * y1]


def draws(x, ms):
    """The pictures that came meanwhile: the moments of their DRAWs."""
    x.glass.take()
    x.w.run(ms)
    return sorted({d[0] for d in x.glass.take()})


def without_gap(picture):
    """A sweep's picture of a steady sound, its cursor's two clear columns filled like the one beside them; and where they were."""
    grid = [[picture[16 * y + c // 8] >> (7 - c % 8) & 1 for c in range(128)] for y in range(64)]
    lit = [any(grid[y][c] for y in range(*WAVE)) for c in range(128)]
    gap = [c for c in range(128) if not lit[c]]
    beside = next(c for c in range(128) if c not in gap)
    for y in range(*WAVE):
        for c in gap:
            grid[y][c] = grid[y][beside]
    return bytes(int("".join(map(str, grid[y][k:k + 8])), 2) for y in range(64) for k in range(0, 128, 8)), gap


def test_its_pictures_are_0_5_3s(x):
    click(x, 0), x.w.run(5000)                                    # what sounded before is off the meters
    shown = 0
    for line in open(HERE / "scope.script"):
        what, *a = line.split() if line.strip() and line[0] != "#" else ("",)
        if what == "click":
            click(x, int(a[0]), float(a[1]))
        elif what == "turn":
            x.turn("ABC".index(a[0]), int(a[1]), ms=400)
        elif what == "wait":
            x.w.run(int(a[0]))
        elif what == "show":
            name, got = f"scope {a[0]}", x.rows(0, 64)
            if a[0].endswith(("171ms", "1.4s")):                  # a sweep: where its cursor stands is a matter of the moment
                want, _ = without_gap(GOLDEN[name])
                got, gap = without_gap(got)
                assert len(gap) in (1, 2)
                same(got, name, (0, WAVE[0])), same(got, name, (WAVE[1], 64))
                assert rows(got, *WAVE) == rows(want, *WAVE)
            else:
                same(got, name)
            shown += 1
    assert shown == 11


def test_its_key_opens_and_closes_it_and_the_ring_has_it(x):
    assert title(x) == "SCOPE"
    assert {"PUSH A", "PUSH B", "PUSH C", "NO"} <= x.mask() and not {"PUSH D", "T1", "T9"} & x.mask()
    x.open(SCOPE)
    assert x.closed()
    x.open(REC)
    x.press("RIGHT")
    assert title(x) == "SCOPE"
    x.press("RIGHT")
    assert title(x) == "SAMPLE"


def test_the_menu_and_the_map_have_it(x):
    x.press("NO")
    x.open(SIDECAR_CODE), x.press("YES")
    for _ in range(20):
        menu = [x.words(y, 2) for y in range(11, 53)]
        if any(w.startswith("SCOPE") for w in menu):
            break
        x.press("DOWN")
    assert any(w.startswith("SCOPE") for w in menu)
    x.open(SIDECAR_CODE), x.press("NO")
    assert x.closed()
    x.tell(b"PM\x01"), x.answer(), x.w.run(100)
    assert x.leds()[SCOPE - 1]


def test_it_draws_less_while_the_rytm_plays_and_a_turn_shows_at_once(x):
    click(x, 397)                                                 # never the same picture twice
    x.w.run(1000)
    still = len(draws(x, 2000))
    assert 16 <= still <= 31                                      # 15 a second at most
    x.play(1), x.w.run(300)
    playing = len(draws(x, 2000))
    assert 8 <= playing <= 11                                     # 5 a second
    draws(x, 210)
    before = rows(x.rows(0, 64), 56, 64)
    x.turn(B, 1, ms=60)
    assert rows(x.rows(0, 64), 56, 64) != before


def test_nothing_runs_once_it_is_closed(x):
    click(x, 397), x.w.run(500)
    x.press("NO")
    x.w.run(2500)                                                 # what RECORDER was asked for ends by itself
    assert x.closed() and not draws(x, 1000)
    x.open(SCOPE), x.w.run(600)
    assert rows(x.rows(0, 64), *WAVE) != rows(GOLDEN["scope silent"], *WAVE)
