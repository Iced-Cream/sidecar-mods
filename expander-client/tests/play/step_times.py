#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""How long the Play service's steps take, on this machine times a factor for the Pi (port plan WP3.2a: a step may take
100 us). Runs a case several times and takes each step's median, so what else this machine does falls out.

  step_times.py [--pi 3] [--runs 9] [CASE ...]        without a case: heavy patterns made here, and the cases/ folder's
"""
import argparse
import glob
import os
import statistics
import subprocess
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))


def heavy(tracks, slides=True, page=False):
    """Steps full of what a step can hold: 4 notes, 8 locks, ratchets, chances, a random walk, a fast arpeggiator."""
    out = ["bpm 187.5", "frames 960000", "machine 1 0x00", "machine 2 0x0a", "machine 9 0x14", "machine 5 0x11"]
    at = 480

    def e(s):               # an edit a step of the control core
        nonlocal at
        out.append(f"{at} edit {s}")
        at += 48
    e("seq=seed:hold:5")
    for t in (1, 5, 2, 9)[:tracks]:
        walk = {1: "fwd", 5: "brown", 2: "ping", 9: "rnd"}[t]
        for s in ("track:{}:on", "len:{}:64", "poly:{}:voices=8", "dir:{}:" + walk):
            e("seq=" + s.format(t))
        for s in range(1, 65):
            for n in (48, 52, 55, 59):
                e(f"seq=step:{t}:{s}:{n + s % 12}:{60 + s % 40}")
            for p in range(1, 9):
                e(f"seq=lock:{t}:{s}:{p}:{(s * p * 7 + t) % 128}")
            if slides:
                e(f"seq=slide:{t}:{s}:all:1")
            if s % 2:
                e(f"seq=rtrg:{t}:{s}:cnt=4,rate=1/4,vcrv=up,pcrv=2,mode=chord,oct=1,gate=50")
            if s % 3 == 0:
                e(f"seq=cond:{t}:{s}:{60 + s % 60}")
    if tracks > 1:
        e("arp=5:mode=3,spd=5,rng=2,gate=1,swng=1")
    if page:                # the SEQ page over it: a trig held, its lock page turned, NOTE EDIT over everything selected
        out += ["200000 page 1"] + [f"{k + 4800} {c}" for k in range(240000, 880000, 80000) for c in ("key 0 1", "tap 31")]
        out += [f"{k + 4848 + 960 * j} turn 1 1" for k in range(240000, 880000, 80000) for j in range(20)]
        out += [f"{k + 28800} {c}" for k in range(240000, 880000, 80000) for c in ("key 0 0", "turn 8 1", "key 80 1", "tap 78", "key 80 0")]
        out += [f"{k + 28848 + 960 * j} turn 4 {1 - j % 2 * 2}" for k in range(240000, 880000, 80000) for j in range(20)]
        out += [f"{k + 52800} {c}" for k in range(240000, 880000, 80000) for c in ("key 80 1", "tap 44", "key 80 0", "tap 45", "tap 45")]
    out += ["240000 play", "330000 pattern 1 0", "480000 pattern 0 1", "600000 project", "900000 stop"]
    return "\n".join(sorted(out, key=lambda l: int(l.split()[0]) if l[0].isdigit() else -1)) + "\n"


def main():
    a = argparse.ArgumentParser()
    a.add_argument("cases", nargs="*")
    a.add_argument("--build", default=os.path.join(HERE, "../../services/build"))
    a.add_argument("--pi", type=float, default=3)
    a.add_argument("--runs", type=int, default=9)
    o = a.parse_args()
    names = {os.path.splitext(os.path.basename(c))[0]: open(c).read() for c in o.cases or sorted(glob.glob(HERE + "/cases/*.case"))}
    if not o.cases:
        names.update({"one full track": heavy(1), "four full tracks": heavy(4), "four, no slides": heavy(4, False), "four, the page": heavy(4, page=True)})
        names.update({"page " + os.path.basename(c)[:-5]: open(c).read() for c in sorted(glob.glob(HERE + "/pages/*.case"))})
    print(f"us a step, this machine x {o.pi:g}, the median of {o.runs} runs each")
    for name, text in names.items():
        times = {}
        with tempfile.NamedTemporaryFile("w", suffix=".case") as f:
            f.write(text)
            f.flush()
            for _ in range(o.runs):
                r = subprocess.run([f"{o.build}/host/run_play", f"{o.build}/host/play.exb", f.name, "--time", str(o.pi), "--over", "0.001"],
                                   capture_output=True, text=True, check=True)
                for l in r.stderr.splitlines():
                    w = l.replace(":", " ").split()
                    if len(w) == 5 and w[0].isdigit():
                        times.setdefault(int(w[0]), []).append(float(w[3]))
        t = sorted((statistics.median(v), k) for k, v in times.items() if len(v) > o.runs // 2)
        us = [x for x, _ in t]
        print(f"{name:18} mean {statistics.mean(us):5.1f}  99 % {us[len(us) * 99 // 100]:5.1f}  99.9 % {us[int(len(us) * .999)]:5.1f}  "
              f"worst {', '.join(f'{x:.0f} (frame {k})' for x, k in t[-4:][::-1])}")


if __name__ == "__main__":
    main()
