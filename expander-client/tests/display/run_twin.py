#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Runs shot_twin (README.md) at the three sizes in every look, several at a time: the host build in all of them, the
AArch64 build under qemu-user in one of each size. Exits 1 if a picture or a command differs, or upstream's own checks fail."""
import argparse
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

SIZES = ("800x480", "1024x600", "1280x720")
LOOKS = ("", "hc", "hcg", "viper", "grid")         # "" is OLED, SIDECAR, and SIDECAR's contrasts one after the other

ap = argparse.ArgumentParser()
ap.add_argument("--build", default="build")
ap.add_argument("--qemu", default="qemu-aarch64-static")
ap.add_argument("--jobs", type=int, default=os.cpu_count())
a = ap.parse_args()


def run(job):
    target, size, look = job
    build = Path(a.build) / target
    out = build / "twin" / "out" / f"{size}{'-' + look if look else ''}"
    out.mkdir(parents=True, exist_ok=True)
    cmd = ([a.qemu] if target == "aarch64" else []) + [build / "twin" / "shot_twin", build / "display_test.exb", out, size]
    r = subprocess.run([str(c) for c in cmd + [look] * bool(look)], capture_output=True, text=True, errors="replace")
    (out / "log.txt").write_text(r.stdout + r.stderr)
    said = [x for x in (r.stdout + r.stderr).splitlines() if x.startswith(("TWIN", "twin", "FAIL", "shot:"))]
    return job, r.returncode, said


jobs = [("aarch64", s, l) for s, l in zip(SIZES, ("", "grid", "hc"))] + [("host", s, l) for s in SIZES for l in LOOKS]
bad = 0
with ThreadPoolExecutor(a.jobs) as pool:
    for (target, size, look), code, said in pool.map(run, jobs):
        bad += code != 0
        print(f"{target} {size} {look or 'oled, sidecar'}: {'ok' if code == 0 else f'FAILED ({code})'}")
        for line in said:
            print("   ", line)
print(f"{len(jobs) - bad} of {len(jobs)} runs the same as upstream's")
sys.exit(bad != 0)
