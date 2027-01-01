#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""JUNO's knob sync and the LFOs: while the own sliders of a patch picked by hand play, a knob the box turns ends that, and a
knob an LFO or MORPH moves does not (upstream goes by mod::base_of; here by a PARAM event's value before modulation).
    check_juno_sync.py --build ../../services/build [--qemu qemu-aarch64-static]"""
import argparse
import subprocess
import tempfile
from pathlib import Path

ap = argparse.ArgumentParser()
ap.add_argument("--build", type=Path, required=True)
ap.add_argument("--qemu", default="qemu-aarch64-static")
a = ap.parse_args()
PICK = "frames 12000\nmsg 0 4a4c01000000000000\nparam 0 0 2560\nmsg 0 4a4814\ntrig 0 48 100\n"           # no list of the project's; PAT 20: its own sliders play


def render(*lines):
    with tempfile.TemporaryDirectory() as d:
        case, out = Path(d) / "case", Path(d) / "out"
        case.write_text(PICK + "".join(x + "\n" for x in lines))
        subprocess.run([a.qemu, a.build / "aarch64/run_service", a.build / "aarch64/juno.exb", case, out], check=True,
                       stderr=subprocess.DEVNULL)
        return out.read_bytes()


still, turned, lfo = render(), render("param 4000 1 1000"), render("param 4000 1 1000 8192")
assert any(still) and turned != still, "a turned knob plays"
assert lfo == still, "an LFO's move is taken for a turned knob"
print("PASS juno: an LFO on a knob is no turn of it")
