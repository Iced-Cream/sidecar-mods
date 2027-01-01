# SPDX-License-Identifier: GPL-3.0-or-later
"""When JUNO asks the Rytm's knobs CUT to REL to be a patch's (../../services/juno/juno_svc.cpp, 'J' 'K'): `make pooltest`. What the
mod makes of it: ../../box/test/test_juno.py."""
import pytest

import crt
import test_blobs_run as t
import world
from test_presets import listed, say, track
from test_samples_pool import NONE, Track

pytestmark = pytest.mark.skipif(world.Pi is not crt.CPi, reason="run with EXPANDER_RUNTIME=c")


def synced(x):
    return [bytes(m) for _, m in x.mod.msgs if m[:2] == b"JK"]


def by_hand(x, pat):
    """PAT turned on the Rytm: the value, and the mod's word that it was a hand"""
    t.param(x.w, x.voice["juno"], 0, pat << 7)
    x.w.box.send("MSG", inst=x.voice["juno"], stamp=NONE, data=b"JH" + bytes([pat]))


@pytest.mark.parametrize("library", [True, False])
def test_a_patch_chosen_by_hand_reaches_the_mod_once(tmp_path, library):
    """With no LIBRARY yet, once there is one."""
    x = Track(tmp_path, tracks=(5,), machines=("juno",), library=library)
    lost = lambda: x.w.pi.inst()["dropped"] - x.dropped  # noqa: E731
    by_hand(x, 0)
    x.w.run(200)
    if not library:
        assert 2 <= lost() <= 12                                  # its knobs, and the project's list
        x.grant_library()
    x.w.run(300)
    v = x.voice["juno"]
    assert synced(x) == [b"JK" + bytes([v & 127, v >> 7, 35, 13, 58, 3, 49, 32, 0])]      # A11's
    by_hand(x, 20)
    x.w.run(500)
    assert len(synced(x)) == 2 and synced(x)[1][4:10] != synced(x)[0][4:10] and synced(x)[1][10] == 20
    was = lost()
    x.w.run(300)
    assert lost() == was


def test_a_patch_nobody_chose_asks_for_nothing(tmp_path):
    """A kit's PAT, a trig, a list that is read keep the knobs. A row edited under the PAT that plays takes them along."""
    x = track(tmp_path, "juno")
    t.param(x.w, x.voice["juno"], 0, 9 << 7)
    x.trig("juno", 57)
    x.w.run(300)
    for gen in range(1, 4):                                       # the built-ins' rows, in a list of the project's own
        say(x, f"preset=juno:add:{gen}:2:0")
    x.w.run(300)
    assert synced(x) == []
    listed(x, "juno")
    x.w.run(300)
    (m,) = synced(x)
    assert m[10] == 9 | 0x80
    x.w.box.set_project(0x22, "TWO", count=0, why=0)              # and the list goes with its project
    x.w.run(1500)
    assert len(synced(x)) == 1
