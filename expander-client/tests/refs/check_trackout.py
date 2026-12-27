#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""TRACK OUT's OUT and HIT (services/trackout), which upstream has nothing to compare with: which ports play, how long a change
takes with and without a note, and that the send FX's feed holds from PRE to POST. A constant signal goes in, so the
outputs are the gains. Then its sends to the buses and the LIMIT of INSERT BUS, which bus 3 plays through, against upstream's.

    check_trackout.py [--qemu qemu-aarch64-static] [--build ../../services/build]
"""
import argparse
import array
import math
import subprocess
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
NP, NB = 6, 3                                                       # and the sends to the buses, after them
TRK, PRE_L, PRE_R, FEED, POST_L, POST_R = range(NP)
ALL, O_TRK, O_PRE, O_POST, O_NONE = range(5)
FRAMES, AT, IN = 4800, 2400, 0.125
GAIN = int(0.35 * 32768 + 0.5) / 32768 * IN


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--qemu", default="qemu-aarch64-static")
    ap.add_argument("--build", default=str(HERE.parent.parent / "services" / "build"))
    a = ap.parse_args()
    build = Path(a.build) / "aarch64"
    bad = 0

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        (tmp / "in").write_bytes(array.array("f", [IN] * FRAMES).tobytes())

        def run(*params):
            """params: (frame, first parameter, values...). The six ports, a list each."""
            lines = [f"frames {FRAMES}", "block 14", f"in 0 {tmp / 'in'}", f"in 1 {tmp / 'in'}"]
            lines += [f"param {f} {k + i} {v}" for f, k, *vs in params for i, v in enumerate(vs)]
            (tmp / "case").write_text("\n".join(lines) + "\n")
            subprocess.run([a.qemu, str(build / "run_service"), str(build / "trackout.exb"), str(tmp / "case"), str(tmp / "out")], check=True, stderr=subprocess.DEVNULL, stdout=subprocess.DEVNULL)
            x = array.array("f")
            x.frombytes((tmp / "out").read_bytes())
            return [[v / GAIN for v in x[p::NP + NB]] for p in range(NP + NB)]

        def check(name, ok):
            nonlocal bad
            bad += not ok
            print("PASS" if ok else "FAIL", name)

        def is_(x, v):
            return abs(x - v) < 1e-4

        def values(out, lev=100, pan=64, wid=64):
            return lev * 128, pan * 128, wid * 128, out

        plays = {ALL: range(NP), O_TRK: [TRK], O_PRE: [PRE_L, PRE_R, FEED], O_POST: [POST_L, POST_R, FEED], O_NONE: []}
        for out, on in plays.items():
            y = run((0, 0, *values(out)))
            check(f"OUT {out}: ports {list(on)} play from the first frame, the others never",
                  all(is_(v, p in on) for p in range(NP) for v in y[p]))

        y = run((0, 0, *values(O_PRE)), (AT, 0, *values(O_POST)))
        b = AT - AT % 14                                              # the block the change comes in
        check("a turned OUT fades over 5 ms", all(is_(y[p][b - 1], v) for p, v in ((PRE_L, 1), (POST_L, 0))) and
              0.4 < y[POST_L][b + 120] < 0.6 and all(is_(y[PRE_L][k] + y[POST_L][k], 1) for k in range(FRAMES)) and
              is_(y[POST_L][b + 241], 1) and is_(y[PRE_L][b + 241], 0))
        check("the feed holds from PRE to POST", all(is_(v, 1) for v in y[FEED]))

        far = values(O_POST, 50, 0)                                   # hard left at half the level
        y = run((0, 0, *values(O_PRE, 100, 127)), (AT, 0, *far, 1))
        want = 0.5 * 2 ** 0.5
        check("with a note the new OUT is open at once, the old one closed in about 1 ms",
              is_(y[POST_L][b - 1], 0) and 1.2 < y[PRE_R][b] < 1.35 and is_(y[PRE_R][b + 49], 0) and is_(y[PRE_L][b + 49], 0))
        check("with a note its side and level are there in about 1 ms",
              abs(y[POST_L][b + 60] - want) < 0.03 and abs(y[POST_R][b + 60]) < 0.03)

        y = run((0, 0, *values(O_PRE, 100, 127)), (AT, 0, *values(O_PRE, 50, 0)))
        check("a knob's keep upstream's 3 ms", y[PRE_R][b + 60] > 0.8 and abs(y[PRE_L][b + 1500] - want) < 1e-3)

        y = run((0, 0, *values(O_PRE, 100, 127)), (1200, 3, O_NONE), (AT, 0, *far, 1))
        check("shut: silent within 5 ms", all(is_(y[p][k], 0) for p in range(NP) for k in range(1445, b)))
        check("a note opens it whole, at its own side and level", all(is_(y[POST_L][k], want) and is_(y[POST_R][k], 0) for k in range(b, FRAMES)))

        # the sends to the buses, as upstream's core/fx/insert.cpp voice_sends: whatever OUT and LEV are
        y = run((0, 0, *values(O_NONE, 0)), (0, 5, 127, 40, 0), (AT, 5, 60, 0, 90))
        want, g, block = [[], [], []], [(v / 127) ** 2 for v in (127, 40, 0)], 14
        for at in range(0, FRAMES, block):
            n = min(block, FRAMES - at)
            for k, t in enumerate((v / 127) ** 2 for v in ((60, 0, 90) if at >= b else (127, 40, 0))):
                g1 = g[k] + (t - g[k]) * min(1.0, n / 240)
                g1 = t if abs(g1 - t) < 1e-5 else g1
                want[k] += [g[k] + (g1 - g[k]) * (i + 1) / n for i in range(n)]
                g[k] = g1
        check("the sends to buses 1 to 3 are squared and glide as upstream's, with OUT shut and LEV at 0",
              all(abs(p - q) < 1e-4 for k in range(NB) for p, q in zip(y[NP + k], want[k])))

        # bus 3 (upstream's core/fx/insert.cpp bus3): soft-limited on PRE and POST each to its own, and nothing without a chain
        (tmp / "loud").write_bytes(array.array("f", [0.9 * math.sin(k * 0.03) for k in range(FRAMES)]).tobytes())

        def bus3(limit, *type_):
            lines = [f"frames {FRAMES}", "block 48", f"in 0 {tmp / 'loud'}", f"in 1 {tmp / 'loud'}", f"param 0 25 {limit}"]
            (tmp / "case").write_text("\n".join(lines + [f"param 0 {k} {v}" for k, v in type_]) + "\n")
            subprocess.run([a.qemu, str(build / "run_service"), str(build / "insertbus.exb"), str(tmp / "case"), str(tmp / "out")], check=True, stderr=subprocess.DEVNULL, stdout=subprocess.DEVNULL)
            x = array.array("f")
            x.frombytes((tmp / "out").read_bytes())
            return x

        def soft_limit(x, lim):
            u = min(3.0, max(-3.0, x / lim))
            return min(lim, max(-lim, lim * u * (27 + u * u) / (27 + 9 * u * u)))
        filter_ = ((0, 1), (1, 100))
        free = bus3(0, *filter_)
        for limit, top in (1, 0.5), (2, 0.25):
            y = bus3(limit, *filter_)
            check(f"bus 3 returns {'PRE' if limit == 1 else 'POST'} within {top} of full scale, as upstream's",
                  max(map(abs, free)) > top and all(abs(p - soft_limit(q, top)) < 1e-5 for p, q in zip(y, free)))
        check("without a TYPE bus 3 is silent, and dry where nothing has asked for a LIMIT", not any(bus3(1)) and any(bus3(0)))
    return bad


if __name__ == "__main__":
    raise SystemExit(main())
