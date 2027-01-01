#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""What makes an instance of PLAITS, DAISYSP and JUNO one of a UNISON stack (../../services/common/svc.h Stack): DETUNE,
SIDE and SHARE, taken by the trig after them. Against upstream core/inst.cpp start() and render_add():

    check_unison.py [--build ../../services/build] [--target host|aarch64] [--qemu qemu-aarch64-static]
"""
import argparse
import array
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ap = argparse.ArgumentParser()
ap.add_argument("--build", default=str(HERE / "../../services/build"))
ap.add_argument("--target", default="aarch64", choices=("host", "aarch64"))
ap.add_argument("--qemu", default="qemu-aarch64-static")
opt = ap.parse_args()
failed = 0
DETUNE, SIDE, SHARE, OUT_ST = 17, 18, 19, 16


START = 12000   # past the 200 ms JUNO waits for LIBRARY's patch list


def render(service, lines, frames=START + 9600):
    """(left, right)"""
    with tempfile.TemporaryDirectory() as d:
        case, out = Path(d, "case"), Path(d, "out")
        case.write_text("\n".join([f"frames {frames}", *lines]) + "\n")
        b = f"{opt.build}/{opt.target}"
        subprocess.run(([opt.qemu] if opt.target == "aarch64" else []) + [f"{b}/run_service", f"{b}/{service}.exb", str(case), str(out)],
                       check=True, stderr=subprocess.DEVNULL)
        a = array.array("f", out.read_bytes())
    return a[0::2], a[1::2]


def check(what, ok):
    global failed
    failed += not ok
    print(f"{'ok  ' if ok else 'FAIL'} {what}")


def near(a, b, k, start=0):
    return all(abs(x - y * k) <= 2e-6 for x, y in zip(a[start:], b[start:]))


for service, name in (("plaits", "PLAITS"), ("daisy", "DAISYSP"), ("juno", "JUNO")):
    def p(f, k, v):
        return f"param {f} {k} {v}"
    plain = render(service, [f"trig {START} 60 100"])
    check(f"{name}: sounds", max(plain[0]) > 0.01)
    check(f"{name}: the three at their defaults change no sample",
          render(service, [p(0, DETUNE, 8192), p(0, SIDE, 8192), p(0, SHARE, 16383), f"trig {START} 60 100"]) == plain)
    check(f"{name}: DETUNE a whole semitone down is the note below", render(service, [p(0, DETUNE, 0), f"trig {START} 60 100"]) ==
          render(service, [f"trig {START} 59 100"]))
    half = render(service, [p(0, DETUNE, 12288), f"trig {START} 60 100"])
    check(f"{name}: 50 cents up is neither note", half != plain and half != render(service, [f"trig {START} 61 100"]))
    side = [p(0, SIDE, 12288), f"trig {START} 60 100"]
    check(f"{name}: SIDE is not heard on a mono track", render(service, side) == plain)
    l, r = render(service, [p(0, OUT_ST, 16383), *side])
    check(f"{name}: half to the right takes half of the left, the right stays", r == plain[1] and near(l, plain[0], 0.5))
    l, r = render(service, [p(0, OUT_ST, 16383), p(0, SIDE, 0), f"trig {START} 60 100"])
    check(f"{name}: all the way left: no right", l == plain[0] and not any(r))
    l, r = render(service, [p(0, SHARE, 8191), f"trig {START} 60 100"])
    check(f"{name}: SHARE is the level, over a few ms", l == r and near(l, plain[0], 8191 / 16383, START + 4800) and not near(l, plain[0], 8191 / 16383))
    late = render(service, [f"trig {START} 60 100", p(START + 2400, DETUNE, 0), p(START + 2400, SIDE, 0), p(START + 2400, SHARE, 4000)])
    check(f"{name}: a sounding note keeps its own until the next trig", late == plain)
fine = [f"param 0 9 {96 * 128}", f"trig {START} 60 100"]
check("PLAITS: 50 cents is FIN 96", render("plaits", ["param 0 9 8192", f"param 0 {DETUNE} 12288", f"trig {START} 60 100"]) == render("plaits", fine))
sys.exit(f"{failed} failed" if failed else 0)
