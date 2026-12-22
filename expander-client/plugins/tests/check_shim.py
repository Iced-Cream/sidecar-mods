#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The shim's own tests: what the two reference plugins do not use, tried with upstream's test plugins (v2_test and
api3_test, unedited) and one of our own (t_side), each as an EXB service under the runtime's loader.

    check_shim.py [--arch aarch64|host] [--qemu qemu-aarch64-static]
"""
import argparse
import re
import subprocess
import sys
import tempfile
import wave
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
BUILD = HERE.parent / "build"
PLAY, STOP = 1, 0
ap = argparse.ArgumentParser()
ap.add_argument("--arch", default="aarch64", choices=("aarch64", "host"))
ap.add_argument("--qemu", default="qemu-aarch64-static")
a = ap.parse_args()
TMP = Path(tempfile.mkdtemp())
failed = 0


def run(plugin, case):
    """(frames x 2 floats, the sends as (type, a, b, bytes), the view lines)"""
    (TMP / "case.txt").write_text(case)
    cmd = ([a.qemu] if a.arch == "aarch64" else []) + [str(BUILD / a.arch / "run_service"), str(BUILD / a.arch / f"{plugin}.exb"),
                                                      str(TMP / "case.txt"), str(TMP / "out.f32")]
    r = subprocess.run(cmd, capture_output=True, text=True)
    assert r.returncode == 0, (plugin, r.returncode, r.stderr)
    sends = [(int(t), int(x), int(y), bytes.fromhex(d)) for t, x, y, d in
             re.findall(r"^send -?\d+ type (\d+) a (\d+) b (\d+) delay \d+:(.*)$", r.stderr, re.M)]
    return np.fromfile(TMP / "out.f32", "<f4").reshape(-1, 2), sends, [l.split("\t") for l in r.stdout.splitlines()]


def check(name, ok, *detail):
    global failed
    failed += not ok
    print(("ok    " if ok else "FAIL  ") + name, *([] if ok else detail))


def row(x):
    """a machine's float as the service gives it"""
    return np.trunc(np.asarray(x, np.float32) * np.float32(0.7) * np.float32(32767)) / 32768


def near(x, y, tol=2 / 32768):
    return bool(np.all(np.abs(np.asarray(x) - np.asarray(y)) <= tol))


def pitch(x, rate=48000):
    s = np.abs(np.fft.rfft(x * np.hanning(len(x)), 1 << 18))
    return np.argmax(s) * rate / (1 << 18)


def msg(at, off, data, total):
    return f"msg {at} {(b'RP' + off.to_bytes(2, 'little') + total.to_bytes(2, 'little') + data).hex()}\n"


# ---- Plugin API 2 (v2_test): silence before a trig, the pool, native presets, voice_enter and voice_leave
x, _, _ = run("v2_test", "frames 9600\ntrig 4800 69 127\n")
check("a machine is silent until its first trig", not x[:4800].any() and np.abs(x[4800:]).max() > 0.4)
check("a trig off the 12-frame grid plays at the next chunk", np.flatnonzero(run("v2_test", "frames 4800\ntrig 1201 69 127\n")[0][:, 0])[0] in (1212, 1213))

rng = np.random.default_rng(1)
pcm = rng.integers(-20000, 20000, (3000, 2)).astype("<i2")
for path, data, ch in ((TMP / "st.wav", pcm, 2), (TMP / "mono.wav", pcm[:, 0], 1)):
    with wave.open(str(path), "wb") as w:
        w.setnchannels(ch), w.setsampwidth(2), w.setframerate(48000), w.writeframes(data.tobytes())
# P5: row 1 of bank B is 1 + 16/128 on the knob; the box pool's slot is 127 + 1. P6 at 127: POOL. P2: the level
pool = f"pool 128 {TMP}/st.wav\npool 3 {TMP}/mono.wav\nframes 4800\nparam 0 1 16256\nparam 0 5 16256\n"
x, _, _ = run("v2_test", pool + f"param 0 4 {128 + 16}\ntrig 0 60 100\n")
check("pool: a stereo sample of bank B, one channel (L + R) / 2", near(x[:3000, 0], row(pcm.astype(float).sum(1) / 65536)) and not x[3000:].any())
x, _, _ = run("v2_test", pool + f"param 0 4 {3 * 128}\ntrig 0 60 100\n")
check("pool: a mono sample of bank A", near(x[:3000, 0], row(pcm[:, 0] / 32768)))
x, _, _ = run("v2_test", pool + f"param 0 4 {4 * 128}\ntrig 0 60 100\nreset 2400\n")
check("pool: an empty slot is silence; RESET leaves and enters again", not x.any())

plain = "frames 24000\ntrig 0 69 127\n"
preset = b"V2P 64 100 200"   # level 64, tone 100, +100 cents
x, _, _ = run("v2_test", plain)
y, sends, _ = run("v2_test", plain + msg(12000, 0, preset[:9], len(preset)) + msg(12000, 9, preset[9:], len(preset)))
check("preset: loaded in two pieces, the preset knobs and the result go to the control instance",
      sends == [(1, 1, 64 * 128, b""), (1, 2, 100 * 128, b""), (2, 0, 0, b"RP\0")], sends)
f0, f1 = pitch(y[2400:11000, 0]), pitch(y[13000:23000, 0])
check("preset: the voice plays it", abs(1200 * np.log2(f1 / f0) - 100) < 3 and near(np.abs(y[13000:, 0]).max() / np.abs(x[13000:, 0]).max(), 64 / 100, 0.01), f0, f1)
_, sends, _ = run("v2_test", plain + msg(12000, 0, b"nonsense", 8) + msg(12100, 5, b"late", 9))
check("preset: refused by the plugin, and pieces missing, are said", [s[3] for s in sends] == [b"RP\1", b"RP\2"], sends)

# ---- Plugin API 3 (api3_test: what the host gave it, as levels, one frame each; probe.c)
trig, st = "trig 0 60 100\n", "param 0 16 16383\n"
KEYS = ("ran", "bpm", "flags", "arena_ok", "shared_ok", "voice", "arena", "song", "n", "mono", "setups")


def probe(x, at=0):
    return dict(zip(KEYS, x[at:at + 11, 0] * 32768 / 32767 / 0.7))


p = probe(run("api3_test", "frames 1200\nblock 12\n" + trig)[0])
check("API 3's render is called for a dual table, 12 frames, a mono route", near([p["ran"], p["n"], p["mono"]], [0.5, 12 / 16, 0.5], 1e-3), p)
check("the arena: the wanted 256 KB, zeroed; the shared part written by setup()",
      near([p["arena_ok"], p["shared_ok"], p["arena"], p["voice"], p["setups"]], [0.5, 0.5, 262144 / 2**24, 1 / 16, 1 / 16], 1e-3), p)
check("the transport stopped: 120, not locked", near([p["bpm"], p["flags"], p["song"]], [0.12, 0, -0.5], 1e-3), p)
p = probe(run("api3_setupmo", "frames 1200\nblock 12\n" + trig)[0])
check("setup() is called again while it asks for more", near(p["setups"], 3 / 16, 1e-3), p)
x = run("api3_stereo", "frames 1200\nblock 12\n" + st + trig)[0]
check("stereo with OUT ST on: R is the plugin's own", near(x[:, 1], -x[:, 0]) and x.any())
x = run("api3_stereo", "frames 1200\nblock 12\n" + trig)[0]
check("stereo with OUT ST off: R = L", near(x[:, 1], x[:, 0]) and x.any())
# 100 beats a minute: a tick is 1200 frames. A start at 2400 (step 8), a mark at 9600 (step 9), a jump at 12000, a stop
x = run("api3_test", "frames 24000\nblock 12\n" + trig + f"clock 0 {STOP} 0 1000 0\nclock 2400 {PLAY} 1 1000 8\nclock 9600 {PLAY} 1 1000 9\n"
        f"clock 12000 {PLAY} 1 1000 40\nclock 18000 {STOP} 1 1000 0\n")[0]
flags = {f: round(probe(x, f)["flags"] * 64) for f in (0, 2388, 2400, 2412, 9600, 12000, 12012, 18000, 18012)}
check("transport flags: CLOCKED; START, JUMP and STOP once each",
      flags == {0: 2, 2388: 2, 2400: 15, 2412: 7, 9600: 7, 12000: 39, 12012: 7, 18000: 18, 18012: 2}, flags)
song = [round(probe(x, f)["song"] * 1000) for f in (2400, 3600, 9600, 12000, 13200)]
check("transport: the song's ticks from the last mark, 100 bpm", song == [48, 49, 54, 240, 241] and near(probe(x, 3600)["bpm"], 0.1, 1e-3), song)

# an effect (api3_test's fx): outputs as floats, blocks of at most 16 cut at an event, the edges once
x = run("api3_fx", "frames 4000\nblock 40\nparam 400 0 0\nparam 410 1 128\n" + f"clock 800 {PLAY} 1 1200 0\n")[0]
check("an effect renders without a trig, in blocks of up to 16", near(x[[0, 2, 16, 18, 32, 34], 0], [0.5, 0.25, 0.5, 0.25, 0.5, 8 / 64]), x[:40, 0])
check("an effect's block is cut where a value changes", near(x[[400, 402, 410, 412], 0], [0.5, 10 / 64, 0.5, 16 / 64]), x[400:420, 0])
check("an effect sees a start once", near(x[[801, 817], 0], [1 / 16, 0]) and near(x[761, 0], 0), x[800:820, 0])

# ---- a side input and a plugin's own view (t_side)
side = rng.uniform(-1, 1, (4800, 2)).astype("<f4")
side.tofile(TMP / "side.f32")
x, _, views = run("t_side", f"frames 4800\nin {TMP}/side.f32\n" + st + "param 0 0 8128\ntrig 1201 60 127\nrelease 3000 60\nview 3\nview 4\nview 0x1000\n")
check("the side input, from the trig's own frame to the release's", near(x[1201:3000], row(side[1201:3000] * 0.5)) and not x[:1201].any() and not x[3000:].any())
check("view(): the plugin's own", views[0] == ["view 0x3 0", "OK"] and views[1] == ["view 0x4 -1"], views)
check("view 0x1000: the plugin's names", views[2][1:5] == ["~T SIDE", "SIDE", "t.side", "1.2.3"], views[2])
_, _, views = run("mdk_md", "frames 12\nview 0x1001\nview 0x1200\nview 0x1300\nview 0x1311\nview 0x3101\nview 0x3200\nview 0x131E\nview 0x3300\n")
check("views: labels that follow a list, whose names follow another", views[0][1:3] == ["1", "none"]
      and views[1][1:] == ["10", "9", "1 2 3 4 5 6 7 8", "8 9 13"] and views[2][1:3] == ["PTCH Pitch", "DEC  Decay"] and len(views[2]) == 9
      and views[3][3:5] == ["RAMP Ramp", "RDEC Ramp Decay"] and views[4][1:] == ["HH"]
      and views[5][1:] == ["BD", "SD", "XT", "CP", "RS", "CB", "CH", "OH"] and views[6] == ["view 0x131e -1"] and views[7] == ["view 0x3300 -1"], views)
_, _, views = run("mdk_pi", "frames 12\nview 0x1200\nview 0x3000\n")
check("views: labels that follow a list", views[0][1:3] == ["9", "0"] and views[1][1:3] == ["BD", "SD"], views)
_, _, views = run("mist", "frames 12\nview 0x1000\nview 0x110B\nview 0x2B00\nview 0x2B01\nview 0x2000\n")
check("views: a page's title, a knob's label, a list's names", views[0][7] == "MIST MORE" and views[1][1:] == ["BANK", "3", "2", "12"]
      and views[2][1:] == ["SINE", "TRISTK", "ORGAN", "TRISAW", "BURST", "FORMANT", "DIGI", "WAVES"]
      and views[3][1:] == ["FM 1", "FM 2", "FM 3", "FM 4"] and views[4] == ["view 0x2000 -1"], views)

print(f"{failed} failed" if failed else "all passed")
sys.exit(1 if failed else 0)
