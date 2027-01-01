# SPDX-License-Identifier: GPL-3.0-or-later
"""What the knobs of upstream's plugins show on the Rytm (box/knobs.c, services/library/user_knobs.cpp), against their own manifests: the
client mod, Library and the plugins on expander-runtime's C runtime. Skipped without the host builds (test/Makefile, `live`)."""
import ctypes
import json

import pytest

from test_client import blk
from test_sendfx import P2, TYPE, knob, put
from test_sendfx import text as text053
from test_play_live import w, why  # noqa: F401
from test_users_live import LOUD, PLUGINS, QUIET, SD, SD_VOICE, U1, asks, hears, installs, reports

UP = PLUGINS.parents[2] / "upstream" / "plugins"
MACHINES = {"sc_acid": "sc_acid/manifest", "hush1": "hush1/manifest", "sc_pluck": "sc_pluck/manifest", "modele": "modele/manifest", "mdk_md": "mdkit/md",
            "v2_test": "v2_test/manifest"}
if not all((PLUGINS / f"{f}.exb").exists() for f in [*MACHINES, "ufx_bbd"]):
    pytest.skip("`make live` runs these", allow_module_level=True)
LOOKS = {"dial": 410, "centred": 40, "fader": 101, "list": 41}
NOTES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
ENTRY, SMPL = 12, 39                                              # U1 among the mod's machines; P9's record


@pytest.fixture
def installed():
    return [(PLUGINS / f"{f}.exb").read_bytes() for f in [*MACHINES, "ufx_bbd"]]


def manifest(file):
    m = json.loads((UP / f"{MACHINES[file]}.json").read_text())
    return m, {k["p"]: k for k in m["knobs"]}


def word(p):
    return 10 + p - 1 if p < 8 else 9 if p == 8 else 17 + p - 9


def words(w, n=16):  # noqa: F811
    return [w.lib.core_param_word(SD, word(p)) >> 8 for p in range(1, n + 1)]


def defaults(m, knobs, n=16):
    return [(knobs[p].get("default", min(max(64, knobs[p].get("min", 0)), knobs[p].get("max", 127))) if p in knobs else 64) for p in range(1, n + 1)]


def chosen(w, file, slot=1):  # noqa: F811
    """the plugin in U1, and SD put on it"""
    m, knobs = manifest(file)
    for f in ("sc_mach_text", "sc_mach_face_text", "sc_smpl_text", "sc_smpl_label", "sc_smpl_name"):
        getattr(w.lib, f).restype = ctypes.c_char_p
    w.lib.fc_select(SD)
    installs(w, file, "machine", m["id"], m["name"])
    asks(w, f"um=assign:{slot}:{m['id']}")
    w.sim.run(2500)
    assert reports(w).get(slot - 1) != 3, why(w)
    w.lib.sc_set_machine(SD, U1 + slot - 1)
    w.sim.run(3000)
    return m, knobs


def face(w, p):  # noqa: F811
    """a knob's label, name, look, lowest, highest"""
    if p <= 8:
        return (w.lib.sc_mach_face_text(ENTRY, p & 7, 0).decode(), w.lib.sc_mach_face_text(ENTRY, p & 7, 1).decode())
    return w.lib.sc_smpl_label(SMPL + p - 9, None, 0).decode(), w.lib.sc_smpl_name(SMPL + p - 9).decode()


def text(w, p, v):  # noqa: F811
    return (w.lib.sc_mach_text(ENTRY, p & 7, v << 8) if p <= 8 else w.lib.sc_smpl_text(SMPL + p - 9, v << 8)).decode()


def reads(k, v):
    """0.5.3's us_text"""
    kind, names = k.get("text", "number"), k.get("names", [])
    if kind == "bipolar":
        return f"+{v - 64}" if v > 64 else str(v - 64)
    if kind == "enum":
        return names[v * len(names) >> 7][:7]
    if kind == "preset":
        return "---"                                               # the card has none
    if kind == "note":
        return f"{NOTES[v % 12]}{v // 12 - 1}"
    if kind == "pool":
        return f"A{v:03}" if v else "OFF"
    return str(v)


@pytest.mark.parametrize("file", [f for f in MACHINES if f != "mdk_md"])
def test_the_knobs_are_the_manifests(w, file):  # noqa: F811
    m, knobs = chosen(w, file)
    own = m["page2"] == "params"
    assert words(w, 16 if own else 8) == defaults(m, knobs, 16 if own else 8), why(w)
    assert w.lib.sc_nparam(ENTRY) == (16 if own else 8)
    for p in range(1, 17 if own else 9):
        shown = w.lib.sc_src_id(U1, p - 1) if p <= 8 else w.lib.sc_smpl_id(4, p - 9)
        assert (shown > 0) == (p in knobs), p
        if p in knobs:
            k = knobs[p]
            assert face(w, p) == (k["short"], k["long"][:12])
            for v in {k.get("min", 0), 1, 12, 63, 64, 65, 100, k.get("max", 127)}:
                assert text(w, p, v) == reads(k, v), (p, v)
            if p > 8:
                assert w.lib.sc_smpl_face(SMPL + p - 9, 0) == LOOKS[k.get("look", "dial")]
                assert w.lib.sc_smpl_face(SMPL + p - 9, 3) == k.get("min", 0) << 8 and w.lib.sc_smpl_face(SMPL + p - 9, 1) == k.get("max", 127) << 8
    if not own:
        assert w.lib.sc_smpl_id(4, 0) == -1                        # stock's SMPL page stays


def test_mds_labels_follow_its_engine_and_type(w):  # noqa: F811
    m, knobs = chosen(w, "mdk_md")
    follow = m["type_labels"]
    lists, sets = follow["lists"], follow["sets"]
    engines = knobs[follow["follows"]]["names"]
    at = 0
    for e, types in enumerate(lists):
        for t in (0, len(types) // 2, len(types) - 1):
            w.lib.core_param_set(SD, word(9), ((e * 128 + 2) // 3) << 8, 0)
            w.lib.core_param_set(SD, word(10), ((t * 128 + len(types) - 1) // len(types)) << 8, 0)
            w.sim.run(600)
            assert text(w, 9, e * 43 + 1) == engines[e]
            assert [text(w, 10, (k * 128 + len(types) - 1) // len(types)) for k in range(len(types))] == types
            for p, want in zip(follow["params"], sets[at + t]):
                assert (w.lib.sc_src_id(U1, p - 1) > 0) == (want is not None), (e, t, p)
                if want:
                    assert face(w, p) == (want[1], want[0][:12])
        at += len(types)


def test_the_second_page_is_heard(w):  # noqa: F811
    m, knobs = chosen(w, "hush1")

    def hit(**p):
        v = words(w)
        v = [p.get(f"p{k + 1}", x) << 8 for k, x in enumerate(v)]
        w.lib.fc_voice(SD_VOICE - 4, SD, 1, 110, 0, blk(*v[7:8], *v[:7], *v[8:]), 48)
        out = hears(w)[SD_VOICE]
        w.lib.fc_voice(SD_VOICE - 4, SD, 0, 0, 1, blk(*v[7:8], *v[:7], *v[8:]), 48)
        w.sim.run(1500)
        return out
    assert hit() > LOUD, why(w)
    hit(p15=0)                                                     # LEV, which glides down in the first
    assert hit(p15=0) < QUIET


def test_another_plugin_in_the_slot_brings_its_own(w):  # noqa: F811
    sample = [70, 64, 3, 0, 10, 100, 0, 90]
    for k, v in enumerate(sample):
        w.lib.core_param_set(SD, 17 + k, v << 8, 0)
    chosen(w, "hush1")
    assert face(w, 1)[0] == "SAW" and w.lib.sc_page2(SD, -1) == 1
    m, knobs = chosen(w, "sc_pluck")
    assert face(w, 1)[0] == "TUN" and words(w, 8) == defaults(m, knobs, 8)
    assert w.lib.sc_page2(SD, -1) == 0 and w.lib.sc_nparam(ENTRY) == 8
    assert words(w)[8:] == sample                                # they were only put aside


@pytest.mark.parametrize("slot", [0, 1])
def test_an_effects_knobs_read_as_on_0_5_3s_page(w, slot):  # noqa: F811
    m = json.loads((UP / "ufx_bbd" / "manifest.json").read_text())
    installs(w, "ufx_bbd", "effect", m["id"], m["name"])
    asks(w, f"um=fx:2:{m['id']}")
    put(w, slot, TYPE, 20)                                        # UFX2
    w.sim.run(3000)
    for p, k in enumerate(m["knobs"]):
        on = knob(slot, P2 + p)
        assert w.lib.sc_face_label(on).decode() == k["short"], why(w)
        assert w.lib.sc_face_max(on) == 127 << 8
        for v in range(128):
            want = str(v)
            if k.get("text") == "enum":                            # eight FREE# are one zone, the synced times one each
                n = k["names"][v >> 3]
                want = n if n != "FREE#" else f"FREE {v}" if v < 100 else f"FREE{v}"
            assert text053(w, slot, P2 + p, v) == want, (k["short"], v)


# ---- presets, with upstream's V2 TEST: P2 LEV and P3 TON are the preset's, P4 DET is added to its own
def presets(w, **files):  # noqa: F811
    folder = w.card / "Expander" / "shared" / "PRESETS" / "rytm.v2_test"
    folder.mkdir(parents=True, exist_ok=True)
    for name, text_ in files.items():
        (folder / name.replace("_", ".")).write_text(text_)
    return folder


def plays(w, **locked):  # noqa: F811
    """a trig with these values on its step: how loud it is at most"""
    v = [locked.get(f"p{k + 1}", x) << 8 for k, x in enumerate(words(w))]
    at = blk(*v[7:8], *v[:7], *v[8:])
    w.lib.fc_voice(SD_VOICE - 4, SD, 1, 69, 0, at, 48)
    out = hears(w, 200)[SD_VOICE]
    w.lib.fc_voice(SD_VOICE - 4, SD, 0, 0, 1, at, 48)
    w.sim.run(300)
    return out


def turns(w, p, v):  # noqa: F811
    w.lib.core_param_set(SD, word(p), v << 8, 0)
    w.sim.run(800)


def test_a_plugins_presets(w):  # noqa: F811
    presets(w, Loud_txt="P2 120\nP3 12\nP8 1\n", Quiet_txt="P2 30\r\nP3 13\r\n", Native_v2p="V2P 64 100 200", notes_md="not one")
    chosen(w, "v2_test")
    assert [text(w, 1, v) for v in (0, 1, 2, 3, 127)] == ["Loud", "Native", "Quiet", "Quiet", "Quiet"], why(w)
    assert words(w, 8) == [0, 120, 12, 64, 0, 0, 0, 127]            # the first one's values are on the knobs; P8 is not a preset's
    loud = plays(w)
    assert loud > LOUD, why(w)
    quiet, native = plays(w, p1=2), plays(w, p1=1)                 # p-locked
    assert quiet == pytest.approx(loud / 4, rel=.03) and native == pytest.approx(loud * 64 / 120, rel=.03)
    assert plays(w) == pytest.approx(loud, rel=.03) and plays(w, p1=1) == pytest.approx(native, rel=.03)
    assert words(w, 8) == [0, 120, 12, 64, 0, 0, 0, 127]
    turns(w, 1, 2)
    assert words(w, 4) == [2, 30, 13, 64] and plays(w) == pytest.approx(quiet, rel=.03)
    turns(w, 1, 1)
    assert words(w, 4) == [1, 64, 100, 64] and plays(w) == pytest.approx(native, rel=.03)
    turns(w, 2, 100)                                               # a knob turned afterwards stays
    assert words(w, 4) == [1, 100, 100, 64] and plays(w) == pytest.approx(loud * 100 / 120, rel=.03)
    assert asks(w, "um=save:1:Mine") == "U1 preset Mine: saving"
    w.sim.run(1500)
    folder = presets(w)
    assert (folder / "Mine.txt").read_text() == "P2 100\nP3 100\nP4 64\n", why(w)
    assert [text(w, 1, v) for v in range(5)] == ["Loud", "Mine", "Native", "Quiet", "Quiet"]
    (folder / "Loud.txt").unlink()
    assert asks(w, "um=presets") == "presets: rescanning"
    w.sim.run(1500)
    assert [text(w, 1, v) for v in range(3)] == ["Mine", "Native", "Quiet"]


def test_a_plugin_with_no_presets_on_the_card(w):  # noqa: F811
    m, knobs = chosen(w, "v2_test")
    assert text(w, 1, 0) == "---" and words(w) == defaults(m, knobs) and plays(w) > LOUD
    assert asks(w, "um=save:2:X").endswith("plays no plugin with presets") and asks(w, "um=save:1:").startswith("usage")
