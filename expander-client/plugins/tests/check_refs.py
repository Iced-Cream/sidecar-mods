#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The reference check of the wrapped plugins (port plan WP8.1, WP8.2): each case of the references, played by the plugin's
EXB service (loaded by the runtime's own loader, ../../tests/refs/run_service.c), against what the same plugin gave
under upstream's own host tools.

    check_refs.py --refs DIR... [--arch aarch64|host] [--qemu qemu-aarch64-static] [--tolerance STEPS]
                  [--plugins PLUGIN...]

DIR/cases/PLUGIN/*.txt are the cases (run_service's format), DIR/PLUGIN/*.f32 upstream's renders: the plugin's float
output, L and R (or one channel, for a mono machine), before the engine makes a voice row of it. Without PLUGIN: every one
DIR has cases for. The service's output is that row, so the reference is taken
through the same step here (um.cpp: within +-1, * 0.7 * 32767, cut to int16). Bit exact is a difference of 0 steps. An
effect's output (ufx_*) is the plugin's floats, compared as they are; its steps are 1 / 32768 too.
"""
import argparse
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
BUILD = HERE.parent / "build"


def effect(plugin):
    return plugin.startswith("ufx_")


def rows(x):
    x = np.clip(np.nan_to_num(x, nan=0.0), np.float32(-1), np.float32(1)).astype(np.float32)
    return np.trunc(x * np.float32(0.7) * np.float32(32767)).astype(np.int32)


def play(arch, qemu, plugin, case, tmp):
    """The service's output for a case, stereo (OUT ST on), as int16 rows."""
    c, out = tmp / f"{plugin}-{case.stem}.txt", tmp / f"{plugin}-{case.stem}.f32"
    text = case.read_text().replace("@/", f"{case.parent}/")
    c.write_text(text if effect(plugin) else "param 0 16 16383\n" + text)
    run = ([qemu] if arch == "aarch64" else []) + [str(BUILD / arch / "run_service"), str(BUILD / arch / f"{plugin}.exb"), str(c), str(out)]
    r = subprocess.run(run, capture_output=True, text=True)
    if r.returncode:
        raise RuntimeError(f"{plugin} {case.stem}: {r.stderr.strip()}")
    x = np.fromfile(out, "<f4").reshape(-1, 2)
    return x if effect(plugin) else np.rint(x * 32768).astype(np.int32)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--refs", required=True, type=Path, nargs="+")
    ap.add_argument("--arch", default="aarch64", choices=("aarch64", "host"))
    ap.add_argument("--qemu", default="qemu-aarch64-static")
    ap.add_argument("--tolerance", type=int, default=0, help="the most int16 steps a sample may differ")
    ap.add_argument("-v", action="store_true")
    ap.add_argument("--plugins", nargs="+", default=[])
    a = ap.parse_args()
    bad = 0
    with tempfile.TemporaryDirectory() as t, ThreadPoolExecutor(4) as pool:
        found = [(refs, d.name) for refs in a.refs for d in sorted((refs / "cases").glob("*")) if not a.plugins or d.name in a.plugins]
        for plugin in set(a.plugins) - {name for _, name in found}:
            print(f"{plugin}: no cases")
            bad += 1
        for refs, plugin in found:
            cases = sorted((refs / "cases" / plugin).glob("*.txt"))
            exact, worst, worst_case, sounding = 0, 0, "", 0
            for case, got in zip(cases, pool.map(lambda c: play(a.arch, a.qemu, plugin, c, Path(t)), cases)):
                want = np.fromfile(refs / plugin / f"{case.stem}.f32", "<f4")
                want = np.repeat(want, 2).reshape(-1, 2) if len(want) == len(got) else want.reshape(-1, 2)
                want = want.astype(np.float32) if effect(plugin) else rows(want)
                assert len(got) == len(want), (case, len(got), len(want))
                d = int(np.ceil(np.abs(got - want).max() * (32768 if effect(plugin) else 1)))
                sounding += bool(np.abs(want).max() > (0.01 if effect(plugin) else 300))
                exact += d == 0
                if d > worst:
                    worst, worst_case = d, case.stem
                if d > a.tolerance:
                    bad += 1
                if a.v or d > a.tolerance:
                    print(f"  {plugin} {case.stem}: {d} steps, {np.count_nonzero(got != want)} of {got.size} samples differ")
            print(f"{plugin} ({a.arch}): {exact} of {len(cases)} cases bit exact, {sounding} of them sounding"
                  + (f"; the most {worst} steps, {worst_case}" if worst else ""))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
