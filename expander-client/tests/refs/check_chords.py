#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Several notes of one track at once, as loud as upstream's (../../services/common/svc.h Together, Gain): the services'
instances, added up as the runtime adds a voice group's, against the same notes in upstream's own core (chord_oracle.cpp;
README.md, "Chords").

    check_chords.py --oracle <sidecar-firmware>/core/build/chord_oracle [--build ../../services/build]
                    [--target host|aarch64] [--qemu qemu-aarch64-static] [-v]

What is compared is the level over every 25 ms, in dB: the sums are made in blocks of 14 frames here and of 12 there.
"""
import argparse
import array
import math
import subprocess
import sys
import tempfile
import wave
from pathlib import Path

import sampled_cases

HERE = Path(__file__).resolve().parent
ap = argparse.ArgumentParser()
ap.add_argument("--oracle", required=True)
ap.add_argument("--build", default=str(HERE / "../../services/build"))
ap.add_argument("--target", default="aarch64", choices=("host", "aarch64"))
ap.add_argument("--qemu", default="qemu-aarch64-static")
ap.add_argument("-v", action="store_true")
opt = ap.parse_args()
VOICE_GAIN = 0.35
START = 14280      # past the 200 ms JUNO waits for LIBRARY's patch list; a block's start here and upstream (84 frames)
WIN = 1200
DETUNE, SIDE, POOL, OUT_ST = 17, 18, 19, 16
MACHINES = {  # service, voice byte, its knobs, NOTE GAIN's parameter, a sequencer's note and a keyboard's
    "PLAITS": ("plaits", 0x00, [45, 64, 64, 64, 64, 64, 64, 100, 64, 64, 0, 0, 0, 120, 0, 100], None, None, None),
    "PLAITS, loud": ("plaits", 0x00, [60, 100, 100, 100, 127, 100, 64, 127, 64, 64, 0, 0, 0, 127, 0, 127], None, None, None),
    "DAISYSP": ("daisy", 0x10, [0, 64, 64, 64, 0, 64, 64, 127, 64, 64, 0, 0, 0, 120, 0, 127], None, None, None),
    "JUNO": ("juno", 0x08, [0, 64, 64, 64, 64, 64, 64, 127, 64, 64, 64, 64, 64, 64, 64, 64], None, None, None),
    "6-OP FM": ("fm", 0x48, [3, 64, 64, 64, 64, 64, 100, 127, 64, 64, 0, 0, 0, 0, 0, 0], 17, 8192, 9830),
    "WAVETABLE": ("wavetable", 0x28, [1, 0, 0, 0, 0, 0, 100, 0, 5, 100, 120, 64, 0, 0, 0, 0], 18, 9830, 9830),
    "GRANULAR": ("granular", 0x38, [11.875, 30, 0, 64, 100, 0, 0, 0, 20, 40, 0, 0, 0, 0, 0, 0], 18, 9830, 9830),
}
failed = 0
# JUNO and 6-OP FM: LIBRARY has no presets for them (services/common/preset_list.h)
NO_LIST = {s: f"msg 0 {(s[0].upper() + 'L').encode().hex()}{bytes([1, 0, 0, 0, 0, 0, 0]).hex()}" for s in ("juno", "fm")}


def run(cmd):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"{cmd[0]}: {r.stderr.strip()[-600:]}")


def read(path, k):
    a = array.array("f", Path(path).read_bytes())
    return [x * k for x in a[0::2]], [x * k for x in a[1::2]]


def upstream(voice, knobs, notes, frames, stereo=False, poly=(8, 1, 0, 0)):
    with tempfile.TemporaryDirectory() as d:
        case, out = Path(d, "case"), Path(d, "out")
        lines = [f"frames {frames}", f"voice {voice} {' '.join(str(int(v * 128)) for v in knobs)}", *(["stereo"] if stereo else []),
                 f"poly {' '.join(map(str, poly))}"]
        for f, kind, _, note, vel in notes:
            lines.append(f"{kind} {f} {note} {vel}".strip())
        case.write_text("\n".join(lines) + "\n")
        run([opt.oracle, case, out])
        return read(out, 1.0)


def port(service, knobs, lines, frames, n, stereo=False):
    with tempfile.TemporaryDirectory() as d:
        case, out = Path(d, "case"), Path(d, "out")
        head = [f"frames {frames}", f"instances {n}"]
        for i in range(n):
            head += [f"@{i} param 0 {k} {int(v * 128)}" for k, v in enumerate(knobs)]
            head.append(f"@{i} param 0 {OUT_ST} {16383 if stereo else 0}")
            if service in NO_LIST:
                head.append(f"@{i} {NO_LIST[service]}")
            if service == "juno":   # 0.5.3 took a first report for a choice of its PAT; here the mod says it was one
                head.append(f"@{i} msg 0 4a48{knobs[0]:02x}")
        case.write_text("\n".join(head + lines) + "\n")
        b = f"{opt.build}/{opt.target}"
        run(([opt.qemu] if opt.target == "aarch64" else []) + [f"{b}/run_service", f"{b}/{service}.exb", case, out])
        return read(out, VOICE_GAIN)


def port_notes(m, notes, unison=1, pool=True, places=((0.0, 0.0),)):
    """PLAY's messages (services/play/voice.cpp) for upstream's notes: the lane is named in each"""
    _, _, _, gain, seq, live = MACHINES[m]
    out = []
    for f, kind, lane, note, vel in notes:
        for k in range(unison):
            i = lane * unison + k
            if kind == "off":
                out.append(f"@{i} release {f} {note}")
                continue
            if gain is not None:
                out.append(f"@{i} param {f} {gain} {16383 if kind == 'trig' else seq if kind == 'on' else live}")
            else:
                c, p = places[k]
                out += [f"@{i} param {f} {DETUNE} {min(16383, 8192 + round(c * 81.92))}",
                        f"@{i} param {f} {SIDE} {min(16383, 8192 + round(p * 8192))}", f"@{i} param {f} {POOL} {16383 if pool else 0}"]
            out.append(f"@{i} trig {f} {note} {vel}")
    return out


def levels(x):
    return [10 * math.log10(sum(v * v for v in x[a:a + WIN]) / WIN + 1e-12) for a in range(START, len(x) - WIN + 1, WIN)]


def compare(what, up, here, tol=0.15, floor=-60.0):
    global failed
    worst, show = 0.0, []
    for u, h in zip(up, here):
        for a, b in zip(levels(u), levels(h)):
            show.append(f"{b - a:+.2f}")
            if max(a, b) > floor:
                worst = max(worst, abs(a - b))
    loud = max(levels(up[0]))
    ok = worst <= tol and loud > -50
    failed += not ok
    print(f"{'ok  ' if ok else 'FAIL'} {what}: within {worst:.3f} dB of upstream ({loud:.1f} dBFS at the loudest)")
    if opt.v or not ok:
        print("     " + " ".join(show[:40]))


def both(what, m, notes, frames=None, **kw):
    service, voice, knobs, *_ = MACHINES[m]
    frames = frames or START + 48000
    unison, spread, detune, stereo = kw.get("unison", 1), kw.get("spread", 0), kw.get("detune", 0), kw.get("stereo", False)
    lanes = max(l for _, _, l, _, _ in notes) + 1
    places = [(0.0, 0.0)] if unison == 1 else [((2.0 * k / (unison - 1) - 1) * detune * 50 / 127, (2.0 * k / (unison - 1) - 1) * spread / 127) for k in range(unison)]
    up = upstream(voice, knobs, notes, frames, stereo, (8, unison, detune, spread))
    here = port(service, knobs, port_notes(m, notes, unison, lanes * unison > 1, places), frames, lanes * unison, stereo)
    compare(f"{m}, {what}", up, here)


CHORD = (48, 55, 60, 64, 67, 71)
for m in MACHINES:
    both("one note", m, [(START, "on", 0, 60, 100), (START + 24024, "off", 0, 60, "")])
    for n in (2, 3, 6):
        both(f"{n} notes", m, [(START, "on", i, CHORD[i], 100) for i in range(n)] + [(START + 24024, "off", i, CHORD[i], "") for i in range(n)])
    both("notes one after the other, each over the last one's tail", m,
         [x for i in range(4) for x in ((START + 8400 * i, "on", i, CHORD[i], 100), (START + 8400 * i + 6300, "off", i, CHORD[i], ""))])
    if MACHINES[m][3] is None:
        both("UNISON 4 spread over OUT PRE", m, [(START, "on", 0, 60, 100), (START + 24024, "off", 0, 60, "")], unison=4, detune=20, spread=127, stereo=True)
        both("UNISON 2, 3 notes", m, [(START, "on", i, CHORD[i], 100) for i in range(3)], unison=2, detune=10)
    else:
        both("a trig of the Rytm's", m, [(START, "trig", 0, 60, 100)])
        both("a keyboard's 3 notes", m, [(START, "key", i, CHORD[i], 100) for i in range(3)])


# MULTISAMPLE, which needs an instrument (upstream reads it from a card): against upstream's rule for its lone notes
def msamp(notes, gain, peak):
    with tempfile.TemporaryDirectory() as d:
        wav = Path(d, "sine.wav")
        with wave.open(str(wav), "wb") as w:
            w.setparams((1, 2, 48000, 0, "NONE", ""))
            w.writeframes(array.array("h", (int(peak * 32767 * math.sin(2 * math.pi * k / 200)) for k in range(96000))).tobytes())
        told = sampled_cases.instrument(1, [(1, 96000, sampled_cases.UNSET, sampled_cases.UNSET)], [sampled_cases.region(0)])
        lines = [f"pool 1 {wav}"]
        for i, note in enumerate(notes):
            lines += [f"@{i} {x}" for x in told] + [f"@{i} param 0 17 {gain}", f"@{i} trig {START} {note} 127"]
        return port("msamp", [1, 127, 100, 0, 64, 64, 64, 64, 64, 64, 0, 0, 0, 0, 0, 0], lines, START + 24000, len(notes))[0]


def rule(what, ok):
    global failed
    failed += not ok
    print(f"{'ok  ' if ok else 'FAIL'} MULTISAMPLE, {what}")


AT = START + 12000    # the turning down has settled
full, soft = msamp([60], 16383, 0.5), msamp([60], 9830, 0.5)
rule("sounds", max(full[AT:]) > 0.05)
rule("a sequenced note is at 0.6 of a trig's", all(abs(a * 9830 / 16384 - b) < 1e-4 for a, b in zip(full[AT:], soft[AT:])))
lone = [msamp([n], 9830, 0.5)[AT:] for n in CHORD[:3]]
rule("3 notes are their sum at 1 / sqrt(3)",
     all(abs(sum(x) / math.sqrt(3) - y) < 1e-4 for *x, y in zip(*lone, msamp(CHORD[:3], 9830, 0.5)[AT:])))
loud = max(map(abs, msamp(CHORD, 16383, 0.95)))
rule(f"6 loud notes stay under the limiter's ceiling ({loud / VOICE_GAIN:.3f} of 0.98)", 0.8 < loud / VOICE_GAIN <= 0.981)
sys.exit(f"{failed} failed" if failed else 0)
