#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The Library's .sfz and .elmulti reader against upstream's own, on random files: the same samples, regions and counts,
however few characters it reads a call.

    check_sfz.py --upstream SIDECAR_FIRMWARE [--seed 1] [--files 3000]
"""
import argparse
import random
import struct
import subprocess
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
PORT = HERE.parent.parent / "upstream" / "core"
OPCODES = """sample default_path note_offset octave_offset sidecar_load lokey hikey key pitch_keycenter lovel hivel tune transpose
pitch_keytrack volume amplitude pan width position amp_veltrack offset end loop_mode loopmode loop_start loopstart loop_end loopend
trigger seq_length seq_position lorand hirand ampeg_attack ampeg_hold ampeg_decay ampeg_sustain ampeg_release cutoff lfo01_freq
""".split()
HEADERS = "control global master group region region region region region curve effect midi nonsense".split()
WORDS = "a.wav b.wav Kick\\ 1.wav ../x/y.wav /Samples/z.WAV sub\\dir\\c.wav A.WAV ../../../up.wav".split() + ["with space.wav", "é.wav"]


def value(r, op):
    if op in ("sample", "default_path"):
        return r.choice(WORDS) if op == "sample" or r.random() < .3 else r.choice(["sub/", "../", "", "/Samples/"])
    if op in ("loop_mode", "loopmode"):
        return r.choice("no_loop one_shot loop_continuous loop_sustain what".split())
    if op == "trigger":
        return r.choice("attack release first legato".split())
    if op == "sidecar_load":
        return r.choice("ram stream auto x".split())
    if r.random() < .3 and op in ("lokey", "hikey", "key", "pitch_keycenter"):
        return r.choice("cCdDefgGab") + r.choice(["", "#", "b"]) + str(r.randrange(-1, 10))
    return r.choice([str(r.randrange(128)), str(r.randrange(-200, 100000)), f"{r.uniform(-5, 120):.3f}", "-1", "", "$X", "1e2", "zz"])


def comment(r):
    text = "".join(r.choice("ab <>=/*\t") for _ in range(r.choice([0, 3, 30]))) if r.random() < .98 else "x " * r.randrange(3000)
    if len(text) > 30:   # (a line longer than 4096 characters is the one thing read otherwise: a path there ends)
        return f"\n/*{text}*/\n"
    return f"//{text}\n" if r.random() < .5 else f"/*{text}" + r.choice(["*/", "*/", "*/", "*/ ", "\n*/", ""] if r.random() < .1 else ["*/"])


def sfz(r):
    out = []
    for _ in range(r.choice([0, 3, 30, 300])):
        p = r.random()
        if p < .25:
            out.append(f"<{r.choice(HEADERS)}>")
        elif p < .9:
            op = r.choice(OPCODES) if r.random() < .7 else "sample"
            out.append(f"{op}={value(r, op)}")
        elif p < .94:
            out.append(comment(r))
        elif p < .97:
            out.append(f"\n#define $X{r.choice(['', 'Y'])} {r.randrange(200)}\n")
        else:
            out.append(r.choice(["#include \"a.sfz\"\n", "junk", "=", "<", ">", "<region", "sample=", "\0" if r.random() < .05 else "$"]))
        out.append(r.choice([" ", "\n", "\r\n", "\t", "\n\n", ""] if r.random() < .3 else [" ", "\n"]))
    return "".join(out)


def many(r):   # more regions and samples than there is room for
    return "".join(f"<region> sample=s{r.randrange(600)}.wav key={r.randrange(128)}\n" for _ in range(1100))


def elmulti(r):
    out = ["version = 0\nname = 'x'\n"]
    for _ in range(r.choice([1, 5, 40])):
        out.append(f"\n[[key-zones]]\npitch = {r.randrange(-2, 130)}\n")
        if r.random() < .5:
            out.append(f"key-center = {r.uniform(0, 127):.2f}\n")
        for _ in range(r.choice([1, 1, 3])):
            out.append(f"\n[[key-zones.velocity-layers]]\nvelocity = {r.uniform(0, 1):.4f}\n")
            if r.random() < .3:
                out.append(f"strategy = '{r.choice(['fwd', 'rr', 'random'])}'\n")
            for _ in range(r.choice([1, 1, 2, 4])):
                out.append(f"\n[[key-zones.velocity-layers.sample-slots]]\nsample = {r.choice(chr(39) + chr(34))}{r.choice(WORDS)}'\n")
                for k in ("trim-start", "trim-end", "loop-start", "loop-end", "loop-crossfade"):
                    if r.random() < .4:
                        out.append(f"{k} = {r.randrange(100000)}\n")
                if r.random() < .3:
                    out.append(r.choice(["loop-mode = 'forward'\n", "loop-mode = 'off'\n", "# word\n", "junk\n", "tune = 1.5\n"]))
    return "".join(out)


def damaged(r, t):
    k, n = r.randrange(len(t) + 1), r.randrange(40)
    return r.choice([t[:k], t[:k] + t[k + n:], t[:k] + r.choice(["[", "<", "*/", "'", "\n"]) + t[k:]])


def main():
    a = argparse.ArgumentParser(description=__doc__)
    a.add_argument("--upstream", type=Path, required=True)
    a.add_argument("--seed", type=int, default=1)
    a.add_argument("--files", type=int, default=3000)
    a = a.parse_args()
    r, texts = random.Random(a.seed), []
    for k in range(a.files):
        t = many(r) if k % 100 == 99 else elmulti(r) if r.random() < .35 else sfz(r)
        texts.append((damaged(r, t) if r.random() < .3 else t).encode())
    with tempfile.TemporaryDirectory() as tmp:
        file = Path(tmp) / "texts"
        file.write_bytes(b"".join(struct.pack("<I", len(t)) + t for t in texts))
        got = []
        for name, core, flags in ("upstream", a.upstream / "core", ["-DUPSTREAM"]), ("port", PORT, []):
            exe = Path(tmp) / name
            subprocess.run(["g++", "-std=gnu++17", "-O1", "-g", "-fsanitize=address,undefined", "-DCORE_MSAMP=1", "-Dsniprintf=snprintf", "-include", "stdio.h", f"-I{core}", f"-I{PORT.parent.parent}/services/shim", *flags,
                            "-o", exe, HERE / "sfz_twin.cpp", core / "msamp/sfz.cpp", core / "msamp/elmulti.cpp"], check=True)
            out = subprocess.run([exe, file], capture_output=True, text=True, errors="replace")
            if out.returncode or out.stderr:
                raise SystemExit(f"{name}: {out.stderr[:3000]}")
            got.append(out.stdout.split("\n"))
    for n, (x, y) in enumerate(zip(*got)):
        if x != y:
            k = int(next(ln for ln in reversed(got[0][:n + 1]) if ln[:1].isdigit()).split()[0])
            Path("/tmp/sfz_differs.txt").write_bytes(texts[k])
            raise SystemExit(f"file {k} (/tmp/sfz_differs.txt):\n  upstream {x}\n  port     {y}")
    assert len(got[0]) == len(got[1])
    good = [ln.split() for ln in got[0] if ln[:1].isdigit()]
    print(f"PASS {len(texts)} files, {sum(g[1] == '1' for g in good)} with regions, {sum(int(g[2]) for g in good)} regions, "
          f"{sum(int(g[3]) for g in good)} samples: the same")


if __name__ == "__main__":
    main()
