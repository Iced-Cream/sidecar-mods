#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The SEQ page against upstream's own (port plan WP6.1): every picture pixel by pixel, the trig and PAGE keys' LEDs, the
keys the page takes. README.md has the cases.

  check_page.py [--build ../../services/build] [--target host|aarch64] [CASE ...]
      each pages/*.case through the service, against upstream's kept in pages/*.shots, and once more with the 3x5 font sent as
      the Rytm's own
  check_page.py --oracle <sidecar-firmware>/core/build/play_oracle --update
      those again, from upstream's code
  check_page.py --oracle ... --fuzz N [--seed S]
      N random runs of keys and turns, both programs run
  --show          draws the pictures that differ, --show-all every one
"""
import argparse
import base64
import concurrent.futures
import glob
import os
import random
import subprocess
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
WHAT = ["the page open", "the keys taken (trigs, YES, UP and DOWN, DATA)", "the trig LEDs", "the PAGE LEDs"]


def shots(cmd):
    with open(cmd[-1]) as f, tempfile.TemporaryDirectory() as card:   # a case with a Rytm that answers has a card, too
        if "\nrytm\n" in f.read() and "run_play" in " ".join(cmd):
            cmd = cmd[:-1] + ["--card", card, cmd[-1]]
        r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"{' '.join(cmd)}: {r.returncode}\n{r.stderr[-2000:]}")
    bad = [l for l in r.stdout.splitlines() if l.split()[1:2] == ["bad"]]
    if bad:
        sys.exit(f"{cmd[-1]}: {bad[0]}")
    return [(w[2], w[3:7], bytes.fromhex(w[7])) for w in map(str.split, r.stdout.splitlines()) if w[1:2] == ["shot"]]


def with_font(text):
    """The case with the 3x5 font sent as the Rytm's own: nothing may look different."""
    with open(HERE + "/../../upstream/core/ui/fonts/font3x5.h") as f:
        cols = [int(x, 16) for l in f if l.startswith("    0x") for x in l.split("//")[0].replace(",", " ").split()]
    glyphs = [f"03 04 {cols[k]:02x} {cols[k + 1]:02x} {cols[k + 2]:02x}" for k in range(0, len(cols), 3)]
    font = [f"0 raw 63 01 {0x20 + k:02x} 01 " + " ".join(glyphs[k:k + 8]) for k in range(0, 64, 8)]
    lines = text.splitlines()
    first = next(i for i, l in enumerate(lines) if l[:1].isdigit())
    return "\n".join(lines[:first] + font + lines[first:]) + "\n"


def drawn(want, got):
    """Both as text, two rows a line: what only upstream has is a -, what only Play has a +."""
    bit = lambda p, x, y: p[y * 16 + x // 8] >> (7 - x % 8) & 1
    for y in range(64):
        yield "".join(" -+#"[bit(want, x, y) | bit(got, x, y) << 1] for x in range(128)).rstrip()


def pixels(want, got):
    """How many differ. The playhead stands where it was when the page was last drawn, which is not the same millisecond on
    both sides: one pixel to the side of upstream's it is the same."""
    off = [(k * 8 % 128 + b, k // 16) for k, (x, y) in enumerate(zip(want, got)) for b in range(8) if (x ^ y) >> (7 - b) & 1]
    cols = {x for x, _ in off}
    return 0 if len(cols) == 2 and max(cols) - min(cols) == 1 and min(y for _, y in off) > 24 else len(off)


def differ(want, got):
    """(picture, what) of every difference."""
    out = [] if [w[0] for w in want] == [g[0] for g in got] else [("", "not the same pictures: --update?")]
    for (shot, ws, wp), (_, gs, gp) in zip(want, got):
        out += [(shot, f"{what} {w}, Play {g}") for what, w, g in zip(WHAT, ws, gs)
                if w != g and not (what.startswith("the keys") and "0" in (ws[0], gs[0]))]
        off = pixels(wp, gp) if ws[0] == gs[0] == "1" else 0
        if off:
            out.append((shot, f"{off} pixels"))
    return out


def fuzz_case(rnd):
    """Random keys and turns on a poly track's page, a picture after each."""
    out = ["machine 1 0x48", "machine 2 0x4a", "machine 5 0x01", "frames 1440000", "9600 edit seq=track:1:on"]
    out.append(f"+0 edit seq=len:1:{rnd.choice([16, 16, 12, 32, 40, 64])}")
    for _ in range(rnd.randint(0, 9)):
        out.append(f"+0 edit seq=step:1:{rnd.randint(1, 20)}:{rnd.randint(40, 80)}:{rnd.randint(1, 127)}")
    out.append("+4800 page 1")
    held, func = set(), False
    pages = [0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x10]
    for n in range(rnd.randint(60, 120)):
        gap, x = rnd.choice([2400, 4800, 4800, 9600, 24000]) + 48 * rnd.randint(0, 40), rnd.random()
        if x < .42:
            e = rnd.choice([0, 1, 2, 3, 4, 6, 7, 8, 8])      # (not F: LATENCY is not turned here)
            out.append(f"+{gap} turn {e} {rnd.choice([1, 1, -1, -1, 2, -3, 7, -12])}")
        elif x < .56:
            k = rnd.choice(sorted(held)) if held and rnd.random() < .6 else rnd.randint(0, 15)
            out.append(f"+{gap} key {k:x} {int(k not in held)}")
            held ^= {k}
        elif x < .62:
            out.append(f"+{gap} tap {rnd.randint(0, 15):x}" if not held else f"+{gap} tap {rnd.choice(pages):x}")
        elif x < .72:
            out.append(f"+{gap} tap {rnd.choice(pages):x}")
        elif x < .78:
            func = not func
            out.append(f"+{gap} key 80 {int(func)}")
        elif x < .84:
            out.append(f"+{gap} tap {rnd.choice([0x40, 0x41, 0x42, 0x43, 0x84]):x}")
        elif x < .92:
            out.append(f"+{gap} tap {rnd.choice([0x44, 0x44, 0x45]):x}")
        elif x < .97:
            out.append(f"+{gap} tap {rnd.randint(0x70, 0x78):x}")
        else:
            t = rnd.choice([1, 1, 2, 5])
            out.append(f"+{gap} select {t}")
        out.append(f"+3120 shot {n}")
        if rnd.random() < .06:
            out.append("+2400 page 1")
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
    a.add_argument("--show", action="store_true")
    a.add_argument("--show-all", action="store_true")
    o = a.parse_args()
    play = ([] if o.target == "host" else ["qemu-aarch64-static"]) + [f"{o.build}/{o.target}/run_play", f"{o.build}/{o.target}/play.exb"]
    cases = o.cases or sorted(glob.glob(HERE + "/pages/*.case"))
    if o.fuzz:
        cases = []
        for i in range(o.seed, o.seed + o.fuzz):
            cases.append(os.path.join(tempfile.gettempdir(), f"page{i}.case"))
            with open(cases[-1], "w") as f:
                f.write(fuzz_case(random.Random(i)))

    def both(case):
        gold = os.path.splitext(case)[0] + ".shots"
        if o.fuzz:
            want, got = shots([o.oracle, case]), shots(play + [case])
            if differ(want, got):             # a footer that ends on that very millisecond (Play's end up to 10 ms later): once
                text = open(case).read()      # more, every picture 20 ms later
                with open(case, "w") as f:
                    f.write(text.replace("+3120 shot", "+4080 shot"))
                want, got = shots([o.oracle, case]), shots(play + [case])
            return case, want, got
        if o.update:
            with open(gold, "w") as f:
                for name, state, picture in shots([o.oracle, case]):
                    f.write(" ".join([name, *state, base64.b64encode(zlib.compress(picture, 9)).decode()]) + "\n")
        want = [(w[0], w[1:5], zlib.decompress(base64.b64decode(w[5]))) for w in map(str.split, open(gold))]
        got = shots(play + [case])
        text = open(case).read()
        if " raw 63 " not in text and not differ(want, got):
            with tempfile.NamedTemporaryFile("w", suffix=".case") as f:
                f.write(with_font(text))
                f.flush()
                got = shots(play + [f.name])
        return case, want, got
    failed = total = 0
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        for case, want, got in pool.map(both, cases):
            name, diffs = os.path.splitext(os.path.basename(case))[0], differ(want, got)
            wrong = [f"{shot}: {what}" for shot, what in diffs]
            for (shot, _, wp), (_, _, gp) in zip(want, got):
                if o.show_all or o.show and any(d[0] == shot and d[1].endswith("pixels") for d in diffs):
                    print(f"---- {name} {shot}", *drawn(wp, gp), sep="\n")
            total += len(want)
            if wrong or not o.fuzz:
                print(f"{'FAIL' if wrong else 'ok  '} {name}: {len(want)} pictures{', ' + case if o.fuzz else ''}")
            for w in wrong[:8] if o.fuzz else wrong:
                print("     " + w)
            failed += bool(wrong)
            if o.fuzz and not wrong:
                os.unlink(case)
    if o.fuzz:
        print(f"{o.fuzz} random runs, {total} pictures, {failed} failed")
    sys.exit(failed > 0)


if __name__ == "__main__":
    main()
