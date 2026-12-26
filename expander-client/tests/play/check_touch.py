#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""What Play sends the touchscreen's SEQ and SONG pages against what upstream's pages are given (port plan WP6.2), and the
edits a finger makes there. README.md has the cases.

  check_touch.py [--build ../../services/build] [--target host|aarch64] [CASE ...]
      each touch/*.case through the service, against upstream's views kept in touch/*.views
      (SONG's again with a service that never has time to spare; SEQ's cannot, its pattern is not read then)
  check_touch.py --oracle <sidecar-firmware>/core/build/play_oracle --update
      those again, from upstream's code
  check_touch.py --oracle ... --fuzz N [--seed S]
      N random runs of edits by both hands, on the touchscreen and on the Rytm, both programs run
"""
import argparse
import concurrent.futures
import glob
import os
import random
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
# How far apart they may be: the two programs do not look at the same millisecond (steps x 1000; ticks of 1/96 step)
NEAR = {"playhead": 160, "length": 40}


def views(cmd):
    with open(cmd[-1]) as f, tempfile.TemporaryDirectory() as card:
        if "\nrytm\n" in f.read() and "run_play" in " ".join(cmd):
            cmd = cmd[:-1] + ["--card", card, cmd[-1]]
        r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"{' '.join(cmd)}: {r.returncode}\n{r.stderr[-2000:]}")
    bad = [l for l in r.stdout.splitlines() if l.split()[1:2] in (["bad"], ["bad:"])]
    if bad:
        sys.exit(f"{cmd[-1]}: {bad[0]}")
    return [" ".join(l.split(" ")[2:]) for l in r.stdout.splitlines() if l.split()[1:2] == ["view"]]


def fields(line):
    """'seq NAME valid=1 track=0 ...' as (NAME, {field: text}); a text may hold spaces."""
    kind, name, rest = line.split(" ", 2)
    out = {}
    for m in re.finditer(r"(\w+)=(.*?)(?= \w+=|$)", rest):
        key = m[1]
        while key in out:
            key += "'"
        out[key] = m[2]
    return f"{kind} {name}", out


def same(key, want, got, steps):
    if want == got:
        return True
    a, b = re.split(r"(-?\d+)", want), re.split(r"(-?\d+)", got)
    if key in NEAR and len(a) == len(b) == 3 and int(a[1]) >= 0 and int(b[1]) >= 0:
        off = abs(int(a[1]) - int(b[1]))
        return min(off, abs(steps * 1000 - off)) <= NEAR[key]
    if key.rstrip("'") in ("blocks", "mutes", "scenes", "perf", "tempo", "marks", "lane"):    # times: a tick or two
        return a[::2] == b[::2] and all(abs(int(x) - int(y)) <= 4 for x, y in zip(a[1::2], b[1::2]))
    return False


def differ(want, got, fuzz=False):
    out = [] if len(want) == len(got) else [f"{len(want)} views, Play {len(got)}: --update?"]
    for w, g in zip(want, got):
        (name, a), (_, b) = fields(w), fields(g)
        out += [f"{name}: {k} {a.get(k)!r}, Play {b.get(k)!r}" for k in {**a, **b} 
                if not same(k, a.get(k, ""), b.get(k, ""), int(a.get("npages", 0)) and int(a["length"]))
                and not (fuzz and k == "edit_page")]          # (upstream's is as old as the last edit, Play's never is)
    return out


def fuzz_case(rnd):
    out = ["display", "machine 1 0x48", "machine 2 0x4a", "machine 3 0x01", "machine 5 0x13", "frames 960000", "9600 edit seq=track:1:on"]
    if rnd.random() < .6:
        out.append("+0 edit seq=track:3:on")
    out += [f"+0 edit seq=len:1:{rnd.choice([0, 16, 12, 32, 64])}", "+4800 page 1"]
    if rnd.random() < .4:
        out.append("+4800 play")
    step, note = lambda: rnd.randint(0, 18), lambda: rnd.randint(57, 64)
    for n in range(rnd.randint(30, 60)):
        gap, x, t = rnd.choice([960, 2400, 4800, 9600]) + 48 * rnd.randint(0, 20), rnd.random(), rnd.choice([0, 0, 0, 0, 2, 4])
        if x < .30:
            line = f"touch seqed=add:{t}:{step()}:{note()}:{rnd.randint(-40, 40)}:{rnd.randint(1, 127)}:{rnd.randint(1, 300)}"
        elif x < .42:
            line = f"touch seqed=move:{t}:{step()}:{note()}:{step()}:{note()}:{rnd.randint(-20, 20)}"
        elif x < .48:
            line = f"touch seqed=del:{t}:{step()}:{note()}"
        elif x < .54:
            line = f"touch seqed={rnd.choice(['len', 'vel'])}:{t}:{step()}:{note()}:{rnd.randint(1, 127)}"
        elif x < .60:
            line = f"touch seqed=chord:{t}:{step()}:{note()}:{rnd.randint(0, 12)}:{rnd.randint(0, 3)}:100:{rnd.randint(1, 200)}:{rnd.randint(-20, 20)}"
        elif x < .65:
            line = rnd.choice([f"touch seqed=strum:{t}:0:15:{rnd.randint(-12, 12)}", f"touch seqed=human:{t}:0:15:8:20:{rnd.randint(0, 9)}"])
        elif x < .78:
            line = f"touch seqed={rnd.choice(['undo', 'undo', 'redo'])}:{t}"
        elif x < .81:
            line = f"touch seqed=show:{t}"
        elif x < .86:
            line = "touch " + rnd.choice([f"seq=swing:1:{rnd.randint(50, 80)}", f"seq=poly:1:voices={rnd.randint(1, 8)}", "seq=key:D:MIN:EDIT",
                                          f"seq=seed:{rnd.randint(0, 999)}", "seq=spd:1:2X", f"seq=step:1:{step() + 1}:{note()}:90"])
        elif x < .93:                                           # the Rytm's own hands: NOTE EDIT and its undo
            line = rnd.choice(["turn 8 1", "turn 8 -1", "turn 3 1", "turn 4 -5", "turn 0 1", "tap 78"])
        elif x < .97:
            out.append(f"+{gap} key 80 1")
            out.append("+2400 tap 44")
            line, gap = "key 80 0", 2400
        else:
            line = f"select {rnd.choice([1, 2, 3])}"
        out += [f"+{gap} {line}", f"+4704 shot {n}", f"+96 view seq {n}"]
    return "\n".join(out) + "\n"


def main():
    a = argparse.ArgumentParser()
    a.add_argument("cases", nargs="*")
    a.add_argument("--build", default=os.path.join(HERE, "../../services/build"))
    a.add_argument("--target", default="host", choices=["host", "aarch64"])
    a.add_argument("--oracle")
    a.add_argument("--update", action="store_true")
    a.add_argument("--fuzz", type=int, default=0)
    a.add_argument("--seed", type=int, default=1)
    o = a.parse_args()
    slow = [] if o.fuzz or o.update else ["--slow", "8"]        # us each look at the clock takes: past touch.cpp's kViewUs in every step
    play = ([] if o.target == "host" else ["qemu-aarch64-static"]) + [f"{o.build}/{o.target}/run_play", f"{o.build}/{o.target}/play.exb"]
    cases = o.cases or sorted(glob.glob(HERE + "/touch/*.case"))
    if o.fuzz:
        cases = []
        for i in range(o.seed, o.seed + o.fuzz):
            cases.append(os.path.join(tempfile.gettempdir(), f"touch{i}.case"))
            with open(cases[-1], "w") as f:
                f.write(fuzz_case(random.Random(i)))

    def both(case):
        gold = os.path.splitext(case)[0] + ".views"
        if o.fuzz:
            return case, views([o.oracle, case]), views(play + [case]), []
        if o.update:
            with open(gold, "w") as f:
                f.write("\n".join(views([o.oracle, case])) + "\n")
        want = open(gold).read().splitlines()
        return case, want, views(play + [case]), views(play[:-1] + slow + [play[-1], case]) if slow and "song" in os.path.basename(case) else want
    failed = total = 0
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        for case, want, got, late in pool.map(both, cases):
            wrong = differ(want, got, o.fuzz) + (["with no time to spare: " + w for w in differ(want, late)] if slow else [])
            total += len(want)
            if wrong or not o.fuzz:
                print(f"{'FAIL' if wrong else 'ok  '} {os.path.basename(case)[:-5]}: {len(want)} views{', ' + case if o.fuzz else ''}")
            for w in wrong[:8]:
                print("     " + w[:600])
            failed += bool(wrong)
            if o.fuzz and not wrong:
                os.unlink(case)
    if o.fuzz:
        print(f"{o.fuzz} random runs, {total} views, {failed} failed")
    sys.exit(failed > 0)


if __name__ == "__main__":
    main()
