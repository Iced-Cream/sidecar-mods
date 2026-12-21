#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The wrapped plugins in the whole C runtime (expander-runtime's runtime/rt.c on its stepped host platform, driven by
its own simulated box): the mod ships the EXB, the runtime loads it, tries it (init, make, stress, timed blocks) and
grants it, the box sends PARAM and TRIG, and what the box hears is held against upstream's reference.

    check_runtime.py --runtime EXPANDER_RUNTIME --refs DIR [--arch host|aarch64]

A machine is silent until its first trig, so what is heard from there on is the reference from its first frame on,
wherever in the stream the trig fell. The cases have no event after the ones at frame 0 for as long as they are
compared. MIST's cases are ones that draw nothing from Beads' random generator: it is one per loaded copy, as in
upstream, and the runtime's trial has already used it.
`--arch aarch64` is for a Python that is itself AArch64, with EXPANDER_RT_LIB naming a librt.so built for it
(README.md here): the expander's own build, which must be bit exact. The host build may differ by one int16 step:
x86-64 rounds a multiply and an add twice where AArch64 rounds once.
"""
import argparse
import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
BUILD = HERE.parent / "build"
ap = argparse.ArgumentParser()
ap.add_argument("--runtime", required=True, type=Path)
ap.add_argument("--refs", required=True, type=Path)
ap.add_argument("--arch", default="host", choices=("host", "aarch64"))
a = ap.parse_args()
os.environ["EXPANDER_RUNTIME"] = "c"
sys.path[:0] = [str(a.runtime / "tests"), str(a.runtime)]

import numpy as np  # noqa: E402

import crt  # noqa: E402
from sched_figures import FIGURES  # noqa: E402
from sim.blob import inspect  # noqa: E402, F401
from sim.box import Mod, ModReq  # noqa: E402
from world import CODEC, UNITY, World  # noqa: E402

NONE = CODEC.const["NONE14"]
# plugin, case, how many frames of it to compare
CASES = (("sc_acid", "stock_48_102", 24000), ("sc_acid", "stock_60_64", 24000), ("sc_acid", "p4_127", 14400),
         ("mist", "p8_0", 24000), ("mist", "p10_127", 24000))


def header(b):
    return b[12:28].rstrip(b"\0").decode(), int.from_bytes(b[10:12], "little")


def rows(x):
    x = np.clip(x, np.float32(-1), np.float32(1)).astype(np.float32)
    return np.trunc(x * np.float32(0.7) * np.float32(32767)).astype(np.int32)


def play(plugin, case, frames):
    data = (BUILD / a.arch / f"{plugin}.exb").read_bytes()
    name, version = header(data)
    events = [l.split() for l in (a.refs / "cases" / plugin / f"{case}.txt").read_text().splitlines()]
    at0 = [e for e in events if e[0] in ("param", "trig", "release") and int(e[1]) == 0]
    after = [int(e[1]) for e in events if e[0] in ("param", "trig", "release") and int(e[1]) > 0]
    assert not after or min(after) >= frames, f"{case}: an event before frame {frames}"

    def routes(grants):
        g = grants.get(0)
        return {k: ((1, g.handles(0)[0], k), (0, k, 0), UNITY) for k in (0, 1)} if g else {}

    mod = Mod(3, items=[(CODEC.kind.BLOB, name, data, version)], requests=[ModReq(0, [[name, 1, 1]])], routes=routes)
    w = World(mods=[[mod]], sched=FIGURES, engine=1, machine=crt.lib().rt_test_machine())
    w.boxes[0].boot()
    w.run(2000)
    assert w.settle(), w.why()
    g = w.mod.grants[0]
    assert g.counts == [1], f"{name}: not granted"
    inst = g.handles(0)[0]
    params = [(16, 16383)] + [(int(k), int(v)) for w_, f, k, v in (e for e in at0 if e[0] == "param")]
    for k, v in params:
        w.box.send("PARAM", inst=inst, stamp=NONE, first=k, n=1, value=[v])
    w.run(50)
    since = w.pi.heard_frames(w.port)
    for e in at0:
        if e[0] == "trig":
            w.box.send("TRIG", inst=inst, stamp=NONE, note=int(e[2]), velocity=int(e[3]), n=0, param=[], value=[])
    w.run(frames // 48 + 200)
    got = np.rint(np.array(w.pi.heard(w.port, since)).T * 32768).astype(np.int32)
    want = rows(np.fromfile(a.refs / plugin / f"{case}.f32", "<f4").reshape(-1, 2))[:frames]
    first = int(np.flatnonzero(np.abs(got).any(1))[0]) - int(np.flatnonzero(np.abs(want).any(1))[0])
    got = got[first:first + frames]
    assert len(got) == frames
    return int(np.abs(got - want).max()), int(np.abs(want).max())


bad = 0
for plugin, case, frames in CASES:
    d, peak = play(plugin, case, frames)
    bad += d > (0 if a.arch == "aarch64" else 1)
    print(f"{plugin} {case} in the C runtime ({a.arch}): " + ("bit exact" if d == 0 else f"up to {d} steps off")
          + f" over {frames} frames, peak {peak}")
sys.exit(1 if bad else 0)
