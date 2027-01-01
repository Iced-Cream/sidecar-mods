# SPDX-License-Identifier: GPL-3.0-or-later
"""Display's side of the client mod (box/display.c): offered and asked for only by an expander with a display, and told to show
HOME; and the selected track, which Library's pages there follow (box/recorder.c). Flashed and on the +Drive."""
import pytest

from test_client import BLOBS, CODEC, ITEMS, NONE14, SLOTS, sha, w  # noqa: F401
from test_modulation import to_modulation
from test_pages import OUT, STACK, tap
from test_recorder import to_library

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


# --- the Rytm's keys that turn its pages ---------------------------------------------------------------------------------------

HOME, SET, FX, SEQ, PAT, MACHINE, VOICE = 0, 1, 2, 4, 5, 7, 8
SONG, REC, SCOPE, STATUS, PROJECT, POOL, CHOP, MORPH = 10, 11, 12, 13, 14, 15, 17, 20
ALONE = {"T1": HOME, "T2": SEQ, "T3": PAT, "T4": VOICE, "T5": FX, "T8": SET}
SHARED = {"T6": SONG, "T7": REC, "T9": SCOPE, "T10": STATUS, "T12": PROJECT, "T13": POOL}


def turned_to(w, mark):  # noqa: F811
    return [page for (page,) in msgs(w, w.lib.sc_display(), b"\x72\x01", mark)]


def wants(w, page, *feeds):  # noqa: F811
    """What Display says as another page of it shows."""
    mask = sum(1 << f for f in feeds)
    w.pi._send(w.port, "MSG", owner=0, inst=w.lib.sc_display(), data=bytes([0x74, 1, page, *(mask >> 7 * k & 127 for k in range(5))]))
    w.sim.run(300)


@pytest.mark.parametrize("key", [*ALONE, *SHARED])
def test_up_and_a_trig_key_turn_to_its_page(w, key):  # noqa: F811
    plugged(w)
    mark = len(w.box.sent)
    assert tap(w, "UP", key)[1] == STACK
    w.sim.run(300)
    assert turned_to(w, mark) == [{**ALONE, **SHARED}[key]]
    assert not to_library(w, b"PO", mark) and w.lib.sc_rec_page() == OUT      # not on the Rytm's screen too


def test_up_and_yes_still_opens_sidecar_on_the_rytm(w):  # noqa: F811
    plugged(w)
    mark = len(w.box.sent)
    tap(w, "UP", "YES")
    w.sim.run(300)
    assert not turned_to(w, mark) and to_library(w, b"PO", mark) == [[10]]


def test_morph_comes_up_on_both_screens(w):  # noqa: F811
    plugged(w)
    mark = len(w.box.sent)
    tap(w, "UP", "T14")
    w.sim.run(300)
    assert turned_to(w, mark) == [MORPH] and to_modulation(w, b"PO", mark) == [[14]]


@pytest.mark.parametrize("key", ALONE)
def test_without_a_display_its_own_keys_do_nothing(w, key):  # noqa: F811
    w.sim.run(4000)
    mark = len(w.box.sent)
    assert tap(w, "UP", key)[1] == STACK
    w.sim.run(300)
    assert not to_library(w, b"PO", mark) and w.lib.sc_rec_page() == OUT


def test_without_a_display_scope_is_the_rytms_page(w):  # noqa: F811
    w.sim.run(4000)
    mark = len(w.box.sent)
    assert tap(w, "UP", "T9")[1] == STACK
    w.sim.run(300)
    assert to_library(w, b"PO", mark) == [[9]]


# --- VOICE ---------------------------------------------------------------------------------------------------------------------

PLAITS, CHOPPER, GRANULAR = 0, 10, 8                    # items.toml's order
FEED = 4
P1_WORD = 9


def heard(w, mark=0):  # noqa: F811
    return to_library(w, b"PK", mark)


def test_library_hears_the_selected_track_only_while_voice_shows(w):  # noqa: F811
    plugged(w)
    w.lib.fc_select(3)
    w.sim.run(500)
    assert not heard(w)
    wants(w, VOICE, FEED)
    (track, flag, machine, *values), = heard(w)
    assert (track, flag, len(values)) == (3, 0x7F, 8)
    assert values == [w.lib.core_param_value(3, P1_WORD + k) >> 8 & 127 for k in range(8)]
    mark = len(w.box.sent)
    w.sim.run(2000)
    assert not heard(w, mark)                                             # once for each state
    w.lib.fc_select(5)
    w.sim.run(300)
    assert [m[0] for m in heard(w, mark)] == [5]
    wants(w, HOME, 1)
    mark = len(w.box.sent)
    w.lib.fc_select(6)
    w.sim.run(500)
    assert not heard(w, mark)
    wants(w, VOICE, FEED)
    assert [m[0] for m in heard(w, mark)] == [6]


def test_library_hears_it_for_a_web_page_too_and_without_a_display(w):  # noqa: F811
    lib, page = w.lib.sc_library(), lambda on: (w.pi._send(w.port, "MSG", owner=0, inst=w.lib.sc_library(), data=bytes([*b"PY", on])), w.sim.run(300))
    w.lib.fc_select(3), w.sim.run(500)
    assert lib != NONE14 and w.lib.sc_display() == NONE14 and not heard(w)
    page(1)
    assert [m[0] for m in heard(w)] == [3]
    mark = len(w.box.sent)
    page(1)                                                               # said again, as it is every 5 s
    assert not heard(w, mark)
    w.lib.fc_select(5), w.sim.run(300)
    assert [m[0] for m in heard(w, mark)] == [5]
    page(0)
    mark = len(w.box.sent)
    w.lib.fc_select(6), w.sim.run(500)
    assert not heard(w, mark)


def test_a_new_library_hears_the_track_again(w):  # noqa: F811
    plugged(w)
    wants(w, VOICE, FEED)
    mark = len(w.box.sent)
    w.pi.restart()
    assert w.sim.until(lambda: w.lib.sc_display() != NONE14, 60_000)
    w.sim.run(1000)
    assert not heard(w, mark)                                             # a new app: it has not said that VOICE shows
    wants(w, VOICE, FEED)
    assert len(heard(w, mark)) == 1


def test_a_track_of_sidecars_is_told_by_its_machine(w):  # noqa: F811
    plugged(w)
    w.lib.fc_select(2)
    wants(w, VOICE, FEED)
    mark = len(w.box.sent)
    w.lib.sc_set_machine(2, SLOTS[PLAITS])
    w.sim.run(1000)
    assert heard(w, mark)[-1][0] == 2 and heard(w, mark)[-1][1] != 0x7F and heard(w, mark)[-1][2:] == [0] * 9


def test_the_machines_page_follows_the_track(w):  # noqa: F811
    plugged(w)
    w.lib.sc_set_machine(2, SLOTS[CHOPPER]), w.lib.sc_set_machine(3, SLOTS[GRANULAR])
    w.lib.fc_select(1)
    w.sim.run(1000)
    wants(w, VOICE, FEED)
    for track, page in ((2, CHOP), (3, MACHINE), (4, VOICE)):
        mark = len(w.box.sent)
        w.lib.fc_select(track)
        w.sim.run(500)
        assert turned_to(w, mark) == [page]
        wants(w, page, FEED)
    mark = len(w.box.sent)
    w.lib.fc_select(5)
    w.sim.run(500)
    assert not turned_to(w, mark)                                         # the same page: it draws the new track itself
    wants(w, HOME, 1)
    w.lib.fc_select(2)
    w.sim.run(500)
    assert not turned_to(w, mark)                                         # any other page stays
    tap(w, "UP", "T4")
    w.sim.run(300)
    assert turned_to(w, mark) == [CHOP]                                   # VOICE's key: the page this track has
