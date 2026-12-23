# SPDX-License-Identifier: GPL-3.0-or-later
"""JUNO and 6-OP FM on the project's presets (services/common/preset_list.h), heard: `make pooltest`. A listed preset
sounds as itself whatever came first, the voice's trig, LIBRARY or the list. LIBRARY's own ways: ../library/test_presets.py."""
import pytest

import crt
import test_blobs_run as t
import world
from test_samples_pool import NONE, Track

pytestmark = pytest.mark.skipif(world.Pi is not crt.CPi, reason="run with EXPANDER_RUNTIME=c")
FOLDER = {"juno": 2, "fm": 3}                                     # FACTORY and ROM in the index of a card with no presets
ROW, PRESET = 9, 40
MACHINES = pytest.mark.parametrize("machine", ["juno", "fm"])


def say(x, words):
    before = len(x.mod.msgs)
    x.w.box.send("MSG", inst=x.control, stamp=NONE, data=b"PC" + words.encode())
    x.w.run(60)
    return [bytes(m)[2:].decode() for _, m in x.mod.msgs[before:] if m[:2] == b"PA"]


def listed(x, machine, preset=PRESET):
    """The project's list with a built-in in ROW."""
    for gen in range(1, 4):                                       # any: the list holds the built-ins' rows then
        say(x, f"preset={machine}:add:{gen}:{FOLDER[machine]}:0")
    assert say(x, f"{machine}=swap:{preset}:{ROW}") == [f"{machine} slots {preset} and {ROW} swapped"]


def pat(x, machine, p):
    t.param(x.w, x.voice[machine], 0, p << 7)


def heard(x, machine, ms=300, before=lambda: None):
    start = x.mark()
    before()
    x.trig(machine, 57)
    x.w.run(ms)
    return x.heard(start)


def track(tmp_path, machine, library=True):
    x = Track(tmp_path, machines=(machine,), library=library)
    if library:
        x.w.box.set_project(0x11, "ONE", count=0, why=0)
        x.w.run(600)
    return x


def alike(a, b, n=6000):
    return all(p[:n] == q[:n] for p, q in zip(a, b))


@MACHINES
def test_a_listed_preset_is_what_its_pat_plays(tmp_path, machine):
    x = track(tmp_path / "a", machine)
    pat(x, machine, ROW)
    x.w.run(400)
    _, own = heard(x, machine)
    y = track(tmp_path / "b", machine)
    listed(y, machine)
    pat(y, machine, ROW)
    y.w.run(400)
    late, got = heard(y, machine)
    assert late < 400 and any(got[0]) and not alike(got, own)
    y.sound()
    z = track(tmp_path / "c", machine)                            # the edit comes to a voice that has the list
    pat(z, machine, ROW)
    z.w.run(400)
    listed(z, machine)
    z.w.run(400)
    assert alike(heard(z, machine)[1], got)
    z.sound()


def anew(x, machine):
    """The track's machine made anew and trigged before it can have the list."""
    request = next(r for r in x.mod.requests if r.req == 0)
    x.release(0)
    x.w.run(1000)
    request.on = True
    x.mod.requests.append(request)
    x.w.box.ask(x.mod, request)
    for _ in range(500):
        if 0 in x.mod.grants:
            break
        x.w.run(1)
    x.voice[machine] = x.mod.grants[0].handles(0)[0]
    x.w.run(5)                                                    # (before that no machine's trig arrives)
    return heard(x, machine, 700, before=lambda: pat(x, machine, ROW))


@MACHINES
def test_a_first_trig_waits_for_the_list(tmp_path, machine):
    x = track(tmp_path / "a", machine)
    listed(x, machine)
    pat(x, machine, ROW)
    x.w.run(400)
    _, want = heard(x, machine)
    late, got = anew(x, machine)
    assert late < 48 * 100 and alike(got, want)


@MACHINES
def test_without_a_library_the_built_ins_play_a_little_late(tmp_path, machine):
    x = track(tmp_path / "a", machine)
    pat(x, machine, ROW)
    x.w.run(400)
    _, want = heard(x, machine)
    y = track(tmp_path / "b", machine, library=False)
    late, got = anew(y, machine)
    assert 48 * 150 < late < 48 * 260 and alike(got, want)
    y.w.run(1500)
    assert heard(y, machine)[0] < 1000                            # once in its life


@MACHINES
def test_a_library_made_again_has_the_same_list(tmp_path, machine):
    got = []
    for again in (False, True):
        x = track(tmp_path / str(again), machine)
        listed(x, machine)
        pat(x, machine, ROW)
        x.w.run(1500)                                             # its records are written
        if again:
            x.release(14)
        x.w.run(200)
        if again:
            x.grant_library()
        else:
            x.w.run(300)
        x.w.run(600)
        late, lr = heard(x, machine)
        assert late < 400
        got.append(lr)
    assert alike(*got)
    assert say(x, f"{machine}=ren:{ROW}:MINE") == [f"{machine} slot {ROW} renamed"]
