#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Stand-in EXB files with the render services' names and items.toml beside them, for the cross compile check
(make cross): pack.py reads only an EXB's header, so the check needs no AArch64 build of the services."""
import struct
import sys
from pathlib import Path

NAMES = [("plaits.exb", "PLAITS"), ("juno.exb", "JUNO"), ("daisy.exb", "DAISYSP"), ("fm.exb", "6-OP FM"),
         ("md.exb", "MD"), ("wavetable.exb", "WAVETABLE"),
         ("dsps.exb", "DSP SAMPLE"), ("sampler.exb", "SAMPLER"),
         ("granular.exb", "GRANULAR"), ("livein.exb", "LIVE IN"), ("chop.exb", "CHOP"), ("msamp.exb", "MULTISAMPLE"),
         ("sendfx.exb", "SEND FX"), ("trackout.exb", "TRACK OUT"), ("play.exb", "PLAY"),
         ("library.exb", "LIBRARY"), ("recorder.exb", "RECORDER"),
         ("modulation.exb", "MODULATION"), ("display.exb", "DISPLAY"),
         ("insert.exb", "INSERT"), ("sendfxins.exb", "SEND FX INS"),
         ("master.exb", "MASTER"), ("masterfx.exb", "MASTER FX"),
         ("insertamp.exb", "INSERT AMP"), ("masteramp.exb", "MASTER AMP"),
         ("insertbus.exb", "INSERT BUS")]

out = Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)
toml = ['table = "sc_items"']
for f, name in NAMES:
    head = b"EXB1" + bytes(6) + struct.pack("<H", 1) + name.encode().ljust(16, b"\0")
    (out / f).write_bytes(head + bytes(64))
    toml += ["[[item]]", f'file = "{f}"']
for n in ["U1", "U2", "U3", "U4", "U5", "UFX1", "UFX2", "UFX3", "UFX4"]:
    toml += ["[[item]]", f'hash = "{"0" * 64}"', f'label = "{n}"', "version = 1"]
(out / "sidecar-web.zip").write_bytes(b"PK" + bytes(64))
toml += ["[[item]]", 'file = "sidecar-web.zip"', 'kind = "web"', 'label = "SIDECAR PAGE"', "version = 1"]
(out / "items.toml").write_text("\n".join(toml) + "\n")
