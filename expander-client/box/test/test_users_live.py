# SPDX-License-Identifier: GPL-3.0-or-later
"""The user slots with everything real but the Rytm: the client mod, Library, SEND FX, BOX RETURN and two of upstream's
plugins (ACID, a machine, and BBD, a send effect) on expander-runtime's C runtime. From the words the Library's page sends to
what reaches the Rytm's inputs. Skipped without the host builds (test/Makefile, `live`)."""
import hashlib

import pytest

from test_client import HERE, NONE14, SLOTS, blk
from test_play_live import PAGE2, PLAITS, w, why  # noqa: F401  (it skips the module where there is no runtime)
from test_sendfx import TYPE, put, text

PLUGINS = HERE.parents[1] / "plugins" / "build" / "host"
if not all((PLUGINS / f"{f}.exb").exists() for f in ("sc_acid", "ufx_bbd")):
    pytest.skip("`make live` runs these", allow_module_level=True)
SD, SD_VOICE, U1 = 1, 5, 35                                       # SD's way into the Rytm: MAIN, FX and BD before it
KNOBS = {"ACID": (64, 0, 42, 92, 72, 52, 80, 100)}                # its manifest's defaults, P1..P8
QUIET, LOUD = 1 << 12, 1 << 22                                    # of 1 << 31


def asks(w, line):
    """a console line of Library's, from the box; its answer"""
    n = len(w.said())
    data = b"PC" + line.encode()
    assert w.sim.until(lambda: w.lib.sc_to_library(data, len(data)), 5000)
    w.sim.run(300)
    got = [bytes(m[2:]).decode() for m in w.said()[n:] if bytes(m[:2]) == b"PA"]
    assert got, why(w)
    return got[-1]


@pytest.fixture
def installed():
    return [(PLUGINS / f"{f}.exb").read_bytes() for f in ("sc_acid", "ufx_bbd")]


def installs(w, file, kind, ident, name, other=b""):
    """as the page once the file is on the card: a word to Library. other: of a file that is not there"""
    blob = (PLUGINS / f"{file}.exb").read_bytes() + other
    key = hashlib.sha256(blob).hexdigest()
    line = "um=add:" + "\t".join([ident, "1.0.0", "1.0.0", kind, key, str(int.from_bytes(blob[10:12], "little")), str(len(blob)),
                                 blob[12:28].split(b"\0")[0].decode(), name])
    for _ in range(20):
        said = asks(w, line)
        if "in a moment" not in said:
            break
        w.sim.run(500)
    assert said.endswith("installed"), said



def reports(w):
    """the last 'U' 'R' of each slot"""
    return {m.data[2]: m.data[3] for m in w.box.sent if m.name == "MSG" and bytes(m.data[:2]) == b"UR"}


def hears(w, ms=700):
    at = len(w.pi.heard(0)[0])
    w.sim.run(ms)
    return [max(map(abs, c), default=0) for c in w.pi.heard(0, at)]


def trigs(w, name):
    k = KNOBS[name]
    words = blk(*(v << 8 for v in k[-1:] + k[:-1]))               # index 9 is P8
    w.lib.fc_voice(SD_VOICE - 4, SD, 1, 110, 0, words, 48)


def test_an_assigned_plugin_plays_and_a_cleared_slot_is_silent(w):
    installs(w, "sc_acid", "machine", "sc.acid", "ACID")
    w.lib.fc_select(SD)
    w.lib.sc_set_machine(SD, U1)                                  # the slot is empty yet
    w.sim.run(1500)
    trigs(w, "ACID")
    assert max(hears(w)) < QUIET
    asks(w, "um=assign:1:sc.acid")
    w.sim.run(2500)
    assert reports(w).get(0) == 1 and w.lib.sc_name(12).decode() == "ACID", why(w)
    w.lib.sc_set_machine(SD, U1)
    w.sim.run(500)
    trigs(w, "ACID")
    out = hears(w)
    assert out[SD_VOICE] > LOUD and max(v for n, v in enumerate(out) if n != SD_VOICE) < QUIET
    asks(w, "um=clear:1")
    w.sim.run(1500)
    trigs(w, "ACID")
    assert max(hears(w)) < QUIET and w.lib.sc_name(12).decode() == "USER 1 ---"


def test_a_sound_made_with_another_plugin_is_silent(w):
    installs(w, "sc_acid", "machine", "sc.acid", "ACID")
    asks(w, "um=assign:1:sc.acid")
    w.sim.run(2500)
    w.lib.fc_select(SD)
    w.lib.sc_set_machine(SD, U1)
    w.sim.run(1500)
    w.lib.sc_tag_set(SD, w.lib.sc_tag(SD) ^ 1)
    w.sim.run(500)
    trigs(w, "ACID")
    assert max(hears(w)) < QUIET and w.lib.sc_name(12).decode() == "!ACID"


def test_a_plugin_the_card_lacks_is_told_to_library(w):
    installs(w, "sc_acid", "machine", "sc.acid", "ACID", other=b"!")
    asks(w, "um=assign:1:sc.acid")
    w.sim.run(2500)
    assert reports(w).get(0) == 2 and w.lib.sc_name(12).decode() == "!ACID"


def test_a_user_effect_is_heard_on_the_fx_return(w):
    installs(w, "ufx_bbd", "effect", "fx.bbd", "BBD")
    w.lib.fc_select(SD)
    w.lib.fc_machine(SD, SLOTS[PLAITS])
    w.lib.fc_word(SD, 0, 100 << 8)                                # SFX1
    w.sim.run(2500)
    words = blk(60 << 8, 64 << 8, 64 << 8, 64 << 8, 60 << 8, 100 << 8, 64 << 8, 64 << 8, *PAGE2)
    w.lib.fc_voice(SD_VOICE - 4, SD, 1, 110, 0, words, 60)
    out = hears(w)
    assert out[SD_VOICE] > LOUD and max(out[2:4]) < QUIET         # OFF: nothing returns
    asks(w, "um=fx:1:fx.bbd")
    w.sim.run(2500)
    put(w, 0, TYPE, 19)                                           # UFX1
    w.sim.run(2500)
    assert text(w, 0, TYPE) == "BBD" and w.lib.sc_sfx(0, 0) != NONE14, why(w)
    w.lib.fc_voice(SD_VOICE - 4, SD, 1, 110, 0, words, 60)
    out = hears(w, 1500)
    assert max(out[2:4]) > QUIET
