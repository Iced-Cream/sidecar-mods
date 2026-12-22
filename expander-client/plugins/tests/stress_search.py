#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Finds a wrapped plugin's dearest knobs, for stress/<manifest id>.json (../README.md, "Stress"): from its defaults and from
a few random places, each knob is tried at its ends, its middle and, for a list, at every name, and the dearest kept, until a
round finds nothing dearer; the dearest of all is taken. What is timed is process()
over half a second of a held note (an effect: over noise), by the host runner, the best of several runs.

    stress_search.py [--write] PLUGIN=MANIFEST...

Prints the cost at the defaults and at the dearest knobs, as a share of real time on this computer. --write writes the file of a
plugin whose dearest knobs cost over 5 % more than its defaults; without one the runtime times the defaults. These are this
computer's times: they rank a plugin's states, they are not the expander's budget, which the expander measures.
"""
import argparse
import json
import random
import re
import subprocess
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
HOST = HERE.parent / "build" / "host"
FRAMES = 24000
STARTS = 5
STEP = 1.03                # a change counts from 3 % on: less is the clock's noise
TMP = Path(tempfile.mkdtemp())
np.random.default_rng(1).uniform(-.5, .5, FRAMES).astype("<f4").tofile(TMP / "in.f32")


def cost(plugin, effect, p, note, runs=3):
    lines = [f"frames {FRAMES}", "block 24", "ftz"] + ([f"in {TMP}/in.f32"] if effect else ["param 0 16 16383"])
    lines += [f"param 0 {k - 1} {v * 128}" for k, v in p.items()] + ([] if effect else [f"trig 0 {note} 127"])
    case = TMP / f"{plugin}.txt"
    case.write_text("\n".join(lines) + "\n")
    best = None
    for _ in range(runs):
        r = subprocess.run([HOST / "run_service", HOST / f"{plugin}.exb", case, TMP / f"{plugin}.f32"], capture_output=True, text=True, check=True)
        ns = int(re.search(r"time (\d+) ns", r.stderr)[1])
        best = ns if best is None else min(best, ns)
    return best


def search(arg):
    plugin, manifest = arg.split("=")
    m = json.loads(Path(manifest).read_text(encoding="utf-8"))
    effect = plugin.startswith("ufx_")
    knobs = {k["p"]: k for k in m["knobs"]}
    rnd = random.Random(plugin)
    defaults = {q: k.get("default", 64) for q, k in knobs.items()}
    notes = () if effect or m.get("pitch") == "none" else (24, 48, 60, 84, 108)

    def values(q):
        k = knobs[q]
        lo, hi = k.get("min", 0), k.get("max", 127)
        n = len(k.get("names", [])) if k.get("look") == "list" else 0
        return [v for v in ([min(127, -(-128 * i // n)) for i in range(n)] if n else (lo, (lo + hi) // 2, hi)) if lo <= v <= hi]

    def dearer(p, note, best):
        """The cost when it is over best by more than the clock's noise, else None: one run first, three to be sure."""
        if cost(plugin, effect, p, note, 1) <= best * STEP:
            return None
        c = cost(plugin, effect, p, note)
        return c if c > best * STEP else None

    def climb(p, note):
        best = cost(plugin, effect, p, note)
        for _ in range(3):
            before = best
            for n in notes:
                if n != note and (c := dearer(p, n, best)):
                    best, note = c, n
            for q in knobs:
                for v in values(q):
                    if v != p[q] and (c := dearer(p | {q: v}, note, best)):
                        best, p = c, p | {q: v}
            if best == before:
                break
        return best, p, note

    starts = [defaults] + [{q: rnd.choice(values(q)) for q in knobs} for _ in range(STARTS)]
    _, p, note = max((climb(s, 60) for s in starts), key=lambda x: x[0])
    base, best = cost(plugin, effect, defaults, 60, 9), cost(plugin, effect, p, note, 9)
    return plugin, m["id"], base, best, {str(q): v for q, v in p.items() if v != defaults[q]}, note


ap = argparse.ArgumentParser()
ap.add_argument("--write", action="store_true")
ap.add_argument("plugins", nargs="+")
a = ap.parse_args()
with ThreadPoolExecutor(3) as pool:   # (one core is left for the rest)
    for plugin, ident, base, best, changed, note in pool.map(search, a.plugins):
        worth = best > base * 1.05
        print(f"{plugin}: {base / 5e6:.2f} % at the defaults, {best / 5e6:.2f} % at " + (json.dumps(changed) + f", note {note}" if worth else "most: the defaults do"), flush=True)
        if a.write and worth:
            (HERE.parent / "stress" / f"{ident}.json").write_text(json.dumps({"p": changed} | ({} if plugin.startswith("ufx_") else {"note": note})) + "\n", encoding="utf-8")
