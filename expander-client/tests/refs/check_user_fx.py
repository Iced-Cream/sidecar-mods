#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""SEND FX with a user slot's plugin (TYPE 64..67), run by run_service under qemu-user. There is no 0.5.3 render of it: upstream
runs the plugin inside, here its return comes in by USER L and R. So it is checked against upstream's rule for a return
(core/fx/send_fx.h): faded in over 480 frames, added on the pair ROUTE names, then that pair's soft limit
(0.5 on PRE, 0.25 on POST; upstream's quiet blocks use a series within 1e-5 of it).

    check_user_fx.py [--qemu qemu-aarch64-static] [--build ../../services/build]
"""
import argparse
import array
import math
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
N, FADE = 24000, 480
COMB = 2


def f32(x):
    return array.array("f", x)


def limited(x, lim):
    return [lim * u * (27 + u * u) / (27 + 9 * u * u) for u in (v / lim for v in x)]


def same(got, want):
    return len(got) == len(want) and max(map(abs, map(float.__sub__, got, want))) < 2e-5


def render(a, d, service, lines, inputs):
    text = [f"frames {N}", "block 12"]
    for port, x in inputs.items():
        (d / f"in{port}.f32").write_bytes(x.tobytes())
        text.append(f"in {port} {d / f'in{port}.f32'}")
    (d / "case.txt").write_text("\n".join(text + lines) + "\n")
    build = Path(a.build) / "aarch64"
    subprocess.run([a.qemu, str(build / "run_service"), str(build / f"{service}.exb"), str(d / "case.txt"), str(d / "o")],
                   check=True, capture_output=True)
    out = f32([])
    out.frombytes((d / "o").read_bytes())
    return [out[p::4] for p in range(4)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--qemu", default="qemu-aarch64-static")
    ap.add_argument("--build", default=str(HERE.parent.parent / "services" / "build"))
    a = ap.parse_args()
    left = f32(0.1 * math.sin(i * 0.05) for i in range(N))
    right = f32(0.08 * math.sin(i * 0.031 + 1) for i in range(N))
    bus, none = f32(0.3 * math.sin(i * 0.02) for i in range(N)), f32([0.0] * N)
    user = {0: bus, 3: left, 4: right}
    pre, post = [limited(x, 0.5) for x in (left, right)], [limited(x, 0.25) for x in (left, right)]
    bad = []

    def check(name, ok):
        print("PASS" if ok else "FAIL", name)
        if not ok:
            bad.append(name)
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        for service in ("sendfx", "sendfxins"):
            for t in (64, 67):
                o = render(a, d, service, [f"param 0 0 {t}"], user)
                check(f"{service}: TYPE {t} plays the plugin's return on PRE",
                      same(o[0][FADE:], pre[0][FADE:]) and same(o[1][FADE:], pre[1][FADE:]))
                check(f"{service}: TYPE {t} leaves POST silent", o[2] == none and o[3] == none)
                check(f"{service}: TYPE {t} fades in", all(abs(o[0][i]) <= abs(left[i]) * (i + 1) / FADE + 1e-6 for i in range(FADE)))
            o = render(a, d, service, ["param 0 0 65", "param 0 1 127"], user)
            check(f"{service}: ROUTE POST", same(o[2][FADE:], post[0][FADE:]) and same(o[3][FADE:], post[1][FADE:]) and o[0] == none)
            o = render(a, d, service, ["param 0 0 65"], {3: left, 4: right})
            check(f"{service}: a tail sounds with nothing sent", same(o[0][FADE:], pre[0][FADE:]))
            o = render(a, d, service, ["param 0 0 65"], {0: bus})
            check(f"{service}: no plugin, silence", all(x == none for x in o))
            o = render(a, d, service, ["param 0 0 65", "param 12000 0 0"], user)
            check(f"{service}: OFF fades it out", same(o[0][FADE:12000], pre[0][FADE:12000]) and o[0][12000 + FADE + 12:] == none[12000 + FADE + 12:]
                  and any(o[0][12000:12000 + FADE]))
            check(f"{service}: a built-in TYPE does not hear it", render(a, d, service, [f"param 0 0 {COMB}"], user) ==
                  render(a, d, service, [f"param 0 0 {COMB}"], {0: bus}))
            quiet = render(a, d, service, ["param 0 0 64", "param 0 6 127"], user)
            check(f"{service}: BASE filters the return", max(map(abs, quiet[0][4800:])) < 0.02)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
