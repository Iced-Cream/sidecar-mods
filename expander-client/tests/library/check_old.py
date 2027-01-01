#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The Library's import of 0.5.3's pool files against upstream's own reader of them, on random and damaged projects: the
same rows, the same lists refused, the same samples of the instruments, the same rows seen playing.

    check_old.py --upstream SIDECAR_FIRMWARE [--seed 1] [--projects 3000]
"""
import argparse
import random
import struct
import subprocess
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
SERVICES = HERE.parent.parent / "services"
FORMATS = ["samplepool", "wtpool", "instpool", "poolused"]
SPECIAL = [[f"input {n}" for n in "IN MAIN BD SD RS-CP BT LT MT-HT CH-OH CY-CB".split()] + ["builtin PAD", "builtin BELLS"],
           [f"builtin {n}" for n in "BASIC PWM VOCAL ORGAN FM SYNC".split()], []]
JUNK = ["\0", "\t", " ", "\n", "\r", "\r\n", "#", "-", "\x01", "é", "0", "A000 input IN\n", " m - 0 /a.wav\n", "x" * 400, "/" * 33000]


def path(r, ends):
    deep = "".join(r.choice(["Samples/", "Kits & more/", "é/", "a/"]) for _ in range(r.choice([0, 1, 2, 2, 12])))
    return "/" + deep + "k" * r.choice([1, 5, 8, 30, 60 if r.random() < .1 else 6]) + str(r.randrange(50)) + r.choice(ends)


def ref(r, ends):
    sha = "-" if r.random() < .2 else r.randbytes(32).hex()
    return f"{sha.upper() if r.random() < .05 else sha} {r.choice([0, r.randrange(10**7), 10**18])} {path(r, ends)}"


def tail(r, frames):
    if r.random() < .1:
        return ""
    t = "\t" + r.choice(["", "KICK", "a name", "n" * 39, "é"])
    return t + f"\t{r.randrange(2**32)} {r.randrange(3)} {r.choice([44100, 48000, 0])}" if frames and r.random() < .8 else t


def rows(r):
    n = r.choice([0, 1, 5, 40, 40, 300, 1016])
    return [f"{'ABCDEFGH'[c >> 7]}{c & 127:03}" for c in sorted(r.sample([c for c in range(1024) if c & 127], n))]


def pool(r, i):
    out = []
    for row in rows(r) if i < 2 else rows(r)[:60]:
        if SPECIAL[i] and r.random() < .1:
            out.append(f"{row} {r.choice(SPECIAL[i])}")
        elif i < 2:
            out.append(f"{row} sample {ref(r, ['.wav', '.WAV', '.aif', '.aiff'])}{tail(r, True)}")
        else:
            out.append(f"{row} instrument {ref(r, ['.sfz', '.SFZ', '.elmulti'])}{tail(r, False)}")
            out += [f" m {ref(r, ['.wav', '.flac'])}" for _ in range(r.choice([0, 1, 4, 30, 512 if r.random() < .1 else 9, 520 if r.random() < .1 else 2]))]
    return out


def seen(r):
    out = [f"{t} {row} {r.choice([0, 1, 3, 70000, 2**32 - 1])}" for t in ("smp", "wt", "inst") for row in rows(r)[:200]]
    return out + r.choice([[], ["ram smp *"], ["ram inst A001", "ram wt B002"], ["ram inst *", "ram smp H127"], ["ram inst"], ["ram drum A001"], ["ram wt A200"], ["ram wt A001 x"]])


def text(r, i):
    body = pool(r, i) if i < 3 else seen(r)
    if r.random() < .1:
        body.insert(r.randrange(len(body) + 1), r.choice(["", "# a remark", "#"]))
    ver = r.choice(["1"] * 30 + ["2", "2 min=1", "3 min=2", "1 min=1", "0", "1 min=0", "x", "1 ", "65536", "1 max=1"])
    end = "\r\n" if r.random() < .1 else "\n"
    t = end.join([f"#sidecar {FORMATS[i]} {ver}", *body]) + (end if r.random() < .95 else "")
    if r.random() < .15:
        k, n = r.randrange(len(t) + 1), r.choice([0, 0, 1, 5, 60, 10**6])
        t = t[:k] + (r.choice(JUNK) if r.random() < .7 else "") + t[k + n:]
    raw = t.encode()
    if r.random() < .05 and len(raw) < 32768:                     # as long as what is read at a time
        raw += b"#" + b"x" * 300 + b"\n" if len(raw) < 32000 and r.random() < .1 else b""
        while len(raw) < 32768:
            raw += b"#" * min(301, 32767 - len(raw)) + b"\n"
    return raw


def main():
    a = argparse.ArgumentParser(description=__doc__)
    a.add_argument("--upstream", type=Path, required=True)
    a.add_argument("--seed", type=int, default=1)
    a.add_argument("--projects", type=int, default=3000)
    a = a.parse_args()
    r = random.Random(a.seed)
    core = a.upstream / "core"
    with tempfile.TemporaryDirectory() as tmp:
        exe, file = Path(tmp) / "twin", Path(tmp) / "texts"
        with file.open("wb") as f:
            for _ in range(a.projects):
                for i in range(4):
                    t = text(r, i)
                    f.write(struct.pack("<I", len(t)) + t)
        subprocess.run(["g++", "-std=gnu++17", "-O1", "-g", "-w", "-fsanitize=address,undefined", "-DCORE_MSAMP=1", "-Dsniprintf=snprintf",
                        "-include", "stdio.h", f"-I{core}", f"-I{core}/host", "-ffunction-sections", "-fno-sanitize=vptr", "-Wl,--gc-sections", f"-I{SERVICES}/common", f"-I{SERVICES}/build/rt/blob", "-o", exe,
                        HERE / "old_twin.cpp", SERVICES / "library/pools.cpp", SERVICES / "library/old_lists.cpp",
                        core / "lib/pools_fmt.cpp", core / "lib/ref.cpp", core / "lib/sha256.cpp", core / "fmt/fmt.cpp"], check=True)
        out = subprocess.run([exe, file], capture_output=True, text=True, errors="replace")
        if out.returncode or out.stderr:
            raise SystemExit(out.stdout[-3000:] + out.stderr[:3000])
    files, n, refused, sets = out.stdout.split()
    print(f"PASS {files} projects, {n} rows, {refused} lists refused, {sets} instruments' samples: the same")


if __name__ == "__main__":
    main()
