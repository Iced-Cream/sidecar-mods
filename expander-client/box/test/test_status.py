# SPDX-License-Identifier: GPL-3.0-or-later
"""Library's pages from the box's side (box/status.c): their shortcuts, the Expander menu's row, what SIDECAR and SYSTEM are
told, and a page of Play's opened over them. Library's part is played by the test. Flashed and on the +Drive."""
import pytest

from test_client import SLOTS, on, w  # noqa: F401
from test_midi import MIDI
from test_pages import GRID, ON_TOP, OUT, STACK, STOCK, pi, tap
from test_play import p as play_answers  # noqa: F401
from test_play import told, tracks
from test_recorder import r, to_library, want  # noqa: F401
from test_sendfx import CHORUS, ROUT, STUTTER, TYPE
from test_sendfx import put as put_fx
from test_users import lib

NONE = 0x7F
PLAITS, SAMPLER_AT, WAVETABLE = 0, 7, 5                      # items.toml's order
DOWN_TO = {"YES": 10, "T10": 10, "T7": 7, "T11": 11, "T12": 12, "T13": 13}


def said(w):  # noqa: F811
    m = to_library(w, b"PT")[-1]
    ip = sum(b << 7 * k for k, b in enumerate(m[12:]))
    return m[:8], m[8:12], ".".join(str(ip >> s & 255) for s in (24, 16, 8, 0))


@pytest.mark.parametrize("key", DOWN_TO)
def test_up_and_a_key_ask_for_a_page_open_or_not(r, key):  # noqa: F811
    mark = len(r.box.sent)
    assert tap(r, "UP", key) == [STOCK, STACK]
    want(r)
    assert tap(r, "UP", key)[1] == STACK
    assert to_library(r, b"PO", mark) == [[DOWN_TO[key]]] * 2 and r.lib.sc_rec_page() == ON_TOP


def test_the_expander_menus_row_opens_library_page(r):  # noqa: F811
    r.lib.xn_menu(r.lib.sc_place())
    r.sim.run(200)
    assert r.lib.sc_rec_page() == ON_TOP
    top = [m for m in r.box.sent if m.name == "PAGE_TOP"][-1]
    assert (top.inst, top.page) == (r.lib.sc_library(), 0x7F)
    want(r, 0)
    assert r.lib.sc_rec_page() == OUT


def test_library_hears_each_voices_machine(r):  # noqa: F811
    w = r  # noqa: F811
    assert said(w) == ([NONE] * 8, [0, 0, 0, 0], "0.0.0.0") and len(to_library(w, b"PT")) == 1
    on(w, 0, PLAITS), on(w, 4, WAVETABLE)
    assert said(w)[0] == [0x00, NONE, NONE, 0x28, NONE, NONE, NONE, NONE]
    on(w, 3, SAMPLER_AT)                                     # CP, on RS's voice
    assert said(w)[0][2] == 0x21
    on(w, 2, PLAITS)                                         # RS comes first
    assert said(w)[0][2] == 0x00
    w.lib.sc_set_machine(10, MIDI)
    w.sim.run(1000)
    assert said(w)[0][7] == 0x01
    n = len(to_library(w, b"PT"))
    w.sim.run(3000)
    assert len(to_library(w, b"PT")) == n                    # only what is new


def test_and_the_send_fx_and_the_network(r):  # noqa: F811
    w = r  # noqa: F811
    put_fx(w, 0, TYPE, CHORUS), put_fx(w, 1, TYPE, STUTTER), put_fx(w, 1, ROUT, 1)
    w.pi.set_net((192, 168, 1, 40), 80, "expander")
    w.sim.run(1500)
    assert said(w)[1:] == ([CHORUS, 0, STUTTER, 1], "192.168.1.40")


def test_a_library_that_starts_over_is_told_again(r):  # noqa: F811
    on(r, 0, WAVETABLE)
    mark = len(r.box.sent)
    r.pi.restart()
    r.sim.run(20_000)
    got = to_library(r, b"PT", mark)
    assert got and got[-1][0] == 0x28


def test_plays_page_goes_over_librarys(play_answers):  # noqa: F811
    w = play_answers  # noqa: F811
    w.sim.run(4000)
    want(w)
    mark = len(w.box.sent)
    lib(w, *b"PO", 6)
    w.sim.run(100)
    assert told(w, mark, 0x49)[-1][-1] == 6
    pi(w, "PAGE_WANT", owner=w.lib.sc_place(), inst=w.lib.sc_play(1), open=1)
    w.sim.run(100)
    assert w.lib.sc_page_in() == ON_TOP
    pi(w, "PAGE_WANT", owner=w.lib.sc_place(), inst=w.lib.sc_play(1), open=0)
    w.sim.run(100)
    assert w.lib.sc_page_in() == OUT and w.lib.sc_rec_page() == ON_TOP


PAGES = {   # its shortcut, its service, its place in the stack
    "SEQ": ("TRIG", lambda w: w.lib.sc_play(1), lambda w: w.lib.sc_page_in()),
    "SIDECAR": ("YES", lambda w: w.lib.sc_library(), lambda w: w.lib.sc_rec_page()),
    "MORPH": ("T14", lambda w: w.lib.sc_md(), lambda w: w.lib.sc_md_page()),
}


def asked(w, inst, on=1):  # noqa: F811
    pi(w, "PAGE_WANT", owner=w.lib.sc_place(), inst=inst, open=on)
    w.sim.run(100)


@pytest.mark.parametrize("under", [*PAGES, "INSERT OUT"])
@pytest.mark.parametrize("over", [*PAGES, "INSERT OUT"])
def test_a_shortcuts_page_has_none_of_sidecars_under_it(play_answers, under, over):  # noqa: F811
    """As in 0.5.3: NO leaves it at once, whatever it was opened over."""
    if under == over:
        pytest.skip("one page")
    w = play_answers  # noqa: F811
    w.sim.run(4000)
    for name in (under, over):
        tap(w, "UP", PAGES[name][0] if name in PAGES else "AMP")
        w.sim.run(50)
        if name == over and over in PAGES and under in PAGES:
            assert PAGES[under][2](w) == ON_TOP                  # until the other is there: no look at stock's screen between
        if name in PAGES:
            asked(w, PAGES[name][1](w))
        w.sim.run(100)
    where = {n: at(w) for n, (_, _, at) in PAGES.items()}
    assert where == {n: ON_TOP if n == over else OUT for n in PAGES} and w.lib.sc_page_top() == (over == "INSERT OUT")
    if over in PAGES:
        asked(w, PAGES[over][1](w), 0)
    else:
        tap(w, "NO")
    w.sim.run(100)
    assert w.lib.xb_screen_state() == 0


def test_a_page_from_the_menu_keeps_sidecar_until_a_shortcut_comes(play_answers):  # noqa: F811
    w = play_answers  # noqa: F811
    w.sim.run(4000)
    tap(w, "UP", "YES"), want(w)
    lib(w, *b"PO", 14)
    w.sim.run(100)
    asked(w, w.lib.sc_md())
    assert w.lib.sc_md_page() == ON_TOP and w.lib.sc_rec_page() not in (OUT, ON_TOP)
    tap(w, "UP", "LFO")                                          # the same service's other page: it shows it without a word
    w.sim.run(100)
    assert w.lib.sc_md_page() == ON_TOP and w.lib.sc_rec_page() == OUT


def test_seq_mode_leaves_the_shortcuts_alone(play_answers):  # noqa: F811
    w = play_answers  # noqa: F811
    tracks(w, 1 << 3)
    w.lib.fc_select(3)
    w.sim.run(4000)
    w.lib.sc_mode(GRID, 1)
    w.sim.run(400)
    for key, code in DOWN_TO.items():
        mark = len(w.box.sent)
        assert tap(w, "UP", key) == [STOCK, STACK]
        assert to_library(w, b"PO", mark) == [[code]] and not told(w, mark, 0x31)
