# SPDX-License-Identifier: GPL-3.0-or-later
"""A plugin's knobs on the Rytm (box/knobs.c): what Library says they are called and start at, and when a sound takes it. Library's
part is played by the test; with its real answers about real plugins: test_plugin_knobs_live.py."""
import ctypes

import pytest

from test_client import w  # noqa: F401
from test_sendfx import P2, knob
from test_sendfx import text as fx_text
from test_users import NO, PLAYS, U1, fx, lib, list_ends, plugin, says, set_machine, shows, user_part  # noqa: F401

T, SLOT = 0, 35                                                   # the track on the screen, U1's machine number
DIAL, CENTRED, LIST = 0, 1, 3
NUMBER, BIPOLAR, ENUM, ALIST, NOTE, TIME, PRESET, POOL = range(8)
KNOBS = [("TUN", "Tune", CENTRED, BIPOLAR, 0, 0, 127, 64), ("CUT", "Cutoff", DIAL, NUMBER, 0, 0, 127, 92), ("MODE", "Mode", LIST, ENUM, 3, 0, 127, 50),
         ("NOTE", "Root", DIAL, NOTE, 0, 24, 96, 10), ("", "", 0, 0, 0, 0, 127, 64), ("SMP", "Sample", DIAL, POOL, 0, 0, 127, 0),
         ("P7", "Seven", DIAL, NUMBER, 0, 0, 127, 7), ("P8", "Eight", DIAL, NUMBER, 0, 0, 127, 8)] + \
        [(f"Q{p}", f"Second {p}", DIAL, NUMBER, 0, 0, 127, p) for p in range(9, 16)] + [("", "", 0, 0, 0, 0, 127, 64)]
DEFAULTS = [64, 92, 50, 24, 64, 0, 7, 8, 9, 10, 11, 12, 13, 14, 15, 64]   # NOTE's is below its range
SAMPLE = [70, 64, 3, 0, 10, 100, 0, 90]


def s(text):
    return [len(text), *text.encode()]


def word(p):
    return 10 + p - 1 if p < 8 else 9 if p == 8 else 17 + p - 9


def words(w, t=T, n=16):  # noqa: F811
    return [w.lib.core_param_word(t, word(p)) >> 8 for p in range(1, n + 1)]


def puts(w, values, t=T, first=1):  # noqa: F811
    for i, v in enumerate(values):
        w.lib.core_param_set(t, word(first + i), v << 8, 0)


def describes(w, slot=0, page2=1, knobs=KNOBS, type_=0, dep=0, title="MORE", pieces=4, run=300):  # noqa: F811
    lib(w, *b"UK", slot, 1, page2, type_, dep, *s(title), run=20)
    for i in range(pieces):
        said = [b for label, name, look, text, names, lo, hi, d in knobs[4 * i:4 * i + 4] for b in (look, text, names, lo, hi, d, *s(label), *s(name))]
        lib(w, *b"UK", slot, 2, 4 * i, 4, *said, run=20)
    w.sim.run(run)


def asked(w, kind, since=0):  # noqa: F811
    got = [bytes(m.data) for m in w.box.sent[since:] if m.name == "MSG" and m.inst == w.lib.sc_library()]
    return [list(b[2:]) for b in got if b[:2] == b"U" + kind.encode()]


def face(w, p):  # noqa: F811
    if p <= 8:
        return w.lib.sc_mach_face_text(U1, p & 7, 0), w.lib.sc_mach_face_text(U1, p & 7, 1)
    return w.lib.sc_smpl_label(39 + p - 9, None, 0), w.lib.sc_smpl_name(39 + p - 9)


def text(w, p, v):  # noqa: F811
    return (w.lib.sc_mach_text(U1, p & 7, v << 8) if p <= 8 else w.lib.sc_smpl_text(39 + p - 9, v << 8)).decode()


@pytest.fixture
def u(w):  # noqa: F811
    for f in ("sc_mach_text", "sc_mach_face_text", "sc_smpl_text", "sc_smpl_label", "sc_smpl_name"):
        getattr(w.lib, f).restype = ctypes.c_char_p
    w.lib.fc_select(T)
    puts(w, SAMPLE, first=9)
    says(w, 0, PLAYS, plugin(1), tag=7)
    return w


def test_a_plugin_is_asked_about_once_a_track_plays_it(u):
    assert not asked(u, "D")
    set_machine(u, T, SLOT)
    d = asked(u, "D")
    assert d and all(x == d[0] for x in d) and d[0][0] == 0 and d[0][1] | d[0][2] << 7 == u.lib.sc_req(T, 5)
    describes(u)
    n = len(asked(u, "D"))
    u.sim.run(5000)
    assert len(asked(u, "D")) == n


def test_until_it_is_described_the_knobs_are_p1_to_p8(u):
    set_machine(u, T, SLOT)
    assert face(u, 1)[0] is None and u.lib.sc_nparam(U1) == 8 and words(u)[8:] == SAMPLE
    describes(u, pieces=3)                                        # one of its messages is lost
    assert face(u, 1)[0] is None and words(u)[8:] == SAMPLE
    describes(u)
    assert face(u, 1) == (b"TUN", b"Tune")


def test_the_choice_sets_the_defaults_once_they_are_known(u):
    set_machine(u, T, SLOT)
    describes(u)
    assert words(u) == DEFAULTS and u.lib.sc_nparam(U1) == 16 and u.lib.sc_page2(T, -1) == 1
    assert face(u, 9) == (b"Q9", b"Second 9")
    puts(u, [1, 2, 3])
    u.sim.run(3000)
    assert words(u)[:3] == [1, 2, 3]                              # once
    set_machine(u, 3, SLOT)                                       # known: at once
    assert words(u, 3) == DEFAULTS


def test_the_samples_words_come_back(u):
    set_machine(u, T, SLOT)
    describes(u)
    puts(u, [99], first=15)
    set_machine(u, T, 0)
    assert words(u)[8:] == SAMPLE and u.lib.sc_page2(T, -1) == 0
    set_machine(u, T, SLOT)
    assert u.lib.sc_page2(T, -1) == 1 and words(u)[:8] == DEFAULTS[:8]


def test_a_plugin_without_a_second_page_leaves_the_sample_page(u):
    set_machine(u, T, SLOT)
    describes(u, page2=0)
    assert words(u) == DEFAULTS[:8] + SAMPLE and u.lib.sc_nparam(U1) == 8 and u.lib.sc_page2(T, -1) == 0
    assert u.lib.sc_smpl_id(4, 0) == -1


def test_a_loaded_sound_keeps_its_values(u):
    """a track that is on the slot as the plugin is described, with nobody choosing it"""
    set_machine(u, T, SLOT)
    puts(u, range(20, 36))
    u.lib.mi_kit(0, 1), u.lib.mi_kit(0, 1)                        # the kit is loaded again
    describes(u)
    assert words(u) == list(range(20, 36))


def test_defaults_wait_a_minute_at_most(u):
    set_machine(u, T, SLOT)
    puts(u, [5])
    u.sim.run(61_000)
    describes(u)
    assert words(u)[0] == 5


def test_a_turn_back_by_no_keeps_every_value(u):
    set_machine(u, T, SLOT)
    describes(u)
    puts(u, range(30, 46))
    shows(u, 1)
    set_machine(u, T, 0)
    assert words(u)[8:] == SAMPLE and u.lib.sc_page2(T, -1) == 0  # the one under the cursor is the track's meanwhile
    list_ends(u, NO, SLOT)
    assert u.lib.sc_page2(T, -1) == 1 and words(u)[8:] == list(range(38, 46))


def test_an_empty_place_has_no_knob(u):
    set_machine(u, T, SLOT)
    assert u.lib.sc_src_id(SLOT, 4) > 0
    describes(u)
    assert [p for p in range(1, 9) if not u.lib.sc_src_id(SLOT, p - 1) > 0] == [5]
    assert [p for p in range(9, 17) if not u.lib.sc_smpl_id(4, p - 9) > 0] == [16]
    says(u, 0, PLAYS, plugin(2), tag=9)                           # another plugin: all eight again until it is known
    assert u.lib.sc_src_id(SLOT, 4) > 0


def test_the_values_read_as_0_5_3s(u):
    set_machine(u, T, SLOT)
    describes(u)
    assert [text(u, 1, v) for v in (0, 64, 65)] == ["-64", "0", "+1"]
    assert [text(u, 4, v) for v in (0, 11, 12, 60, 127)] == ["C-1", "B-1", "C0", "C4", "G9"]
    assert text(u, 3, 0) == "---"                                 # its names are on the way
    assert asked(u, "N")[-1][0] == 0
    lib(u, *b"UN", 0, 2, 3, 0, 0, 2, *s("SAW"), *s("PULSE"))
    lib(u, *b"UN", 0, 2, 3, 0, 2, 1, *s("NOISE"))
    lib(u, *b"UN", 0, 255, 0, 0, 0, 0)
    assert [text(u, 3, v) for v in (0, 42, 43, 85, 86, 127)] == ["SAW", "SAW", "PULSE", "PULSE", "NOISE", "NOISE"]


def test_the_labels_follow_the_type(u):
    set_machine(u, T, SLOT)
    describes(u, type_=3)
    lib(u, *b"UN", 0, 255, 0, 0, 0, 0)
    assert asked(u, "L")[-1][3:] == [50, 0]
    lib(u, *b"UL", 0, 43, 85, 0, 127, 2, 1, *s("PIT"), *s("Pitch"), 2, 0, 0)
    assert face(u, 1) == (b"PIT", b"Pitch") and not u.lib.sc_src_id(SLOT, 1) > 0
    n = len(u.box.sent)
    puts(u, [60], first=3)
    u.sim.run(1000)
    assert not asked(u, "L", n)                                   # the same zone
    puts(u, [90], first=3)
    u.sim.run(1000)
    assert asked(u, "L", n)[-1][3:] == [90, 0]


def test_clear_track_sound_gives_the_plugins_defaults(u):
    set_machine(u, T, SLOT)
    describes(u)
    puts(u, [3] * 16)
    u.lib.sc_fresh(T)
    assert [u.lib.sc_live_word(T, word(p)) >> 8 for p in range(1, 17)] == DEFAULTS


def test_another_plugin_in_the_slot_is_described_anew(u):
    set_machine(u, T, SLOT)
    describes(u)
    puts(u, range(20, 36))
    says(u, 0, PLAYS, plugin(2), tag=9)
    assert face(u, 1)[0] is None
    describes(u, page2=0)
    assert words(u) == list(range(20, 36)) and u.lib.sc_page2(T, -1) == 1   # a sound of the first's: silent, and kept
    says(u, 0, PLAYS, plugin(1), tag=7)
    describes(u)
    assert words(u) == list(range(20, 36)) and face(u, 9)[0] == b"Q9"


def test_words_library_never_says_are_left_out(u):
    set_machine(u, T, SLOT)
    for bad in (b"UK", b"UK\0", b"UK\x09\1\1\0\0\0", b"UK\0\2\0\4", b"UK\0\1\1\0\0\x40", b"UN\0\3\x7f\x7f\0\1\1A", b"UL\0\0\x7f\0\x7f\x09", b"UL\0\0\x7f\0\x7f\1\1\x40"):
        lib(u, *bad, run=100)
    wrong = [list(k) for k in KNOBS]
    wrong[0][5:7] = 90, 10
    describes(u, knobs=wrong)
    assert face(u, 1)[0] is None and words(u)[8:] == SAMPLE


# --- an effect's -------------------------------------------------------------------------------------------------------------

def zones(*z):
    return [len(z), *(b for p, lo, how, name in z for b in (p, lo, how, *s(name)))]


def test_an_effects_labels_and_zones(u):
    says(u, 5, PLAYS, plugin(3, ins=2), tag=3, label="DIRT", name="DIRT")
    fx(u, 1, 0)
    d = asked(u, "D")[-1]
    assert d[0] == 5 and d[1] | d[2] << 7 == user_part(u, 1)
    labels = lambda: [u.lib.sc_face_label(knob(1, P2 + p)) for p in range(4)]  # noqa: E731
    assert labels() == [b"P2", b"P3", b"P4", b"P5"]
    good = [5, 1, *s("TIME"), *s("MODE"), 0, *s("TONE"), *zones((0, 0, 1, "FREE"), (0, 64, 0, "1/4"), (1, 0, 2, "SOFT"), (1, 64, 2, "HARD"))]
    lib(u, *b"UZ", *good)
    assert labels() == [b"TIME", b"MODE", b"-", b"TONE"]
    assert [fx_text(u, 1, P2, v) for v in (0, 63, 64, 127)] == ["FREE 0", "FREE 63", "1/4", "1/4"]
    assert u.lib.sc_face_max(knob(1, P2 + 1)) == 1 << 8            # a detent is a zone
    n = len(asked(u, "D"))
    u.sim.run(4000)
    assert len(asked(u, "D")) == n
    for bad in ([5, 1], [5, 1, 4, 65], [5, 1, 0, 0, 0, 0, 13], [5, 1, 0, 0, 0, 0, 1, 4, 0, 0, 0], [5, 1, 0, 0, 0, 0, 1, 0, 0, 0, 9]):
        lib(u, *b"UZ", *good)
        assert labels()[0] == b"TIME"
        lib(u, *b"UZ", *bad)
        assert labels()[0] == b"P2", bad
    says(u, 5, PLAYS, plugin(4, ins=2), tag=4, label="FUZZ", name="FUZZ")
    assert labels() == [b"P2", b"P3", b"P4", b"P5"]


PICKS = [("PRE", "Preset", DIAL, PRESET, 0, 0, 127, 0)] + KNOBS[1:]


def names(w, all_, first, *given, slot=0, list_=1):  # noqa: F811
    lib(w, *b"UF", slot, list_, all_, first, len(given), *[b for g in given for b in s(g)], run=100)


def test_the_preset_knob_reads_as_its_presets_name(u):
    set_machine(u, T, SLOT)
    describes(u, knobs=PICKS)
    assert text(u, 1, 3) == "3" and asked(u, "Q")[-1] == [0, 0]
    names(u, 3, 0, "BASS", "A long name 1")
    u.sim.run(600)
    assert asked(u, "Q")[-1] == [0, 2]                             # the rest of them
    assert [text(u, 1, v) for v in (0, 1, 2, 9)] == ["BASS", "A long name", "2", "9"]
    names(u, 3, 2, "ZAP")
    n = len(asked(u, "Q"))
    u.sim.run(3000)
    assert len(asked(u, "Q")) == n and [text(u, 1, v) for v in (2, 9, 127)] == ["ZAP"] * 3
    names(u, 1, 0, list_=2)                                        # the folder changed
    assert asked(u, "Q")[-1] == [0, 0] and text(u, 1, 0) == "0"
    names(u, 1, 0, "ONE", list_=2)
    assert text(u, 1, 5) == "ONE"
    names(u, 0, 0, list_=3)
    assert text(u, 1, 5) == "---"
    for bad in ([0, 4, 200, 0, 1, 1, 65], [0, 4, 1, 0, 1, 9, 65], [0, 4, 1, 0, 2, 1, 65, 1, 65], [7, 4, 1, 0, 1, 1, 65], [0], []):
        lib(u, *b"UF", *bad, run=20)


def test_a_plugin_without_a_preset_knob_has_no_names_asked_for(u):
    set_machine(u, T, SLOT)
    describes(u)
    assert not asked(u, "Q")


def test_the_voices_hear_which_preset_the_sound_has(u):
    def heard():
        return [(m.inst, m.data[2]) for m in u.box.sent if m.name == "MSG" and bytes(m.data[:2]) == b"RH"]
    set_machine(u, T, SLOT)
    assert not heard()
    describes(u, knobs=PICKS)
    first = u.lib.sc_req(T, 5)
    got = heard()
    assert got and got == [(first + i, 0) for i in range(len(got))]   # its default, each of them once
    puts(u, [5, 1])
    u.sim.run(300)
    assert heard()[len(got):] == [(i, 5) for i, _ in got]
    puts(u, [5, 9])
    u.sim.run(300)
    assert len(heard()) == 2 * len(got)
    set_machine(u, T, 0)
    set_machine(u, T, SLOT)
    assert len(heard()) == 3 * len(got)


def test_a_loaded_presets_values_are_set(u):
    def loaded(entry, all_, *pairs, track=T, slot=0):
        lib(u, *b"UW", track, slot, entry, all_, len(pairs), *[b for p in pairs for b in p], run=100)
    set_machine(u, T, SLOT)
    loaded(0, 3, (1, 19))                                          # before its knobs are known: after its defaults
    describes(u, knobs=PICKS)
    want = [0, 19, *DEFAULTS[2:]]
    assert words(u) == want
    loaded(0, 3, (1, 20), (9, 30))
    want[1], want[9] = 20, 30
    assert words(u) == want
    puts(u, [2])
    want[0] = 2
    loaded(0, 3, (1, 21))                                          # turned on since
    loaded(2, 3, (1, 22), slot=1)
    loaded(2, 3, (1, 22), track=3)
    loaded(2, 3, (1, 22), track=12)
    lib(u, *b"UW", T, 0, 2, 3, 5, 1, 22, run=100)                  # cut short
    assert words(u) == want
    puts(u, [99])                                                  # past the last one: the last
    loaded(2, 3, (1, 22), (20, 1))
    want[:2] = 99, 22
    assert words(u) == want
