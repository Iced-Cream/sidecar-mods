#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The Library's JUNO and 6-OP FM presets against upstream 0.5.3's own, on random cards: the index of /JUNO and /DX7, the
lists of a 0.5.3 project (damaged ones, and those of before 0.4.0 with no voices in them), and random edits. After every
line: the same answer, the same JSON, the same bytes for every PAT. README.md says how the twin is built.

    check_presets.py --twin <sidecar-firmware>/core/build/preset_twin [--seed 1] [--cards 200]
"""
import argparse
import concurrent.futures
import hashlib
import json
import os
import random
import subprocess
import tempfile
from pathlib import Path

WORDS = ["Bass", "bass", "PAD 1", "brass & co", "é-piano", "x" * 40, "Zed", "a", "A11", "kéys", "0815", "Lead.v2", "FACTORY", "it's"]
ROOT = len("/tmp/twin12345678")                                      # a card's folder, before its own paths
ODD = ["\t", "\r", "", "\0", "é", "zz", "\n", "\n\n", " ", "0" * 400]


def dump(r):
    kind = r.choice([0x30, 0x30, 0x30, 0x31])
    return bytes([0xF0, 0x41, kind, r.randrange(16), r.randrange(128), *(r.randrange(128) for _ in range(18)), 0xF7])


def juno_file(r):
    n = r.choice([0, 1, 1, 1, 2, 5, 128, 170 if r.random() < .3 else 3])
    out = bytearray(b"".join(dump(r) for _ in range(n)))
    if r.random() < .2:                                            # something else between, or a piece missing
        at = r.randrange(len(out) + 1)
        out[at:at + r.choice([0, 0, 3])] = r.choice([b"\xF0\x43\x00\x01\xF7", b"\xFE", b"\x12\x13", b"\xF7", b"\xF0"])
    if r.random() < .02:                                           # more than is read
        out = bytearray(bytes(r.choice([65500, 65536, 66020]))) + out
    return bytes(out)


def bank(r):
    v = bytearray(r.randrange(128) for _ in range(4096))
    for k in range(32):
        name = r.choice(["E.PIANO 1 ", "BASS    1 ", "a \x01\x7f b   ", "          ", "SYN-LEAD 5"])
        v[128 * k + 118:128 * k + 128] = name.encode()
    return bytes(v)


def bank_file(r, v):
    if r.random() < .3:
        return v
    head = bytes([0xF0, 0x43, r.randrange(16) if r.random() < .95 else 0x20, 0x09, 0x20, r.choice([0] * 20 + [1])])
    out = head + v + bytes([0, 0xF7])
    return out[:-1] if r.random() < .05 else out


def fill(r, folder, banks, depth=0):
    """A folder of /JUNO, or of /DX7 when banks is a list: every bank put there is added to it."""
    folder.mkdir(parents=True, exist_ok=True)
    for _ in range(r.choice([0, 1, 3, 8, 40 if r.random() < .1 else 2])):
        name = r.choice(WORDS) + r.choice(["", " " + str(r.randrange(100))])
        kind = r.random()
        if len(str(folder / name).encode()) - ROOT > 105:          # (the port leaves out a path over 120 characters, "/shared" with it)
            continue
        if kind < .25 and depth < 10:
            if not (folder / name).exists():
                fill(r, folder / name, banks, depth + 1)
        elif kind < .33:
            (folder / f"{name}.txt").write_bytes(b"no preset")
        elif kind < .37:
            (folder / f".{name}.syx").write_bytes(dump(r))
        else:
            f = folder / (name + r.choice([".syx", ".syx", ".SYX"]))
            if banks is None:
                f.write_bytes(juno_file(r))
            else:
                v = bank(r)
                whole = bank_file(r, v)
                f.write_bytes(whole)
                if len(whole) == 4096 or (len(whole) == 4104 and not whole[2] & 0xF0 and not whole[5]):
                    banks.append(v)


def damaged(r, text):
    if r.random() < .3:
        k = r.randrange(len(text) + 1)
        text = text[:k] + r.choice(ODD) + text[k + r.choice([0, 0, 1, 40]):]
    return text


def old_juno(r):
    rows = []
    for _ in range(r.choice([0, 1, 5, 60, 126, 127, 130])):
        b = bytes(r.randrange(128) for _ in range(18)).hex()
        rows.append("" if r.random() < .15 else (b.upper() if r.random() < .1 else b) + ("\t" + r.choice(WORDS) if r.random() < .97 else ""))
    return damaged(r, r.choice(["\n", "\n", "\n", "\r\n"]).join(rows) + r.choice(["\n", "\n", ""]))


def old_fm(r, banks, seen):
    """seen: upstream finds every bank of the card for a row without its voice (its first index ends at 128 folders and
    banks, and at paths of 111 characters; the port finds the others too)."""
    rows, old = [], seen and r.random() < .4                       # before 0.4.0: no voices in it
    known = banks + [bytes(4096)]                                  # the last is on no card
    for _ in range(r.choice([0, 1, 5, 60, 126, 127, 130])):
        v, k = r.choice(known), r.choice([r.randrange(32)] * 30 + [32])
        row = f"{hashlib.md5(v).hexdigest()}\t{k}\t{r.choice(WORDS)[:14]}"
        if not old and (r.random() < .95 or not seen):
            row += "\t" + v[128 * (k % 32):128 * (k % 32) + 128].hex()
        rows.append("" if r.random() < .15 else row)
    text = "\n".join(rows) + r.choice(["\n", ""])
    return damaged(r, text) if seen else text


def lines(r):
    out = ["lists", *(f"get k={k}&f={f}&n=200" for k in ("juno", "fm") for f in range(-1, 12))]
    slot = lambda: r.choice([0, 1, r.randrange(8), r.randrange(127), 95, 96, 126, 127, 128])
    for _ in range(r.choice([10, 30])):
        k = r.choice(["juno", "fm"])
        folder = r.choice([0, 1, 2, 3, 4, 5, r.randrange(30)])
        row = r.choice([0, 1, 2, r.randrange(33), r.randrange(128)])
        out.append(r.choice([
            lambda: f"cmd {k}=del:{slot()}",
            lambda: f"cmd {k}=ren:{slot()}:{r.choice(WORDS)}",
            lambda: f"cmd {k}=swap:{slot()}:{slot()}",
            lambda: f"cmd {k}=save:{r.randrange(8)}" + r.choice(["", "", ":", ":mine é", ":" + "y" * 30]),
            lambda: f"cmd preset={k}:add:2:{folder}:{row}",
            lambda: f"cmd preset={k}:add:2:{folder}:{row}",
            lambda: f"cmd preset={k}:add:2:{folder}:{row}:{slot()}",
            lambda: f"cmd preset={k}:set:2:{folder}:{row}:{slot()}",
            lambda: "cmd " + r.choice([f"{k}=", f"{k}=x", f"{k}=del:", f"{k}=del:3x", f"{k}=ren:1", f"{k}=ren:1:", f"{k}=swap:1", f"{k}=swap:2:2",
                                       "preset=", "preset=no:add", f"preset={k}:put", f"preset={k}:add:1:0:0", f"preset={k}:add:2:0", f"preset={k}:set:2:0:0"]),
            lambda: f"voice {r.randrange(8)} {r.choice(['juno', 'fm', '-'])} {r.randrange(128)} " + " ".join(str(r.randrange(128)) for _ in range(6)),
            lambda: f"get k={r.choice([k, 'x'])}&f={r.choice([-3, folder, 5000])}&o={r.choice([0, 5, 120, 900])}&n={r.choice([0, 7, 50, 999])}",
            lambda: "get " + r.choice(["", "k=fm", "f=x&o=-4", "k=fmx"]),
            lambda: "lists"])())
    return out + ["lists", "get k=juno&n=200", "get k=fm&n=200"]


def shown(line, up, port):
    """Both answers as they are compared: what the port leaves out or says for more tracks is left out here."""
    if line == "lists":
        a, b = json.loads(up), json.loads(port)
        assert [v["v"] for v in b["voices"]] == list(range(12))
        plays = lambda d: [(v["m"], v["pat"]) if v["m"] in ("JUNO", "FM") else None for v in d["voices"][:8]]
        return [(d["project"], d["juno"], d["fm"], plays(d)) for d in (a, b)]
    if line.startswith("get"):                                     # (a tab in a name, from a damaged list: a space here)
        return json.loads(up.replace("\\u0009", " ")), json.loads(port)
    return up, port


def differs(a, b):
    if isinstance(a, dict) and isinstance(b, dict):
        return {k: differs(a.get(k), b.get(k)) for k in {*a, *b} if a.get(k) != b.get(k)}
    if isinstance(a, (list, tuple)) and isinstance(b, (list, tuple)) and len(a) == len(b):
        return [(i, differs(x, y)) for i, (x, y) in enumerate(zip(a, b)) if x != y][:3]
    return a, b


def one(twin, seed):
    r = random.Random(seed)
    with tempfile.TemporaryDirectory(prefix="twin", dir="/tmp") as tmp:
        card, banks = Path(tmp), []
        (card / "Samples").mkdir()                                 # (upstream takes no card without it)
        if r.random() < .95:
            fill(r, card / "JUNO", None)
        if r.random() < .95:
            fill(r, card / "DX7", banks)
        dx = [f"/{f.relative_to(card)}" for f in (card / "DX7").rglob("*")]
        seen = len(dx) < 128 and all(len(f.encode()) < 112 for f in dx)
        for kind, text in (("juno", old_juno), ("fm", lambda r: old_fm(r, banks, seen))):
            if r.random() < .6:
                (card / ".rytm" / kind).mkdir(parents=True)
                (card / ".rytm" / kind / "PRJ.txt").write_bytes(text(r).encode("utf-8"))
        script = lines(r)
        run = subprocess.run([twin, tmp], input="\n".join(script).encode() + b"\n", capture_output=True, timeout=120)
    out = run.stdout.decode("utf-8", "replace").split("\n")
    where = f"card {seed}"
    assert run.returncode == 0, (where, run.stdout[-300:], run.stderr[-3000:])
    at = 0

    def pats(what):
        nonlocal at
        assert out[at].startswith("pat ") and out[at] == out[at + 1], (where, what, "a PAT picks another preset", out[at:at + 2])
        at += 2
    pats("as it is opened")
    for ln in script:
        if not ln.startswith("voice"):
            a, b = shown(ln, out[at], out[at + 1])
            assert a == b, (where, ln, differs(a, b))
            at += 2
        pats(ln)
    assert out[at].startswith("rec 1 "), (where, "the records", out[at])
    return len(script), sum(map(int, out[at].split()[2:]))


def main():
    a = argparse.ArgumentParser(description=__doc__)
    a.add_argument("--twin", required=True)
    a.add_argument("--seed", type=int, default=1)
    a.add_argument("--cards", type=int, default=200)
    a = a.parse_args()
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        got = list(pool.map(lambda s: one(a.twin, s), range(a.seed * 100000, a.seed * 100000 + a.cards)))
    print(f"PASS {a.cards} cards, {sum(g[0] for g in got)} lines, {sum(g[1] for g in got)} rows in the end: the same")


if __name__ == "__main__":
    main()
