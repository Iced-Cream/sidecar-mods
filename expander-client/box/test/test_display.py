# SPDX-License-Identifier: GPL-3.0-or-later
"""Display's side of the client mod (box/display.c): offered and asked for only by an expander with a display, and told to show
HOME; and the selected track, which Library's pages there follow (box/recorder.c). Flashed and on the +Drive."""
from test_client import BLOBS, CODEC, ITEMS, NONE14, sha, w  # noqa: F401

DISPLAY_REQ, PANEL = 15, 7
HASH = sha(BLOBS[ITEMS.index("DISPLAY")])


def msgs(w, inst, head, since=0):  # noqa: F811
    got = [bytes(m.data) for m in w.box.sent[since:] if m.name == "MSG" and m.inst == inst]
    return [list(b[len(head):]) for b in got if b[:len(head)] == head]


def asked(w, since=0):  # noqa: F811
    return [m for m in w.box.of("REQUEST", since) if m.req == DISPLAY_REQ]


def offers(w, since=0):  # noqa: F811
    return [m for m in w.box.sent[since:] if m.name == "OFFER" and bytes(m.hash) == HASH]


def plugged(w):  # noqa: F811
    """The expander starts again, with a display."""
    mark = len(w.box.sent)
    w.pi.services += (PANEL,)
    w.pi.restart()
    assert w.sim.until(lambda: w.lib.sc_display() != NONE14, 60_000)
    w.sim.run(300)
    return mark


def test_without_a_display_the_app_is_neither_sent_nor_asked_for(w):  # noqa: F811
    w.sim.run(5000)
    assert not asked(w) and not offers(w) and w.lib.sc_display() == NONE14
    w.pi.restart()
    w.sim.run(10_000)
    assert not asked(w) and not offers(w)


def test_with_a_display_it_shows_home(w):  # noqa: F811
    mark = plugged(w)
    assert offers(w, mark) and asked(w, mark)[-1].rank == 41      # shed before all that sounds
    assert msgs(w, w.lib.sc_display(), b"\x72\x01", mark) == [[0]]
    mark = len(w.box.sent)
    w.sim.run(3000)
    assert not msgs(w, w.lib.sc_display(), b"\x72\x01", mark)     # once: a finger turns the pages from here on
    mark = len(w.box.sent)
    w.pi.restart()
    assert w.sim.until(lambda: msgs(w, w.lib.sc_display(), b"\x72\x01", mark), 60_000)


def test_an_expander_whose_display_is_gone_is_not_asked_again(w):  # noqa: F811
    plugged(w)
    w.pi.services = tuple(s for s in w.pi.services if s != PANEL)
    mark = len(w.box.sent)
    w.pi.restart()
    w.sim.run(20_000)
    assert w.lib.sc_display() == NONE14
    mark = len(w.box.sent)
    w.pi.restart()
    w.sim.run(20_000)
    assert not asked(w, mark) and not offers(w, mark)
    plugged(w)


def test_library_is_told_the_selected_track(w):  # noqa: F811
    lib = w.lib.sc_library()
    assert lib != NONE14
    w.lib.fc_select(3), w.sim.run(300)
    mark = len(w.box.sent)
    w.lib.fc_select(9), w.sim.run(300)
    w.lib.fc_select(12), w.sim.run(300)
    assert msgs(w, lib, b"LK", mark) == [[9], [12]]
