#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The sizes table of the machine render services (port plan WP1.1): each EXB's file size, its code and data
image, and the memory its header asks for (inst_bytes, inst_want, shared_bytes, shared_want).

    sizes.py [--build ../../services/build] [--arch aarch64] SERVICE...

Reads the EXB header as expander-runtime's tools/exbpack.py writes it (HEADER below is its format).
"""
import argparse
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
HEADER = "<IHHBBH16s10I2I4H2I3IIHH2IHH"   # expander-runtime tools/exbpack.py


def fields(data):
    h = struct.unpack_from(HEADER, data)
    # magic, size, ver, kind, has_data, version, name, image, bss, entry, init, ninit, reloc_off, nreloc, import_off,
    # nimport, data_off, inst_bytes, shared_bytes, in, out, nparams, queue, port_off, param_off, inst_want, shared_want...
    return {"name": h[6].rstrip(b"\0").decode(), "image": h[7], "bss": h[8], "inst_bytes": h[17], "shared_bytes": h[18],
            "inst_want": h[25], "shared_want": h[26]}


def kb(n):
    return f"{n / 1024:.0f} KB" if n < 1 << 20 else f"{n / (1 << 20):.1f} MB"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", default=str(HERE.parent.parent / "services" / "build"))
    ap.add_argument("--arch", default="aarch64")
    ap.add_argument("services", nargs="*", default=["plaits", "juno", "daisy", "fm", "md", "wavetable", "dsps", "sampler",
                    "livein", "granular", "chop", "msamp", "insert", "insertamp", "insertbus", "sendfx", "sendfxins", "master", "masteramp", "masterfx", "trackout"])
    a = ap.parse_args()
    print("| service | EXB file | image + bss | instance (least) | instance (wanted) | shared part |")
    print("|---|---|---|---|---|---|")
    for s in a.services:
        p = Path(a.build) / a.arch / f"{s}.exb"
        d = p.read_bytes()
        f = fields(d)
        want = f["inst_want"] or f["inst_bytes"]
        sh = f["shared_want"] or f["shared_bytes"]
        print(f"| {f['name']} | {kb(len(d))} | {kb(f['image'] + f['bss'])} | {kb(f['inst_bytes'])} | {kb(want)} | "
              f"{kb(sh) if sh else '-'} |")
    return 0


if __name__ == "__main__":
    sys.exit(main())
