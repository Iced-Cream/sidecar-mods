#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The reference check of the effect render services (port plan WP4.1): INSERT, SEND FX and MASTER, run by run_service
under qemu-user, against upstream 0.5.3's own renders of the same case.

    check_fx.py --refs DIR [--more DIR] [--qemu qemu-aarch64-static] [--build ../../services/build] [--block 12]
                [--jobs N] [--only TEXT] SERVICE...
    check_fx.py --write-cases DIR          the cases of --more as files, for the tool that renders their references

--refs holds the WP0.1 renders (insert/, send/, master/); --more the renders WP4.1 added for what those leave out (AMP, the
sidechain, stereo, changes under way, the return's chain): <service>/<case>.wav and inputs/*.f32. README.md says how each
was made. A case matches when every sample is equal; anything else fails with the first differing frame and the largest
difference, unless TOLERANCE names it.
"""
import argparse
import array
import concurrent.futures as cf
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import fx_cases  # noqa: E402

# reference name, or its folder: (largest absolute difference, why)
TOLERANCE = {"path": (1e-5, "the Pi's path rounds to int32 on the way in and out"),
             "insert/amp_left_and_back": (58, "of 32768, in the 5 ms fade out only: upstream takes the capture away during it")}


def read_wav(path):
    """(samples, channels, True: float32) of a WAV's first data chunk."""
    b = Path(path).read_bytes()
    at, fmt = 12, None
    while at + 8 <= len(b):
        name, n = b[at:at + 4], struct.unpack_from("<I", b, at + 4)[0]
        if name == b"fmt ":
            fmt = struct.unpack_from("<HHIIHH", b, at + 8)
        elif name == b"data":
            a = array.array("f" if fmt[0] == 3 else "h")
            a.frombytes(b[at + 8:at + 8 + n])
            return a, fmt[1], fmt[0] == 3
        at += 8 + n + (n & 1)
    raise SystemExit(f"{path}: no data chunk")


def floats(path):
    a = array.array("f")
    a.frombytes(Path(path).read_bytes())
    return a


# upstream's int16 rows: its float truncated toward zero, and render_voices' kVoiceGain (0.35 in Q15, rounded) after the chain
KVOICE_Q = int(0.35 * 32768.0 + 0.5)


def row16(x, gain):
    v = int(x * 32768.0)
    return (v * KVOICE_Q + 16384) >> 15 if gain else v


def signal(a, src):
    """An input's samples: fx_cases.Case."""
    where, name = src.split(":", 1)
    if where == "more":
        return floats(Path(a.more) / "inputs" / f"{name}.f32")
    name, ch = name.rsplit(":", 1)
    x, n, _ = read_wav(Path(a.refs) / f"{name}.wav")
    return x[int(ch)::n]


def run(a, c, tmp):
    """Renders case c; returns a line and whether it passed."""
    d = Path(tmp) / f"{c.service}-{c.name.replace('/', '_')}"
    d.mkdir()
    lines = [f"frames {c.frames}", f"block {a.block}"]
    for port, src in c.inputs.items():
        (d / f"in{port}.f32").write_bytes(signal(a, src).tobytes())
        lines.append(f"in {port} {d / f'in{port}.f32'}")
    (d / "case.txt").write_text("\n".join(lines + c.lines) + "\n")
    build = Path(a.build) / "aarch64"
    r = subprocess.run([a.qemu, str(build / "run_service"), str(build / f"{c.service}.exb"), str(d / "case.txt"), str(d / "o")],
                       capture_output=True, text=True)
    if r.returncode:
        return f"FAIL {c.name}: run_service {r.returncode}: {r.stderr.strip()}", False
    out = floats(d / "o")
    ref, ch, isfloat = read_wav(Path(a.more if c.more else a.refs) / f"{c.ref}.wav")
    if c.rows and isfloat:            # an int16 row in a float file
        ref, isfloat = array.array("h", (int(x * 32768.0) for x in ref)), False
    n = min(len(ref) // ch - c.ref_late, c.frames - c.late) - c.skip
    got = array.array(ref.typecode, bytes(ref.itemsize * n * ch))
    for k, port in enumerate(c.outs):
        first = c.late + c.skip
        col = out[first * c.nout + port::c.nout][:n]
        got[k::ch] = col if isfloat else array.array("h", (row16(x, c.gain) for x in col))
    first = c.ref_late + c.skip
    ref = ref[first * ch:(first + n) * ch]
    where = f"{c.service}, {n} frames" + (f" from {c.skip}" if c.skip else "")
    if max(map(abs, ref)) == 0:
        return f"FAIL {c.name}: the reference is silent", False
    if got == ref:
        return f"PASS {c.name} ({where}, bit exact)", True
    diffs = [(i, abs(g - e)) for i, (g, e) in enumerate(zip(got, ref)) if g != e]
    worst = max(d for _, d in diffs)
    tol = TOLERANCE.get(c.name) or TOLERANCE.get(c.name.split("/")[0])
    if tol and worst <= tol[0]:
        return f"PASS {c.name} ({where}, within {tol[0]:g}: {len(diffs)} differ, worst {worst:.2g}; {tol[1]})", True
    return f"FAIL {c.name} ({where}): {len(diffs)} of {len(ref)} samples differ, first at frame {c.skip + diffs[0][0] // ch}, worst {worst:.3g}", False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--refs")
    ap.add_argument("--more")
    ap.add_argument("--qemu", default="qemu-aarch64-static")
    ap.add_argument("--build", default=str(HERE.parent.parent / "services" / "build"))
    ap.add_argument("--block", type=int, default=12)
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--only", default="")
    ap.add_argument("--write-cases")
    ap.add_argument("services", nargs="*")
    a = ap.parse_args()
    if a.write_cases:
        return fx_cases.write(Path(a.write_cases))
    cs = [c for s in a.services for c in fx_cases.cases(s) if a.only in c.name]
    with tempfile.TemporaryDirectory() as tmp, cf.ThreadPoolExecutor(a.jobs) as ex:
        res = list(ex.map(lambda c: run(a, c, tmp), cs))
    for line, _ in res:
        print(line)
    good = sum(ok for _, ok in res)
    print(f"{good} of {len(res)} match")
    return 0 if good == len(res) and res else 1


if __name__ == "__main__":
    sys.exit(main())
