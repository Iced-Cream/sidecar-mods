#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""What GRANULAR, CHOP and MULTISAMPLE do with their messages and their memory, where no reference render says it (port
plan WP1.1): a sample, a map or an instrument that comes late or never, one that is changed, LAZY, an audition, a
RESAMPLE'd slice, what the voice sends, the least memory.

    check_messages.py [--qemu qemu-aarch64-static] [--build ../../services/build] [--block 14]
"""
import argparse
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import sampled_cases as sc  # noqa: E402
from check_refs import sample_rows  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("--qemu", default="qemu-aarch64-static")
ap.add_argument("--build", default=str(HERE.parent.parent / "services" / "build"))
ap.add_argument("--block", type=int, default=14)
A = ap.parse_args()
ARCH = Path(A.build) / "aarch64"
bad = []


def run(service, lines, frames=24000):
    """The left output as int16 steps, and the bytes sent to the control instance. The lines' events go in frame order."""
    lines = sorted(lines, key=lambda ln: int(ln.split()[1]) if ln.split()[0] in ("msg", "param", "trig", "release") else -1)
    with tempfile.TemporaryDirectory() as tmp:
        case, raw = Path(tmp) / "case.txt", Path(tmp) / "out.f32"
        case.write_text("\n".join([f"frames {frames}", f"block {A.block}"] + lines) + "\n")
        r = subprocess.run([A.qemu, str(ARCH / "run_service"), str(ARCH / f"{service}.exb"), str(case), str(raw)],
                           capture_output=True, text=True)
        if r.returncode:
            raise SystemExit(f"{service}: {r.stderr}")
        f = struct.unpack(f"<{frames * 2}f", raw.read_bytes())
    return [round(v * 32768) for v in f[::2]], [bytes.fromhex(x.replace(" ", "")) for x in re.findall(r"^send .*?:(.*)$", r.stderr, re.M)]


def check(name, ok):
    print(("PASS " if ok else "FAIL ") + name)
    if not ok:
        bad.append(name)


def first(y):
    return next((i for i, v in enumerate(y) if v), None)


POOL = [x for x in sample_rows() if x.startswith("pool")]          # row 1 (mono) is slot 3, row 2 (stereo) slot 4
TOLD = [x for x in sample_rows() if x.startswith("msg")]


# (a message counts from the start of the block it comes in, hence A.block in the bounds)
def told(at, k=0):
    return [TOLD[k].replace("msg 0", f"msg {at}")]


# ---- GRANULAR
pad = [sc.row_h(11), 30, 20, 64, 64, 0, 0, 0, 20, 40, 0, 0]
card = [1] + pad[1:]


def gran(p, *more, **kw):
    return run("granular", list(more) + sc.report(0, p) + sc.report(0, p, 60), **kw)


ref, _ = gran(pad)
y, sent = gran(card, *POOL, *told(3000))
check("GRANULAR: a trig waits for its sample", first(y) is not None and 2900 < first(y) < 4000)
check("GRANULAR: it asks LIBRARY for the row, and says the slot it plays", b"SW\x01\x00" in sent and b"SP\x03\x00" in sent)
y, _ = gran(card, *POOL, *told(12100))
check("GRANULAR: 250 ms at most", first(y) is None)
kind = "msg 0 " + (b"GK" + sc.u14(1) + bytes([11])).hex()
check("GRANULAR: a row said to be PAD plays PAD", gran(card, kind)[0] == ref)
y, _ = gran(pad, "msg 0 " + (b"GK" + sc.u14(7 * 127 + 11) + bytes([13])).hex())
check("GRANULAR: an empty row is silent", first(y) is None)
check("GRANULAR: the least memory plays PAD the same", gran(pad, "least")[0] == ref)
y, _ = gran([sc.row_h(1)] + pad[1:], "least")
check("GRANULAR: the least memory leaves a live row silent", first(y) is None)

# ---- CHOP
mono = POOL + told(0) + told(0, 1)
par = [1, 1, 64, 0, 0, 0, 0, 100] + [0] * 8


def slices(n, frames=48000, **f):
    d = dict(pitch=0, fine=0, gain=0, rev=0, atk=0, dec=0, loop=0, choke=0, nudge=0, stut=1, stut_len=25, stut_dec=20, tape=0,
             tape_ms=300, nbr=0, alt=-1, poly=0, gate=0)
    d.update(f)
    return [[frames * k // n, frames * (k + 1) // n, *d.values()] for k in range(n)]


def chop(lines, trigs=((0, 60),), **kw):
    ev = [ln for f, note in trigs for ln in sc.report(f, par, note)]
    return run("chop", lines + sc.report(0, par) + ev, **kw)


grid, sent = chop(mono + sc.no_map(1))
ASKS = b"CR\x01\x00"
check("CHOP: a row without a map plays GRID 16 at once", first(grid) is not None and first(grid) < 60)
y, sent = chop(mono)
check("CHOP: ... after 200 ms without an answer, asked for every 50 ms", first(y) is not None and 9500 < first(y) < 9800 and
      sent[:9].count(ASKS + bytes(4)) >= 1 and 9 <= sent.count(ASKS + bytes(4)) <= 11)
y, sent = chop(mono + sc.no_map(1, at=2400))
check("CHOP: ... a trig waits for the answer, which ends the asking", first(y) is not None and 2400 - A.block < first(y) < 2460 and
      sent.count(ASKS + bytes(4)) == 1)
last = max(i for i, v in enumerate(grid) if v)
check("CHOP: ... its slice is a sixteenth of the sample", 2900 <= last <= 3100)
y, sent = chop(mono + sc.chop_map(slices(4), 1, 48000))
check("CHOP: a map sent is the one it plays, and it says that it has it", 11900 < max(i for i, v in enumerate(y) if v) < 12100 and
      ASKS + b"\1\0\0\0" in sent and ASKS + bytes(4) not in sent)
y, _ = chop(mono + sc.no_map(1) + sc.chop_map(slices(4), 1, 48000, at=6000), ((0, 60), (9000, 60)))
check("CHOP: a map changed counts from the next hit", y[:9000] == grid[:9000] and 20900 < max(i for i, v in enumerate(y) if v) < 21100)
y, sent = chop(mono + sc.chop_map(slices(4), 1, 48000) + ["msg 6000 " + b"CX\0\0".hex()] + sc.no_map(1, at=6600), ((0, 60), (9000, 60)))
check("CHOP: a map taken back is asked for again and played no more", 11900 < max(i for i, v in enumerate(y) if v) < 12100 and
      ASKS + bytes(4) in sent)
y, _ = chop(POOL + sc.no_map(1) + told(2400) + told(2400, 1))
check("CHOP: a trig waits for its sample", first(y) is not None and 2400 - A.block < first(y) < 2430)
y, _ = chop(POOL + sc.no_map(1) + told(12100))
check("CHOP: 250 ms at most", first(y) is None)
alt, _ = chop(mono + sc.chop_map(slices(4, alt=0), 1, 48000, alts=[(4, 48000)]))
own, _ = run("chop", mono + sc.chop_map([[0, 48000] + slices(1)[0][2:]] * 2, 2, 48000) + sc.report(0, [2] + par[1:]) +
             sc.report(0, [2] + par[1:], 60))
check("CHOP: a RESAMPLE'd slice plays its own sample, whole", first(alt) is not None and alt == own)
lazy = f"msg 0 {b'CL'.hex()}01"
y, sent = run("chop", mono + sc.no_map(1) + sc.report(0, par) + ["msg 1200 434c01"] + sc.report(7200, par, 60) + ["msg 9600 434c02", "msg 12000 434c00"])
taps = [struct.unpack("<I", m[2:])[0] for m in sent if m[:2] == b"CT"]
check("CHOP: LAZY plays the sample, a trig is a tap with the frames played", len(taps) == 2 and 2300 < taps[1] - taps[0] < 2500 and 5974 <= taps[0] <= 6026 + A.block and
      first(y) is not None and first(y) > 1200 - A.block)
check("CHOP: ... and 0 ends it", all(v == 0 for v in y[12000 + 96 + 36:]))
y, _ = run("chop", mono + sc.no_map(1) + sc.report(0, par) + ["msg 1200 43410240", "release 2400 60"])
check("CHOP: an audition plays its slice to the end", first(y) is not None and first(y) > 1200 - A.block and
      4100 - A.block < max(i for i, v in enumerate(y) if v) < 4250)

# ---- MULTISAMPLE
mp = [1, 127, 100, 0, 64, 64, 64, 64, 64, 64, 0, 0, 0, 0, 0, 0]
one = [sc.region(0, loop_mode=1)]
smp = [(3, 48000, sc.UNSET, sc.UNSET)]


def multi(lines, trigs=(0,), **kw):
    return run("msamp", POOL + lines + sc.report(0, mp) + [ln for f in trigs for ln in sc.report(f, mp, 60)], **kw)


heard = ["msg 100 4d41010002"]                                    # LIBRARY's answer, 'M' 'A'
ref, sent = multi(sc.instrument(1, smp, one) + heard)
check("MULTISAMPLE: it says its row and that the instrument is here", sent == [b"MW\x01\x00\x01"] and first(ref) is not None)
y, sent = multi(sc.instrument(1, smp, one))
check("MULTISAMPLE: ... every 50 ms until it is answered", y == ref and set(sent) == {b"MW\x01\x00\x01"} and 9 <= len(sent) <= 11)
y, sent = multi(sc.instrument(1, smp, one, at=3000))
check("MULTISAMPLE: a trig waits for its instrument", first(y) is not None and 3000 - A.block < first(y) < 3030 and b"MW\x01\x00\x00" in sent)
y, _ = multi(sc.instrument(1, smp, one, at=12100))
check("MULTISAMPLE: 250 ms at most", first(y) is None)
y, _ = multi(sc.instrument(1, [(0x3FFF, 0, sc.UNSET, sc.UNSET)], one))
check("MULTISAMPLE: a missing sample is silent", first(y) is None)
y, _ = multi(sc.instrument(1, smp, one) + ["msg 6000 4d580100"], (0, 9000))
check("MULTISAMPLE: an instrument taken back plays no new trig", y == ref)
part = [ln for ln in sc.instrument(1, smp, one) if not ln.startswith("msg 0 4d53")]
y, sent = multi(part + heard)
check("MULTISAMPLE: one that comes without its samples is not played, and asked for again", first(y) is None and
      b"MW\x01\x00\x00" in sent)
y, sent = multi(sc.instrument(1, smp, one) + heard + ["msg 6000 534e"], (0, 9000))
check("MULTISAMPLE: a new LIBRARY's word makes it forget its instruments and ask", y == ref and sent[0][4:] == b"\x01" and
      set(sent[1:]) == {b"MW\x01\x00\x00"})
others = [ln for row in range(2, 8) for ln in sc.instrument(row, smp, one)]
check("MULTISAMPLE: the instrument it has stays when others come", multi(sc.instrument(1, smp, one) + others)[0] == ref)
check("MULTISAMPLE: the least memory plays the same", multi(["least"] + sc.instrument(1, smp, one))[0] == ref)
many = [sc.region(0, lokey=0, hikey=1, loop_mode=1)] * 1023 + one
check("MULTISAMPLE: 1024 regions", multi(sc.instrument(1, smp, many))[0] == ref)
cut = [ln for ln in sc.instrument(1, smp, one) if "4d45" not in ln[:12]]
check("MULTISAMPLE: half an instrument does not play", first(multi(cut)[0]) is None)

print(f"{len(bad)} failed" if bad else "all pass")
sys.exit(1 if bad else 0)
