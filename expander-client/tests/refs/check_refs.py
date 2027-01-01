#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The reference check of the machine render services (port plan WP1.1): each service, run by run_service under
qemu-user, against upstream 0.5.3's own renders of the same case.

    check_refs.py --refs DIR [--qemu qemu-aarch64-static] [--build ../../services/build] [--block 14] SERVICE...

The references are taken after upstream's kVoiceGain, so the service's rows get the same gain before the compare.
DIR holds the renders as upstream's render tool writes them (core/tests/demo/render_refs.cpp of the WP0.1 patch,
run with REFS_RESEED=1: each case starts the noise generators from their first state, as a fresh instance does;
README.md says why). The cases below are that tool's, case for case: the same reports as events, the same note-offs,
the same lengths. A render matches when every sample is equal (bit exact), or, where a case is listed in TOLERANCE,
within the stated bound; anything else fails with the first differing frame and the largest difference.
"""
import argparse
import math
import struct
import subprocess
import sys
import tempfile
import wave
from pathlib import Path

import sampled_cases

HERE = Path(__file__).resolve().parent


def zone_value(z, n):
    """A value in eng_zone(., n) == z (render_refs.cpp's zone_value)."""
    def eng_zone(p):
        v = int(p)
        v = 0 if v < 0 else 127 if v > 127 else v
        zz = (v * n) >> 7
        return n - 1 if zz >= n else zz
    for v in range(128):
        if eng_zone(v) == z and eng_zone(v + 0.99) == z and (v >= 127 or eng_zone(v - 0.5) == z or v == 0):
            return v
    return 0


def value14(p):
    """A report's P (0..127.99, two bytes) as the parameter value: the integer part * 128 + the 7-bit fraction."""
    i = int(p)
    return i * 128 + (int((p - i) * 128) & 0x7F)


def report(frame, p, note=None, vel=100):
    """A 0x04 (note given) or 0x03 report: P1..P16 as PARAM events, then the TRIG."""
    p = list(p) + [64] * (16 - len(p))
    lines = [f"param {frame} {k} {value14(x)}" for k, x in enumerate(p)]
    if note is not None:
        lines.append(f"trig {frame} {note} {vel}")
    return lines


def fixtures():
    """The two samples render_refs puts on its card (sec_samples): mono.wav, 48 kHz, and stereo.wav, 44.1 kHz, 16-bit,
    1 s each, the same formulas (C's lround: half away from zero). Written once into a temporary folder; returns
    their paths (SMP rows 1 and 2, as the reference project's pool lists them)."""
    global _FIX
    if _FIX:
        return _FIX
    d = Path(tempfile.mkdtemp(prefix="refs-samples-"))
    n = 48000

    def lround(x):
        return int(math.floor(x + 0.5)) if x >= 0 else -int(math.floor(-x + 0.5))

    def wav(path, ch, rate, f):
        data = b"".join(struct.pack("<" + "h" * ch, *[f(i, c) for c in range(ch)]) for i in range(n))
        head = (b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " +
                struct.pack("<IHHIIHH", 16, 1, ch, rate, rate * ch * 2, ch * 2, 16) + b"data" + struct.pack("<I", len(data)))
        path.write_bytes(head + data)

    wav(d / "mono.wav", 1, 48000, lambda i, c: lround(24000.0 * math.exp(-3.0 * i / n) * math.sin(2 * math.pi * 220.0 * i / 48000.0) +
                                                    (6000 if i < 64 else 0)))
    wav(d / "stereo.wav", 2, 44100, lambda i, c: lround(20000.0 * math.exp(-2.0 * i / n) *
                                                     math.sin(2 * math.pi * (330.0 if c else 440.0) * i / 44100.0)))
    _FIX = (d / "mono.wav", d / "stereo.wav")
    return _FIX


_FIX = None


def sample_rows():
    """The two samples in the pool stand-in, and what LIBRARY (services/library) tells a voice of them: SMP row 1 (mono)
    is pool slot 3, row 2 (stereo) slot 4."""
    out = []
    for row, slot, path in zip((1, 2), (3, 4), fixtures()):
        with wave.open(str(path), "rb") as w:
            frames = w.getnframes()
        u14 = lambda v: [v & 127, v >> 7 & 127]
        told = bytes([*b"SS", *u14(row), *u14(slot), *(frames >> (7 * i) & 127 for i in range(5))])
        out += [f"pool {slot} {path}", f"msg 0 {told.hex()}"]
    return out


# render_refs' DSP SAMPLE / SAMPLER cases (kS): name, SMP slot, note, PRE (a stereo pair), P1..P16
SCASES = [
    ("one_mix0", 60, False, [0, 64, 64, 64, 0, 64, 64, 100, 64, 64, 1, 0, 0, 120, 0, 100]),
    ("one_mix64_modal", 60, False, [0, 64, 64, 64, 64, 64, 64, 100, 64, 64, 1, 0, 0, 120, 0, 100]),
    ("one_mix100_string", 60, False, [64, 120, 30, 90, 100, 64, 70, 110, 64, 64, 1, 0, 0, 120, 0, 100]),
    ("one_mix64_reson", 67, False, [127, 40, 100, 20, 64, 64, 64, 100, 64, 64, 1, 0, 0, 120, 0, 100]),
    ("lop_mix30", 60, False, [0, 64, 64, 64, 30, 64, 64, 100, 64, 64, 1, 0, 0, 12, 1, 100]),
    ("loop_mix64", 60, False, [0, 64, 64, 64, 64, 64, 64, 100, 64, 64, 1, 25, 10, 30, 0, 100]),
    ("end_before_sta", 60, False, [0, 64, 64, 64, 0, 64, 64, 100, 64, 64, 1, 0, 90, 30, 0, 100]),
    ("slice", 60, False, [0, 64, 64, 64, 0, 64, 64, 100, 64, 64, 1, 40, 0, 120, 3, 100]),
    ("tun_fin", 60, False, [0, 64, 64, 64, 20, 64, 64, 100, 76, 80, 1, 0, 0, 120, 0, 100]),
    ("st_trk_mix64", 60, False, [0, 64, 64, 64, 64, 64, 64, 100, 64, 64, 2, 0, 0, 120, 0, 100]),
    ("st_pre_mix0", 60, True, [0, 64, 64, 64, 0, 64, 64, 100, 64, 64, 2, 0, 0, 120, 0, 100]),
    ("mono_pre_mix80", 60, True, [64, 90, 70, 50, 80, 64, 64, 100, 64, 64, 1, 0, 0, 120, 0, 100]),
]


MID = [64, 64, 64, 64, 64, 64, 64, 100, 64, 64, 64, 64, 64, 64, 64, 100]
PLAITS_MODELS = [0, 1, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 18, 19, 20]


def no_list(service):
    """LIBRARY's answer that the project has no presets of its own for JUNO or 6-OP FM (services/common/preset_list.h): a
    voice waits for it before its first note, for 200 ms where no LIBRARY is."""
    return [f"msg 0 {(service[0].upper() + 'L').encode().hex()}{bytes([1, 0, 0, 0, 0, 0, 0]).hex()}"]


def cases(service, refs):
    """(reference name, frames, case lines, channels compared) for each of render_refs' cases of this machine."""
    out = []
    if service in sampled_cases.SERVICES:   # GRANULAR, CHOP, MULTISAMPLE, LIVE IN
        return sampled_cases.cases(service, refs)
    if service == "plaits":
        for z in range(17):
            p = list(MID)
            p[0] = zone_value(z, 17)
            out.append((f"machines/plaits_m{z:02d}_{PLAITS_MODELS[z]}", 36000, report(0, p, 48) + ["release 24000 48"], 1))
    if service == "juno":   # PAT, the knobs on their own (64), LEN 127 until the note-off. 0.5.3 took a first report for a
        for pat in range(0, 128, 8):   # choice of its PAT, so the patch's own six played: here the mod says it was one ('J' 'H')
            out.append((f"machines/juno_pat{pat:03d}", 36000, no_list(service) + [f"msg 0 4a48{pat:02x}"] + report(0, [pat, 64, 64, 64, 64, 64, 64, 127], 60) + ["release 24000 60"], 1))
    if service == "daisy":   # ENG in 3 zones, INP 0; no note-off
        for z in range(3):
            p = list(MID)
            p[0], p[4] = zone_value(z, 3), 0
            out.append((f"machines/daisy_m{z}", 36000, report(0, p, 57), 1))
    if service == "fm":   # PAT TIM MOR DEC LPG TUN LEV LEN, the rest 64 (CHD 64 reads as OFF: the mono note)
        for pat in (0, 1, 2, 3, 4, 8, 16, 31):
            out.append((f"machines/fm6_pat{pat:03d}", 36000, no_list(service) + report(0, [pat, 64, 64, 64, 64, 64, 100, 127], 60) + ["release 24000 60"], 1))
    if service == "md":   # every set: P9 ENGINE, P10 TYPE in its zones, P11 LEV 100, the rest 64; MD's layout (LAYOUT on)
        types = ["BD", "SD", "XT", "CP", "RS", "CB", "HH", "CY", "BD", "SD", "MT", "ML", "MA", "RS", "RC", "CC", "HH",
                 "BD", "SD", "XT", "CP", "RS", "CB", "CH", "OH", "CY", "MA", "CL", "XC", "B2"]
        for s in range(30):
            e = 0 if s < 8 else 1 if s < 17 else 2
            t0, nt = (0, 8) if e == 0 else (8, 9) if e == 1 else (17, 13)
            p = [64] * 16
            p[8], p[9], p[10] = zone_value(e, 3), zone_value(s - t0, nt), 100
            name = f"md_set{s:02d}_{['FM', 'PI', 'TRX'][e]}_{types[s]}"
            out.append((f"machines/{name}", 36000, ["param 0 17 16383"] + report(0, p, 60), 1))
    if service in ("dsps", "sampler"):   # from the sample RAM (the port plays every sample so, decided 2026-12-17)
        for name, note, pre, p in SCASES:
            lines = sample_rows() + (["param 0 16 16383"] if pre else []) + report(0, p, note)
            out.append((f"machines/{service}_ram_{name}", 24000, lines, 2 if pre else 1))
    if service == "wavetable":   # the built-ins A001..A006 at four POS, a held note, its note-off at 24000
        for tbl, name in enumerate(["basic", "pwm", "vocal", "organ", "fm", "sync"], 1):
            for pos in (0, 40, 84, 127):
                p = [tbl, pos, 0, 0, 30, 0, 100, 0, 5, 100, 120, 64, 0, 0, 0, 0]
                out.append((f"machines/wavetable_{name}_pos{pos:03d}", 36000, report(0, p, 48) + ["release 24000 48"], 1))
    return out


# The references are render_voices' rows after kVoiceGain (voices.h: 0.35 in Q15, rounded), which upstream applies
# after the voice's INSERT chain. The services stop before the chain (svc.h), so the check applies the same gain.
KVOICE_Q = int(0.35 * 32768.0 + 0.5)


def voice_gain(row):
    return (row * KVOICE_Q + 16384) >> 15


TOLERANCE = {}   # reference name: (max absolute difference in int16 steps, why)


def read_wav(path):
    with wave.open(str(path), "rb") as w:
        n, ch = w.getnframes(), w.getnchannels()
        data = w.readframes(n)
    return list(struct.unpack(f"<{n * ch}h", data)), ch


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--refs", required=True)
    ap.add_argument("--qemu", default="qemu-aarch64-static")
    ap.add_argument("--build", default=str(HERE.parent.parent / "services" / "build"))
    ap.add_argument("--block", type=int, default=14)
    ap.add_argument("services", nargs="+")
    a = ap.parse_args()
    runner = Path(a.build) / "aarch64" / "run_service"
    bad = total = 0
    with tempfile.TemporaryDirectory() as tmp:
        for svc in a.services:
            exb = Path(a.build) / "aarch64" / f"{svc}.exb"
            for name, frames, lines, chans in cases(svc, a.refs):
                total += 1
                case = Path(tmp) / "case.txt"
                case.write_text("\n".join([f"frames {frames}", f"block {a.block}"] + lines) + "\n")
                raw = Path(tmp) / "out.f32"
                r = subprocess.run([a.qemu, str(runner), str(exb), str(case), str(raw)], capture_output=True, text=True)
                if r.returncode:
                    print(f"FAIL {name}: run_service {r.returncode}: {r.stderr.strip()}")
                    bad += 1
                    continue
                f = struct.unpack(f"<{frames * 2}f", raw.read_bytes())
                ref, rch = read_wav(Path(a.refs) / f"{name}.wav")
                got = []
                for i in range(frames):
                    for c in range(rch):
                        got.append(voice_gain(int(round(f[2 * i + c] * 32768.0))))
                if len(got) != len(ref):
                    print(f"FAIL {name}: {len(got) // rch} frames, the reference has {len(ref) // rch}")
                    bad += 1
                    continue
                diffs = [(i, g - e) for i, (g, e) in enumerate(zip(got, ref)) if g != e]
                if not diffs:
                    print(f"PASS {name} (bit exact, {frames} frames)")
                    continue
                worst = max(abs(d) for _, d in diffs)
                tol = TOLERANCE.get(name)
                if tol and worst <= tol[0]:
                    print(f"PASS {name} (within {tol[0]}: {len(diffs)} samples differ, worst {worst}; {tol[1]})")
                    continue
                print(f"FAIL {name}: {len(diffs)} samples differ, first at frame {diffs[0][0] // rch}, worst {worst}")
                bad += 1
    print(f"{total - bad} of {total} match")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
