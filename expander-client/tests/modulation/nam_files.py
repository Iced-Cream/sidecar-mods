# SPDX-License-Identifier: GPL-3.0-or-later
"""Captures for the tests, made up here: small random weights, as upstream's own tests have them (core/tests/test_amp.cpp), in the
two kinds of file AMP reads, .namb and .nam."""
import json
import random
import struct
import zlib
from pathlib import Path

WEIGHTS = 1871


def weights(seed, n=WEIGHTS):
    r = random.Random(seed)
    w = [r.uniform(-0.35, 0.35) for _ in range(n - 1)] + [0.6]
    return list(struct.unpack(f"<{n}f", struct.pack(f"<{n}f", *w)))      # as floats


def namb(w, channels=3, rate=48000.0):
    b = bytearray(152 + 4 * len(w))
    struct.pack_into("<IHHIIII", b, 0, 0x4E414D42, 1, 0, len(b), 152, len(w), 72)
    struct.pack_into("<d", b, 36, rate)
    b[80] = 3
    struct.pack_into("<H", b, 82, 68)
    b[84:88] = 1, 0, 1, 0
    struct.pack_into("<6HBB", b, 88, 1, 1, 1, channels, channels, 16, 0, 23)
    struct.pack_into(f"<{len(w)}f", b, 152, *w)
    struct.pack_into("<I", b, 24, zlib.crc32(b[28:], zlib.crc32(b[:24])))
    return bytes(b)


def model(w, arch="WaveNet", channels=3, rate=48000, **config):
    layer = {"input_size": 1, "channels": channels, "kernel_sizes": [6, 15], "dilations": [1, 2, 4], "gated": False}
    return {"version": "0.5.4", "metadata": {"name": 'a "quoted" \\ name', "gain": None}, "architecture": arch,
            "config": {"layers": [layer], "head": None, "head_scale": 0.6, **config}, "sample_rate": rate, "weights": w}


def slim(*models):
    return {"version": "0.7.0", "architecture": "SlimmableContainer", "weights": [], "sample_rate": 48000.0, "metadata": {"name": "x"},
            "config": {"submodels": [{"max_value": 0.5, "model": m} for m in models]}}


def card(nam):
    """A folder with three captures, for the pages: their names show how MODL has them."""
    nam = Path(nam)
    nam.mkdir(parents=True, exist_ok=True)
    (nam / "Plexi Crunch.namb").write_bytes(namb(weights(1)))
    (nam / "a-clean_tone.nam").write_text(json.dumps(model(weights(2))))
    (nam / "Zed.namb").write_bytes(namb(weights(3)))
