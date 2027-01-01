#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The Play service against upstream's own sequencer (port plan WP3.2a). README.md has the cases and the logs.

  check_play.py [--build ../../services/build] [--runner "qemu-aarch64-static .../run_play"] [CASE ...]
      each cases/*.case through the service, against the oracle's log kept in golden/
  check_play.py --oracle <sidecar-firmware>/core/build/play_oracle --update
      the golden logs again, from upstream's code
  check_play.py --oracle ... --fuzz N [--seed S]
      N random patterns, both programs run

A note must start and end on the same render block (12 frames) on both sides, with the same pitch and velocity, and a
locked parameter must move on the same one. Two things differ by design, and only where a case's own command says so:
what starts at once on a command (PLAY's first step, an edit under the playhead) starts up to LATE frames after upstream's,
since a service hands its notes over ahead of the block being rendered; and its end moves along.
"""
import argparse
import bisect
import collections
import concurrent.futures
import glob
import os
import random
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
LATE = 12 + 96 + 48 + 12      # the box's block, the frames worked ahead, a pass of the control core, a block of the planner's
Note = collections.namedtuple("Note", "voice note vel on off stolen")


def read_case(path):
    cmds, fm = [], set()
    for l in open(path):
        w = l.split("#")[0].split()
        if len(w) > 1 and w[0].isdigit():
            cmds.append((int(w[0]), w[1]))
        elif w and w[0] == "machine" and int(w[2], 0) & 0x78 == 0x48:
            fm.add(int(w[2], 0) & 7)
    return cmds, fm


def read_log(text, fm):
    """The notes (a pitch started again ends the one before) and the parameters' moves of a log, oldest first."""
    notes, open_, params, now, bad = [], {}, [], {}, []

    def end(v, n, h, stolen=False):
        on, vel, _ = open_.pop((v, n))
        notes.append(Note(v, n, vel, on, h, stolen))
    lines = [l.split() for l in text.splitlines()]
    near = lambda i: [j for j in range(i + 1, min(i + 4, len(lines))) if len(lines[j]) > 5]
    order = sorted((i for i, w in enumerate(lines) if len(w) > 1 and w[1] in ("on", "off", "param")),
                   key=lambda i: (int(lines[i][0]), i))
    for i in order:
        w = lines[i]
        h, v = int(w[0]), int(w[2])
        if w[1] == "on":
            n = int(w[3])
            at = w[5] if len(w) > 5 else None                # the instance, in the service's log
            for k in [k for k in open_ if k == (v, n) or at and open_[k][2] == at]:
                end(*k, h, k != (v, n))
            open_[v, n] = h, int(w[4]), at
        elif w[1] == "off":
            taken = any(int(lines[j][0]) == h and lines[j][1] == "on" and len(w) > 4 and lines[j][5] == w[4]
                        for j in near(i))                # its instance starts another note on this frame
            for k in [k for k in open_ if k[0] == v and int(w[3]) in (-1, k[1])]:
                end(*k, h, taken)
        elif len(w) < 6 or w[5].endswith(".0"):
            p, x = int(w[3]), float(w[4])
            if p > 16 or (v in fm and p == 12) or now.get((v, p), 64.0) == x:   # UNISON's three and 6-OP FM's CHD: voice.cpp's own
                continue
            now[v, p] = x
            params.append((v, p, x, h))
    for v, n in list(open_):
        end(v, n, None)
    bad = [" ".join(w) for w in lines if len(w) > 1 and w[1] == "bad"]
    return notes, params, bad


def one_a_frame(notes):
    """Notes of one pitch started on one frame: one is heard, and which one's velocity upstream's event list leaves open."""
    out = {}
    for n in sorted(notes, key=lambda n: (n.on, n.off or 1 << 40)):
        out[n.on] = n._replace(vel=0) if n.on in out else n
    return list(out.values())


def compare(name, case, want, got, quiet=False):
    cmds, fm = read_case(case)
    wn, wp, _ = read_log(want, fm)
    gn, gp, errors = read_log(got, fm)
    at_once = [h for h, c in cmds]
    # A stop or a mute: what was handed over ahead of it still arrives, and ends there
    stops = [h for h, c in cmds if c in ("stop", "pause", "5")]
    after = lambda h: any(0 <= h - s <= LATE for s in stops)
    spare = [n for n in gn if after(n.on) and n.off is not None and n.off - n.on <= LATE]
    gn = [n for n in gn if n not in spare]
    ends = [h for h, c in cmds if c in ("stop", "pause")]
    wp, gp = ([p for p in side if not any(0 <= p[3] - s <= LATE for s in ends)] for side in (wp, gp))
    late = [0]

    def same(w, g, span=2 * LATE):   # g on w's frame, or, for what a command started, a little later
        if w == g or w is None or g is None:
            return w == g
        if 0 < g - w <= LATE and any(0 <= w - h <= span for h in at_once):
            late[0] += 1
            return True
        return False
    a, b = collections.defaultdict(list), collections.defaultdict(list)
    for side, notes in ((a, wn), (b, gn)):
        for n in notes:
            side[n.voice, n.note].append(n)
    for k in sorted(set(a) | set(b)):
        x, y = one_a_frame(a[k]), one_a_frame(b[k])
        for i in range(max(len(x), len(y))):
            w, g = x[i] if i < len(x) else None, y[i] if i < len(y) else None
            if not w or not g or not same(w.on, g.on) or w.vel != g.vel and w.vel and g.vel or not (
                    same(w.off, g.off) or g.stolen and g.off < (w.off or 1 << 40) or
                    (w.off and g.off and abs(g.off - w.off - (g.on - w.on)) < 12)):
                errors.append(f"voice {k[0]} note {k[1]}: upstream {w and (w.on, w.off, w.vel)}, Play {g and (g.on, g.off, g.vel)}")
                break
    base = {(int(w[2]), int(w[3])): float(w[4]) for w in map(str.split, want.splitlines()) if w[1:2] == ["base"]}
    a, b = collections.defaultdict(list), collections.defaultdict(list)
    for side, params in ((a, wp), (b, gp)):
        for v, p, x, h in params:
            side[v, p].append((h, x))

    def value(moves, h):         # where the knob stands from frame h on
        i = bisect.bisect_right(moves, (h, 1e9)) - 1
        return moves[i][1] if i >= 0 else None
    for k in sorted(set(a) | set(b)):
        x, y = a[k], b[k]        # (a knob let go: upstream's machine and this test's box hold it at different places)
        rest = base.get(k, 64.0)
        alike = lambda w, g: w in (None, rest) and g in (None, 64.0) or abs((rest if w is None else w) - (64.0 if g is None else g)) <= 0.3
        for h in sorted({h for h, _ in x} | {h for h, _ in y}):
            if alike(value(x, h), value(y, h)):
                continue
            if any(0 <= h - s <= 100000 for s in at_once) and (
                    any(alike(value(x, h), value(y, h + d)) for d in range(0, LATE + 1, 12)) and
                    any(alike(value(x, h - d), value(y, h)) for d in range(0, LATE + 1, 12))):
                late[0] += 1
                continue
            errors.append(f"voice {k[0]} parameter {k[1] + 1} at {h}: upstream {value(x, h)}, Play {value(y, h)}")
            break
    if errors and quiet:
        return False, len(wn)
    if quiet:
        return not errors, len(wn)
    print(f"{'ok  ' if not errors else 'FAIL'} {name}: {len(wn)} notes, {len(wp)} parameter moves, {late[0]} late by design")
    for e in errors[:8]:
        print("     " + e)
    return not errors, len(wn)


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"{' '.join(cmd)}: {r.returncode}\n{r.stderr[-2000:]}")
    return r.stdout


def fuzz_case(rnd):
    """A random pattern and play of it, in the edit lines both sides take."""
    voices = {1: 0, 2: 2, 5: 1, 6: 3, 7: 5, 9: 4, 11: 6}
    tracks = rnd.sample(sorted(voices), rnd.randint(1, 4))
    bpm = rnd.choice([125, 125, 187.5, 62.5, 150, 100, 60, 250])
    out = [f"bpm {bpm}", "frames 720000"]
    for t in tracks:
        out.append(f"machine {t} {rnd.choice([0x00, 0x08, 0x10]) | voices[t]:#04x}")
    e = lambda at, s: out.append(f"{at} edit {s}")
    e(480, f"seq=seed:hold:{rnd.randint(0, 9999)}" if rnd.random() < .5 else f"seq=seed:{rnd.randint(0, 9999)}")

    def step(at, t, s):
        for _ in range(rnd.choice([1, 1, 1, 2, 3])):
            e(at, f"seq=step:{t}:{s}:{rnd.randint(30, 90)}:{rnd.randint(1, 127)}")
        if rnd.random() < .35:
            e(at, f"seq=cond:{t}:{s}:{rnd.randint(1, 142)}")
        for _ in range(rnd.choice([0, 0, 0, 1, 2])):
            e(at, f"seq=lock:{t}:{s}:{rnd.randint(1, 16)}:{rnd.randint(0, 127)}")
        if rnd.random() < .15:
            e(at, f"seq=slide:{t}:{s}:all:1")
        if rnd.random() < .1:
            e(at, f"seq=lcond:{t}:{s}:all:{rnd.choice(['1:2', '50%', '1st', 'fill'])}")
        if rnd.random() < .3:
            e(at, f"seq=rtrg:{t}:{s}:cnt={rnd.randint(0, 16)},rate={rnd.choice(['auto', '2', '1', '2/3', '1/2', '1/3', '1/4', '1/6', '1/8'])},"
                  f"vcrv={rnd.choice(['flat', 'up', 'down', 'updn'])},pcrv={rnd.randint(-12, 12)},"
                  f"mode={rnd.choice(['chord', 'walk', 'up', 'down', 'updn', 'rnd', 'played', 'conv'])},oct={rnd.randint(1, 2)},"
                  f"gate={rnd.randint(1, 100)}")
        if rnd.random() < .3:
            e(at, f"seq=fx:{t}:{s}:{rnd.randint(1, 2)}:" + rnd.choice(
                ["RTG:3", "DLY:24", "CUT:20", "RND:5", "RNV:30", "OCT:-1", "TRS:7", "JMP:3", "JRN:4", "LOP:2x3", "SKP:2", "DIR:rev",
                 "CHN:50", "FIL:1"]))
    for t in tracks:
        e(480, f"seq=track:{t}:on")
        e(480, f"seq=poly:{t}:voices=8")
        n = rnd.choice([0, 0, 5, 7, 12, 16, 24, 32, 64])
        e(480, f"seq=len:{t}:{n}")
        if rnd.random() < .4:
            e(480, f"seq=swing:{t}:{rnd.randint(50, 80)}")
        if rnd.random() < .5:
            e(480, f"seq=spd:{t}:{rnd.choice(['1/8', '1/4', '1/2', '3/4', '3/2', '2', '2/3', '5/4', '7/8'])}")
        if rnd.random() < .5:
            e(480, f"seq=dir:{t}:{rnd.choice(['fwd', 'rev', 'pend', 'ping', 'rnd', 'brown'])}")
        if rnd.random() < .3:
            e(480, f"seq=rnd:{t}:mode={rnd.choice(['steps', 'track'])},low={rnd.randint(20, 80)},oct={rnd.randint(1, 4)},"
                   f"wght={rnd.choice(['flat', 'root', 'chord', 'low', 'high', 'step'])}")
        if rnd.random() < .2:
            e(480, f"seq=smod:{t}:src={rnd.choice([1, 8, 9, 12, 16])},range={rnd.randint(2, 64)},quant={rnd.choice(['step', 'loop', 'bar'])},"
                   f"aff={rnd.choice(['notes', 'chance', 'order', 'all'])}")
        for _ in range(rnd.randint(1, 10)):
            step(480, t, rnd.randint(1, n or 16))
    if rnd.random() < .5:
        e(480, f"seq=key:{rnd.choice(['C', 'F#', 'A'])}:{rnd.choice(['MAJ', 'MIN', 'PENT', 'BLUES'])}:play")
    out.append("6144 play")
    at = 6144
    for _ in range(rnd.randint(0, 6)):       # edits while it plays, mutes, FILL, a pause
        at += rnd.randint(200, 1200) * 48
        x = rnd.random()
        if at > 640000:
            break
        if x < .5:
            step(at, rnd.choice(tracks), rnd.randint(1, 16))
        elif x < .7:
            out.append(f"{at} c {rnd.randint(0, 1)}")
        elif x < .9:
            m = sum(1 << t - 1 for t in tracks if rnd.random() < .5)
            out.append(f"{at} 5 {m & 127:x} {m >> 7:x}")
    out.append(f"{690000 // 48 * 48} stop")
    return "\n".join(sorted(out, key=lambda l: int(l.split()[0]) if l[0].isdigit() else -1)) + "\n"


def main():
    a = argparse.ArgumentParser()
    a.add_argument("cases", nargs="*")
    a.add_argument("--build", default=os.path.join(HERE, "../../services/build"))
    a.add_argument("--target", default="host", choices=["host", "aarch64"])
    a.add_argument("--oracle")
    a.add_argument("--update", action="store_true")
    a.add_argument("--fuzz", type=int, default=0)
    a.add_argument("--seed", type=int, default=1)
    a.add_argument("--keep")
    a.add_argument("options", nargs="*", help="after --: options of run_play")
    argv = sys.argv[1:]
    extra = []
    if "--" in argv:
        extra = argv[argv.index("--") + 1:]
        argv = argv[:argv.index("--")]
    o = a.parse_args(argv)
    play = ([] if o.target == "host" else ["qemu-aarch64-static"]) + [f"{o.build}/{o.target}/run_play", f"{o.build}/{o.target}/play.exb"]
    failed = total = 0
    if o.fuzz:
        def both(i, text):
            with tempfile.NamedTemporaryFile("w", prefix=f"play{i}_", suffix=".case", delete=False) as f:
                f.write(text)
            return f.name, run([o.oracle, f.name]), run(play + [f.name] + extra)

        def moved(text, by):         # what is done while it plays, a little later
            return re.sub(r"(?m)^(\d+) (edit|[c5])\b", lambda m: m[0] if int(m[1]) < 6144 else f"{int(m[1]) + by} {m[2]}", text)

        # An edit that falls on the frames Play has handed over already comes after them there, before them upstream: a
        # case that differs counts only if it still does with its edits 10 and 23 ms later
        def one(i):
            text = fuzz_case(random.Random(i))
            path, want, got = both(i, text)
            edge = False
            if not compare("", path, want, got, True)[0]:
                for by in (480, 1104):
                    p, w, g = both(i, moved(text, by))
                    edge |= compare("", p, w, g, True)[0]
                    os.unlink(p)
            return i, path, want, got, edge
        with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
            edges = 0
            for i, path, want, got, edge in pool.map(one, range(o.seed, o.seed + o.fuzz)):
                ok, n = compare(f"seed {i}", path, want, got, edge)
                edges += edge
                ok |= edge
                failed += not ok
                total += n
                if ok:
                    os.unlink(path)
                else:
                    print("     " + path)
        print(f"{o.fuzz} random patterns, {total} notes, {edges} with an edit on a step's edge, {failed} failed")
        sys.exit(failed > 0)
    for case in o.cases or sorted(glob.glob(HERE + "/cases/*.case")):
        name = os.path.splitext(os.path.basename(case))[0]
        gold = f"{HERE}/golden/{name}.log"
        if o.update:
            os.makedirs(HERE + "/golden", exist_ok=True)
            open(gold, "w").write(run([o.oracle, case]))
        ok, _ = compare(name, case, open(gold).read(), run(play + [case] + extra))
        failed += not ok
    sys.exit(failed > 0)


if __name__ == "__main__":
    main()
