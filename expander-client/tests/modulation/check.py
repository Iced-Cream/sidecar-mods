#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The MODULATION service against upstream Sidecar 0.5.3: the same scenarios through 0.5.3's own core (trace_053.cpp) and
through the service's EXB (run_modulation.c), every voice's P1..P16 compared after every millisecond and right after every
report, a trig's among them. Then what the service does its own way (records, instances made anew, the Play service's
parameters, the load of full scenes).

    check.py --refs DIR [--build ../../services/build] [--qemu qemu-aarch64-static]
    check.py --refs DIR --record TRACE        TRACE: trace_053 built from a sidecar-firmware ace19d7 checkout:
        cp trace_053.cpp <checkout>/core/tests/test_modtrace.cpp && make -C <checkout>/core engines build/test_modtrace
        with, before make: sed -e /core_port.h/d -e 's|"insfx_pi.h"|"../../pi/engine/insfx_pi.h"|' \
            <checkout>/pi/engine/insfx_pi.cpp > <checkout>/core/tests/insfx_pi.inc
        (on Linux with the host patch of the reference renders, sidecar-0.5.3-refs/README.md)

A value may be 1/64 of a parameter step off (2 of 16384): 0.5.3 writes a value once it has moved by 1/256 of a step, the
runtime's values are whole 1/128 steps, and its scale has 14 bits. In the synced scenarios the phase comes from a clock
mark a sixteenth where 0.5.3 counts MIDI clock ticks, so there the bound is 1/100 of a cycle."""
import argparse
import random
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
SINE, TRI, SAWUP, SAWDN, SQR, SH, RND, DESIGN = range(8)
FREE, TRIG, PLAY = range(3)
V, FX, SND, INS, LEVEL, MFX, OUT = range(1, 8)
RYTM, RS, RA, RFX = 11, 12, 13, 14
SEQ, ARP = 8, 9
KIT_EMPTY = 7


def tid(kind, index, param):
    return kind << 11 | index << 5 | param


class S:
    """A scenario: lines in time order."""

    def __init__(self, seed=1):
        self.lines, self.t, self.r = [], 0, random.Random(seed)

    def at(self, ms):
        assert ms >= self.t
        self.t = ms
        return self

    def __getattr__(self, name):
        def add(*a):
            self.lines.append(" ".join(str(x) for x in (self.t, name) + a))
            return self
        return add

    def lfo(self, i, target, wave, rate, depth, sync=0, retrig=FREE):
        self.set(i, 2, sync).set(i, 0, wave).set(i, 1, rate).set(i, 3, retrig).set(i, 4, depth)
        return self.tgt(i, target)

    def rep(self, v, trig=0, **fixed):
        p = [self.r.randrange(0, 16384) for _ in range(16)]
        for k, x in fixed.items():
            p[int(k[1:]) - 1] = x
        return self.report(v, int(trig), *p)

    def text(self, lists=()):
        return "\n".join([*(f"0 list {v} {m}" for v, m in lists), *self.lines, f"{self.t} end", ""])


def scenarios():
    out = {}
    # (LFOs are set from 5 ms on: 0.5.3's first tick only starts its clock)
    s = out["waves"] = S(1)                       # every wave, free, each on its own voice's parameter
    s.at(1)
    for v in range(8):
        s.rep(v)
    s.at(5)
    for w in range(8):
        s.lfo(w, tid(V, w, 2 + w), w, 127 - 6 * w, 63 - 9 * w)
    for k in range(16):
        s.design(7, k, s.r.randrange(-64, 64), s.r.randrange(3))
    for t in range(200, 4000, 200):
        s.at(t).rep(t // 200 % 8, t // 200 % 3 == 0)
    s.at(4000)

    s = out["locks"] = S(2)                       # trigs with their own values (p-locks) under LFOs, and back
    s.at(1).rep(0, p3=6400).at(5)
    s.lfo(0, tid(V, 0, 2), SINE, 100, 40).lfo(1, tid(V, 0, 4), TRI, 90, -50)
    for t in range(100, 4000, 125):
        lock = t // 125 % 4 == 0
        s.at(t).rep(0, 1, p3=100 << 7 if lock else 6400, p5=12 << 7 if lock else 8000)
    s.at(4000)

    s = out["two_on_one"] = S(3)                  # two LFOs on one target, off one by one, back
    s.at(1).rep(0).at(5).lfo(0, tid(V, 0, 2), SINE, 100, 40).lfo(1, tid(V, 0, 2), SAWDN, 90, 35)
    s.at(1000).tgt(1, 0).at(2000).tgt(0, 0).at(2500).rep(0).at(3000).lfo(1, tid(V, 0, 2), SQR, 110, -60).at(4000)

    s = out["retarget"] = S(4)                    # an LFO moved from voice to voice while it runs, its rate and depth turned
    s.at(1).rep(0).rep(1).rep(5).at(5).lfo(0, tid(V, 0, 2), SINE, 100, 40)
    s.at(700).tgt(0, tid(V, 1, 2)).at(1200).tgt(0, tid(V, 1, 5)).at(1500).set(0, 1, 60).at(1900).set(0, 4, -64)
    s.at(2300).tgt(0, tid(V, 5, 5)).at(2600).set(0, 0, SAWUP).at(3000)

    s = out["list_lfo"] = S(5)                    # an LFO on a list knob moves it freely: the machine quantises
    s.at(1).rep(0).at(5).lfo(0, tid(V, 0, 0), SAWUP, 70, 63)
    for t in range(300, 3000, 300):
        s.at(t).rep(0, 1)
    s.at(3000)

    s = out["morph"] = S(6)                       # both sides, A only, B only; reports under it; the fader's glides
    s.at(1)
    for v in range(3):
        s.rep(v)
    for p in range(1, 8):
        s.lock(0, tid(V, 0, p), s.r.randrange(16384)).lock(1, tid(V, 0, p), s.r.randrange(16384))
        s.lock(0, tid(V, 1, p), s.r.randrange(16384)).lock(1, tid(V, 2, p), s.r.randrange(16384))
    s.ab(0, 1)
    for n, t in enumerate(range(100, 4000, 90)):
        s.at(t).fader(s.r.choice([0, 16383, s.r.randrange(16384)]), s.r.choice([1, 1, 1, 2]))
        if n % 3 == 0:
            s.rep(n // 3 % 3, n % 2)
    s.at(4000)

    s = out["morph_list"] = S(7)                  # list knobs switch whole at half way, with the hysteresis
    s.at(1).rep(0, p1=45 << 7).lock(0, tid(V, 0, 0), 3 << 7).lock(1, tid(V, 0, 0), 7 << 7).ab(0, 1)
    for t in range(50, 3000, 30):
        s.at(t).fader(8192 + s.r.randrange(-700, 700), 1)
    s.at(3000)

    s = out["morph_lfo"] = S(8)                   # an LFO on top of a morphed target, scenes swapped, locks edited
    s.at(1).rep(0).rep(1).lock(0, tid(V, 0, 2), 2000).lock(1, tid(V, 0, 2), 12000).lock(2, tid(V, 1, 3), 9000)
    s.at(5).lfo(0, tid(V, 0, 2), SINE, 100, 30).lfo(1, tid(V, 1, 3), RND, 110, 50).ab(0, 1)
    s.at(300).fader(9000, 1).at(700).ab(0, 2).at(1100).ab(2, 1).at(1500).unlock(1, tid(V, 0, 2)).at(1900)
    s.lock(2, tid(V, 0, 2), 100).at(2200).rep(0, 1).rep(1, 1).at(2500).ab(-1, -1).at(3000)

    s = out["hold"] = S(9)                        # a page's edit wins until the fader moves
    s.at(1).rep(0).lock(0, tid(V, 0, 2), 2000).lock(1, tid(V, 0, 2), 12000).ab(0, 1).at(100).fader(5000, 1)
    s.at(300).hold(tid(V, 0, 2), 15000).at(400).rep(0).at(500).hold(tid(V, 0, 2), 300).at(700).fader(5100, 1).at(1000)

    s = out["qperf"] = S(10)                      # the QUICK PERF knob: baseline, take, flicker, another source
    s.at(1).rep(0).lock(0, tid(V, 0, 2), 0).lock(1, tid(V, 0, 2), 16383).ab(0, 1).qmode(2)
    s.at(50).qperf(100, 0).at(60).qperf(100, 2)
    for t in range(80, 1000, 37):
        s.at(t).qperf(s.r.randrange(256), 2)
    s.at(1010).fader(3000, 1).at(1300).qperf(40, 2).at(1500).qperf(41, 2).at(1700).qperf(42, 2).at(1900).qperf(90, 3)
    s.at(2500)

    s = out["kits"] = S(11)                       # a kit's settings go with it and come back
    s.at(1).rep(0).rep(1).kit(2)
    s.at(10).lfo(0, tid(V, 0, 2), SINE, 100, 40).lock(0, tid(V, 1, 2), 1000).lock(1, tid(V, 1, 2), 16000).ab(0, 1)
    s.at(100).fader(6000, 1).at(1500).lock(3, tid(V, 1, 4), 5)
    s.at(1700).kit(KIT_EMPTY).at(2000).lfo(1, tid(V, 1, 6), SAWUP, 90, 20).at(3300).kit(2).at(3700).kit(KIT_EMPTY).at(4200)

    for name, retrig in (("sync_free", FREE), ("sync_play", PLAY)):
        s = out[name] = S(12)                     # synced to the box's clock: running, stopped, another tempo, again
        s.at(1).rep(0).rep(1).rep(2).bpm(120).at(5)
        s.lfo(0, tid(V, 0, 2), SAWUP, 8, 60, 1, retrig).lfo(1, tid(V, 1, 2), TRI, 14, 60, 1, retrig)
        s.lfo(2, tid(V, 2, 2), SINE, 3, 60, 1, retrig)
        s.at(200).start().at(3000).stop().at(3400).start().at(5000)

    for name, sync in (("trig", 0), ("sync_trig", 1)):    # LFOs that start again with their own voice's trig, and only it
        s = out[name] = S(13)
        s.at(1)
        for v in range(4):
            s.rep(v)
        s.bpm(120).at(5)
        rate = (8, 14, 3, 14) if sync else (70, 80, 60, 75)
        s.lfo(0, tid(V, 0, 2), SAWUP, rate[0], 60, sync, TRIG).lfo(1, tid(V, 0, 3), SQR, rate[1], -40, sync, TRIG)
        s.lfo(2, tid(V, 1, 2), TRI, rate[2], 60, sync, TRIG).lfo(3, tid(V, 2, 2), SH, rate[3], 60, sync, TRIG)
        s.lfo(4, tid(V, 0, 5), SAWDN, rate[0], 50, sync, FREE).lfo(5, tid(V, 1, 5), SINE, rate[1], 50, sync, PLAY)
        s.at(100).start()
        for k in range(24):                               # trigs off the beat, and reports that are none
            s.at(211 + 131 * k).rep(k % 4, trig=1)
            s.at(211 + 131 * k + 47).rep((k + 1) % 4)
        s.at(3400).rep(0, trig=1).at(3401).rep(0, trig=1).at(3403).rep(1, trig=1).stop().at(3600).rep(1, trig=1).at(4200)

    s = out["out"] = S(14)                        # LEV, PAN and WID: 0.5.3 plays whole steps, the service what is between
    s.at(1)
    for v in range(8):
        s.rep(v).knob(v, 0, 100).knob(v, 1, 64).knob(v, 2, 64)
    s.at(5).lfo(0, tid(OUT, 0, 0), SINE, 70, -40).lfo(1, tid(OUT, 3, 1), TRI, 80, 63).lfo(2, tid(OUT, 3, 1), SAWUP, 60, 30)
    s.lfo(3, tid(OUT, 7, 2), SQR, 75, 50, 0, TRIG).lfo(4, tid(OUT, 2, 0), SAWDN, 64, 60)      # (past the top: held there)
    s.at(300).knob(0, 0, 50).at(400).rep(7, trig=1).at(507).rep(7, trig=1).at(600).knob(3, 1, 10)
    s.lock(0, tid(OUT, 4, 0), 20 << 7).lock(1, tid(OUT, 4, 0), 110 << 7)                       # both sides
    s.lock(0, tid(OUT, 5, 1), 5 << 7).lock(1, tid(OUT, 6, 2), 120 << 7).lock(1, tid(OUT, 0, 0), 90 << 7)   # one, and an LFO's
    s.ab(0, 1).at(800).fader(16383, 1).at(1100).fader(5000, 1).at(1300).knob(5, 1, 100).at(1400).knob(6, 2, 0)
    s.at(1500).knob(4, 0, 33).hold(tid(OUT, 4, 0), 33 << 7).knob(0, 0, 70).hold(tid(OUT, 0, 0), 70 << 7)   # edits by hand
    s.at(1700).fader(9000, 1).at(1900).ab(-1, -1).at(2100).tgt(0, 0).tgt(1, 0).at(2400)

    def effects(s, knob):                         # every knob of the effects: the scenario starts with them
        for i in range(2):
            for k in range(4):
                s.effect(i, k, knob())
            s.bw(i, knob() // 2, knob())
        for c in range(13):
            for p in range(18):
                if not (c in (8, 9) and p in (8, 9)) and not (c == 11 and 8 <= p < 12):
                    s.chain(c, p, knob())
        for p in range(11):
            s.mfx(p, knob())
        return s
    each = [tid(FX, i, k) for i in range(2) for k in range(4)] + [tid(MFX, 0, p) for p in range(11)]
    each += [tid(INS, c, p) for c in range(13) for p in range(18) if not (c == 11 and 8 <= p < 12)]

    # every target of the effects in turn: a slow LFO on it, wide enough to meet both ends, and turned off
    s = out["fx_each"] = S(20)
    effects(s.at(1), lambda: s.r.randrange(30, 98))
    for n, t in enumerate(each):
        s.at(30 + 12 * n).lfo(n % 26, t, (SINE, TRI, SAWUP, SQR)[n % 4], 100 + n % 20, s.r.choice([-64, -40, 35, 63]))
    s.at(30 + 12 * len(each))
    for i in range(26):
        s.tgt(i, 0)
    s.at(s.t + 60)

    # all kinds at once: LFOs (two on one), knobs turned under them, MORPH with both sides, one, and held edits
    s = out["fx_mix"] = S(21)
    effects(s.at(1), lambda: s.r.randrange(128))
    some = s.r.sample(each, 30) + [tid(INS, 8, 8), tid(INS, 8, 9), tid(INS, 9, 8), tid(INS, 9, 9), tid(FX, 0, 0), tid(FX, 1, 3)]
    for i, t in enumerate(some[-20:] + [some[-1], some[-3]]):
        s.at(30 + i).lfo(i, t, s.r.randrange(7), s.r.randrange(60, 120), s.r.randrange(-64, 64))
    for n, t in enumerate(some):
        s.at(60 + n)
        if n % 4 != 3:
            s.lock(0, t, s.r.randrange(16384))
        if n % 4 != 2:
            s.lock(1, t, s.r.randrange(16384))
    s.at(200).ab(0, 1)

    def turn():
        what = s.r.randrange(4)
        if what == 0:
            s.effect(s.r.randrange(2), s.r.randrange(4), s.r.randrange(128))
        elif what == 1:
            s.bw(s.r.randrange(2), s.r.randrange(128), s.r.randrange(128))
        elif what == 2:
            s.mfx(s.r.randrange(11), s.r.randrange(128))
        else:
            c, p = s.r.randrange(13), s.r.randrange(18)
            s.chain(c, 0 if c in (8, 9, 11) and 8 <= p < 12 else p, s.r.randrange(128))
    for t in range(210, 2600, 17):
        s.at(t)
        turn()
        if t % 3 == 0:
            s.fader(s.r.choice([0, 16383, s.r.randrange(16384)]), s.r.choice([1, 1, 2]))
        if t % 5 == 0:                            # an edit by hand: the knob, and the word that it was
            v = s.r.randrange(128)
            s.effect(1, 3, v).hold(tid(FX, 1, 3), v << 7).mfx(0, v).hold(tid(MFX, 0, 0), v << 7).bw(0, v // 2, 40).hold(tid(INS, 8, 8), v // 2 << 7)
    s.at(2600).ab(-1, -1).at(2900)

    # the same two of the sends: the tracks' to FX1 and FX2, the voices' levels into the buses
    def sends(s, knob):
        for t in range(12):
            for k in range(2):
                s.send(t, k, knob())
        for v in range(8):
            for b in range(3):
                s.level(v, b, knob())
        return s
    levels = [tid(SND, t, k) for t in range(12) for k in range(2)] + [tid(LEVEL, v, b) for v in range(8) for b in range(3)]
    s = out["fx_sends"] = S(23)
    sends(s.at(1), lambda: s.r.randrange(30, 98))
    for n, t in enumerate(levels):
        s.at(30 + 12 * n).lfo(n % 26, t, (SINE, TRI, SAWUP, SQR)[n % 4], 100 + n % 20, s.r.choice([-64, -40, 35, 63]))
    s.at(700)
    for i in range(26):
        s.tgt(i, 0)
    s.at(760)

    s = out["fx_sends_mix"] = S(24)
    sends(s.at(1), lambda: s.r.randrange(128))
    some = s.r.sample(levels, 30)
    for i, t in enumerate(some[-20:] + [some[-1], some[-3]]):
        s.at(30 + i).lfo(i, t, s.r.randrange(7), s.r.randrange(60, 120), s.r.randrange(-64, 64))
    for n, t in enumerate(some):
        s.at(60 + n)
        if n % 4 != 3:
            s.lock(0, t, s.r.randrange(16384))
        if n % 4 != 2:
            s.lock(1, t, s.r.randrange(16384))
    s.at(200).ab(0, 1)
    for t in range(210, 2600, 17):
        s.at(t)
        if s.r.randrange(2):
            s.send(s.r.randrange(12), s.r.randrange(2), s.r.randrange(128))
        else:
            s.level(s.r.randrange(8), s.r.randrange(3), s.r.randrange(128))
        if t % 3 == 0:
            s.fader(s.r.choice([0, 16383, s.r.randrange(16384)]), s.r.choice([1, 1, 2]))
        if t % 5 == 0:
            v = s.r.randrange(128)
            s.send(4, 1, v).hold(tid(SND, 4, 1), v << 7).level(3, 2, v).hold(tid(LEVEL, 3, 2), v << 7)
    s.at(2600).ab(-1, -1).at(2900)

    # an LFO on TRIG aimed at a send FX starts again with a note of any track of the Rytm, or of Sidecar's; an insert's never
    s = out["fx_trig"] = S(22)
    effects(s.at(1), lambda: 64)
    for v in range(8):
        s.rep(v)
    s.at(30).lfo(0, tid(FX, 0, 0), SAWUP, 70, 60, 0, TRIG).lfo(1, tid(FX, 1, 2), SH, 60, 63, 0, TRIG)
    s.lfo(2, tid(INS, 8, 0), SAWUP, 70, 60, 0, TRIG).lfo(3, tid(INS, 0, 0), SAWDN, 75, 60, 0, TRIG).lfo(4, tid(MFX, 0, 0), TRI, 70, 60, 0, TRIG)
    s.lfo(5, tid(FX, 0, 1), SAWUP, 70, 60, 0, FREE)
    for k in range(20):
        s.at(211 + 131 * k)
        s.note(s.r.randrange(12)) if k % 3 else s.rep(s.r.randrange(8), trig=1)
    s.at(3000)

    # controllers: a target's offset (alone, two on one, over an LFO), 14 bits, scenes A and B, the fader and who has it
    s = out["learn"] = S(15)
    s.at(1).rep(0).rep(1).lock(0, tid(V, 0, 2), 2000).lock(1, tid(V, 0, 2), 14000).lock(2, tid(V, 1, 3), 9000)
    s.at(5).line("learn=v1:p6").midi(0, 0xB0, 7, 64).line("learn=V1:P6:-50").midi(1, 0xB0, 7, 100).line("learn=V2:P8:63")
    s.line("learn").midi(0, 0x90, 60, 100).midi(0, 0xBF, 1, 0).line("learn").at(8).lfo(0, tid(V, 0, 5), SINE, 90, 30)
    s.line("learn=fader").midi(2, 0xB3, 20, 10).line("learn=a").midi(2, 0xB3, 21, 0).line("learn=b").midi(2, 0xB3, 22, 1)
    s.line("learn").line("learn=nope").line("learn=V1:P6:64").line("learn=clear:9").line("learn=V9:P1").line("learn=fader:3")
    for t in range(20, 1500, 11):
        port, st, cc = s.r.choice([(0, 0xB0, 7), (1, 0xB0, 7), (0, 0xBF, 1), (2, 0xB3, 20), (2, 0xB3, 20), (3, 0xB3, 20), (0, 0xB1, 7)])
        s.at(t).midi(port, st, cc, s.r.randrange(128))
        if t % 5 == 0:
            s.midi(2, 0xB3, s.r.choice([21, 22]), s.r.choice([0, 1, 2, 5, 40]))
    s.at(1500).midi(2, 0xB3, 21, 0).midi(2, 0xB3, 22, 1).at(1520).midi(2, 0xB3, 20, 60).at(1600).fader(3000, 1)
    s.at(1900).midi(2, 0xB3, 20, 61).at(1950).midi(2, 0xB3, 20, 59).at(2000).midi(2, 0xB3, 20, 62)      # a flicker, then a take
    s.at(2300).midi(2, 0xB3, 20, 63).hold(tid(V, 0, 2), 15000).at(2340).hold(tid(V, 0, 2), 15000)
    s.at(2400).midi(2, 0xB3, 20, 64).at(2500).midi(2, 0xB3, 20, 66)                                       # and from a held edit
    for t in range(2600, 3400, 9):                                                                          # 14 bits
        s.at(t).midi(2, 0xB3, 20, 66 + (t - 2600) // 40)
        if t % 4:
            s.midi(2, 0xB3, 52, s.r.randrange(128))
    s.at(3500).line("learn=V1:P6:10").line("learn=off").midi(0, 0xB0, 9, 3).line("learn=clear:2").line("learn=clear:1").at(3600)
    s.line("learn=FX1:P2").midi(4, 0xB0, 127, 1).line("learn=rt3:frq:-1").midi(4, 0xB0, 126, 1).line("learn").at(3700)

    # the XY pad: both axes, four slots, inverted, summed, clamped, over an LFO and a learned controller; HOLD; MORPH
    s = out["xy"] = S(16)
    s.at(1).rep(0).rep(1).rep(2, p3=12000).lock(0, tid(V, 1, 4), 500).lock(1, tid(V, 1, 4), 16000).ab(0, 1)
    s.at(5).line("xy").line("xy=set:x:1:V1:P3:50").line("xy=set:X:2:v3:p3:100").line("xy=set:y:1:V1:P3:-70").line("xy=set:y:4:V1:P9:+33")
    s.lfo(0, tid(V, 0, 2), SINE, 90, 30).line("learn=V1:P9:-40").midi(0, 0xB0, 7, 20).want(0)

    def drag(t0, t1):
        for t in range(t0, t1, 30):
            s.at(t).line(f"xy=pos:{s.r.randrange(17000)}:{s.r.randrange(17000)}")
    drag(10, 600)
    s.at(700).view(0).at(710).line("xy=up").line("xy").at(800).line("xy=up").line("xy=hold:1")
    drag(810, 1000)
    s.at(1000).line("xy=up").at(1100).line("xy").line("xy=pos:3:16383").at(1200).line("xy=up").at(1300).view(0).line("xy=hold:0")
    s.at(1400).line("xy=set:x:3:morph:100").line("xy=set:y:2:MORPH:-40").fader(3000, 1)
    drag(1500, 2000)
    s.at(2000).line("xy=up").at(2100).line("xy=pos:9000:0").at(2200).fader(12000, 1).at(2300).line("xy=up")   # (another has it)
    s.at(2500).line("xy=pos:9000:0").at(2550).line("xy=clear:x:3").at(2600).line("xy=clear:y:2").at(2650).line("xy=clear:x:1")
    s.at(2700).line("xy=set:x:3:MORPH:-100").at(2750).line("xy=set:x:3:V3:P9:5").at(2800).line("xy=up")
    for bad in ("set:z:1:V1:P1:10", "set:x:5:V1:P1:10", "set:x:1:V9:P1:10", "set:x:1:V1:P1:101", "set:x:1:V1:P1", "set:x:1:V1:P1:",
                "pos:1", "pos:a:b", "hold:2", "clear:x:0", "nope", "", "up:1"):
        s.line("xy=" + bad)
    s.at(2900).line("xy=set:x:1:RYTM:PERF3:-40").line("xy=set:y:3:MFX:LEV:9").line("xy").at(3000).view(0).at(3100)

    stock = (0, 2, 4, 27, 6, 8, 127, 9, 10, 11, 12, 14)
    # the touchscreen's MORPH page: what it shows and every line its keys say, right and wrong
    s = out["scene_lines"] = S(20)
    s.at(1).kit(2).rep(0).rep(1).rep(2).rytm(1, *stock).mwant(0).line("scene").at(60).mview()
    names = [f"V{v}:P{p}" for v in (1, 2, 3, 8) for p in (3, 2, 5, 16)] + ["S3:F1", "X4:B2", "MFX:LEV",
             "MFX:B3B", "O2:PAN", "T3:SPD", "T3:SWG", "T12:RLOW", "R1:MODE", "R4:GATE", "LOOP:BAL", "RT1:FRQ", "RT8:VM1", "RT2:MUL", "RT4:P8", "RT12:WAV", "RFX:TIM", "RFX:SEQ"]
    for k, name in enumerate(names):
        s.at(70 + 10 * k).line(f"scene=lock:1:{name}:{s.r.choice([0, 127, 64, '50.5', '127.99', '0.004', s.r.randrange(128)])}")
    for name in ("FX1:P2", "FX2:P5", "I2:A3", "B3:S1", "M1:E4", "RT7:P1"):
        s.line(f"scene=lock:2:{name}:5")
    s.line("scene").at(600).mview().mwant(9).at(700).mview().mwant(30).at(800).mview().mwant(200).at(900).mview().mwant(0)
    s.line("scene=lock:1:v1:p3:3").line("scene=unlock:1:V1:P2").line("scene=unlock:1:V1:P2").line("scene=copy:1:12").line("scene=ab:1:12")
    s.at(1000).line("scene=fader:9000").at(1010).line("scene").at(1100).mview().line("scene=sel:12").fader(100, 1).at(1160).mview()
    s.line("scene=qperf:off").line("scene=qperf:always").line("scene=clear:12").line("scene=sel:3").line("scene=ab:0:3").at(1300).mview()
    for n in range(64):
        s.at(1310 + n).line(f"scene=lock:3:V{1 + n % 8}:P{2 + n // 8}:{n * 2}")
    s.at(1400).line("scene=lock:3:FX1:P2:1").line("scene=lock:3:V1:P1:1").mwant(50).at(1500).mview()
    for bad in ("ab:13:1", "ab:1", "ab:1:2:3", "lock:1:ZZ1:Q:3", "fader:20000", "fader:-1", "fader:", "lock:1:V1:P1:200", "lock:1:V1:P1:128",
                "lock:0:V1:P1:2", "lock:1:V1:P1", "lock:1:V1:P1:5.", "lock:1:V1:P1:x", "lock:2:RYTM:SCN:5", "lock:2:RYTM:PERF1:300", "sel:0", "sel:3:",
                "sel:13", "nope", "", "qperf:on", "unlock:3:V1", "copy:1:13", "clear:", ":", "lock:1:V1:P1:3:4"):
        s.line("scene=" + bad)
    for n in range(1, 13):
        s.at(1500 + 10 * n).line(f"scene=copy:3:{n}")
    s.at(1700).rytm(0, *stock[:6], 3, 127, *stock[8:]).line("scene=sel:1").line("scene=clear:1").line("scene=lock:1:RT8:VM1:4").line("scene=lock:1:RT2:MUL:4")
    s.line("scene=lock:1:RT1:VM4:4").line("scene=lock:1:RT7:SYN8:4").mwant(0).at(1800).mview().line("scene=ab:0:0").at(1900)

    # the names of the effects' knobs, which go by their TYPEs: on the XY page, its picker and the MORPH page
    s = out["fx_names"] = S(25)
    effects(s.at(1), lambda: 64).rep(0).rep(1).want(0).mwant(0)
    slots = "OFF FILTER CRUSH DRIVE EQ COMP DELAY TREMOLO RINGMOD SAT".split()
    for n in range(14):
        s.at(20 + 700 * n).type(0, n).type(1, (n + 5) % 14)
        for c, name in enumerate([f"V{v}" for v in range(1, 9)] + ["B1", "B2", "B3"]):
            s.at(s.t + 4).fxline(f"ins={name}:A:type:{slots[(n + c) % 10]}").at(s.t + 4).fxline(f"ins={name}:B:type:{slots[(n + 3 * c) % 10]}")
            s.at(s.t + 4).fxline(f"ins={name}:sc:mode:{('pump', 'duck', 'off')[(n + c) % 3 if n else 0]}")
        for m in range(4):
            s.at(s.t + 4).fxline(f"mfx={m + 1}:type:{slots[(n + m) % 10]}")
        s.at(250 + 700 * n).line(f"xy=set:x:1:FX{1 + n % 2}:P{2 + n % 4}:10").line(f"xy=set:x:2:I{1 + n % 8}:{'AB'[n % 2]}{1 + n % 4}:10")
        s.line(f"xy=set:y:1:I{1 + n % 8}:E{1 + n % 4}:10").line(f"xy=set:y:2:I{1 + n % 8}:S{1 + n % 6}:10").line(f"xy=set:y:3:B{1 + n % 3}:A{1 + n % 4}:10")
        s.line("scene=clear:1").line("scene=sel:1")
        for name in ("FX1:P3", "FX2:P4", f"I{1 + n % 8}:A2", f"I{1 + n % 8}:B{1 + n % 4}", f"I{1 + n % 8}:E3", f"I{1 + n % 8}:S2", "B3:A1", "M1:B2"):
            s.line(f"scene=lock:1:{name}:5")
        s.at(700 + 700 * n).view(0).mview()
    s.at(s.t + 10)

    # the touchscreen's INSERTS and MASTER pages: every TYPE in every place, every line their keys say, and an LFO on a knob
    # (the first two buses' HPF and LPF never cross: the Rytm's kit has them as BASE and WIDTH, which cannot say that)
    s = out["fx_pages"] = S(22)
    voice = "OFF FILTER CRUSH DRIVE EQ COMP DELAY TREMOLO RINGMOD AMP SAT".split()
    sends = "CHORUS COMB SPACE RINGS CLOUD HALO".split()
    effects(s.at(1), lambda: s.r.randrange(128)).fwant().at(400).fview()
    for n in range(12):
        t = 500 + 600 * n
        for v in range(1, 9):                         # (a TYPE brings a slot's knobs: a millisecond each, to every member of a voice)
            s.at(t + 5 * v).fxline(f"ins=V{v}:{'AB'[(n + v) % 2]}:type:{voice[(n + v) % 11]}")
        for b in (1, 2, 3):
            s.at(t + 40 + 5 * b).fxline(f"ins=B{b}:{'AB'[n % 2]}:type:{(voice[:9] + voice[10:])[(n + b) % 10]}")
        for i, c in enumerate([f"V{v}" for v in range(1, 9)] + ["B1", "B2", "B3"]):
            s.at(t + 60 + 5 * i)
            for k in range(3):
                s.fxline(f"ins={c}:{s.r.choice('AB')}:p{s.r.randrange(1, 5)}:{s.r.choice([0, 127, 64, s.r.randrange(128)])}")
        s.at(t + 120).fxline(f"ins=V{1 + n % 8}:eq:{('hpf', 'lpf', 'low', 'high')[n % 4]}:{s.r.randrange(128)}")
        s.fxline(f"ins=B{1 + n % 3}:eq:{('hpf', 'lpf', 'low', 'high')[n % 4]}:{s.r.randrange(1, 50)}").fxline(f"ins=B3:route:{('post', 'pre')[n % 2]}")
        s.fxline(f"mfx={1 + n % 4}:type:{(sends + voice)[n]}").fxline(f"mfx={1 + (n + 1) % 4}:type:{(voice + sends)[n + 3]}")
        for i in range(1, 5):
            s.fxline(f"mfx={i}:p{s.r.randrange(1, 5)}:{s.r.randrange(128)}").fxline(f"mfx={i}:mix:{s.r.randrange(128)}")
        s.at(t + 140).fxline(f"mfx=lev:{s.r.randrange(128)}").fxline(f"mfx=byp:{n % 3 // 2}").fxline(f"mfx=src:{('ret', 'mix')[n % 2]}")
        s.fxline(f"mfx=eq:{('hpf', 'lpf', 'low', 'high')[n % 4]}:{s.r.randrange(128)}").fxline(f"mfx={1 + n % 4}:pair:{n % 2}")
        if n == 6:
            s.lfo(0, tid(INS, 2, 1), SQR, 0, 20).lfo(1, tid(MFX, 0, 0), SQR, 0, -30).lfo(2, tid(INS, 11, 0), SQR, 0, 25)
        s.at(t + 550).fview()
    s.at(8000).fxline("ins=V1:A:off").fxline("ins=V2:eq:off").fxline("mfx=eq:off").fxline("mfx=2:off")
    s.fxline("ins=B1:A:type:SPACE").fxline("ins=B1:A:mix:99").fxline("ins=B2:B:type:AMP").fxline("ins=V3:A:type:HALO")
    s.at(8600).fview().at(8700)

    # the pad's slots go with the kit; a finger on it when the kit changes is let go, and ignored until it lifts
    s = out["xy_kits"] = S(17)
    s.at(1).rep(0).rep(1).kit(2).at(5).lock(0, tid(V, 1, 4), 500).lock(1, tid(V, 1, 4), 16000).ab(0, 1).fader(1000, 1)
    s.at(40).line("xy=set:x:1:V1:P3:100").line("xy=set:y:1:MORPH:100").line("xy=hold:1").at(100).line("xy=pos:16383:4000")
    s.at(1490).lock(3, tid(V, 1, 4), 5)           # (0.5.3 keeps the fader with an edit's file, a second later: here at once)
    s.at(1500).kit(KIT_EMPTY).line("xy").at(1600).line("xy=set:x:1:V1:P3:-50").line("xy=pos:16383:0").at(1700).line("xy=up")
    s.at(1710).line("xy=pos:16383:0").at(1800).line("xy=up").at(3300).kit(2).line("xy").at(3400).line("xy=pos:8000:100")
    s.line("xy=up").at(3500).line("xy").at(4900).kit(KIT_EMPTY).line("xy").at(5000)

    # the Rytm's own sound: MORPH over words both scenes have, one has, and lists; the pad and controllers on others and on
    # the same; its scene and macros; tracks on Sidecar machines, and their places empty; a new link; kits; at rest
    stock = (0, 2, 4, 27, 6, 8, 127, 9, 10, 11, 12, 14)
    s = out["rytm"] = S(18)
    s.at(1).kit(2).rytm(1, *stock)
    both = [tid(RA, 0, 5), tid(RA, 0, 6), tid(RS, 1, 9), tid(RS, 6, 9), tid(RS, 6, 5), tid(RFX, 0, 0), tid(RA, 2, 25), tid(RS, 3, 9)]
    lists = [tid(RA, 0, 7), tid(RS, 1, 1), tid(RFX, 0, 24)]
    for t in both + lists:
        s.lock(0, t, s.r.randrange(16384)).lock(1, t, s.r.randrange(16384))
    s.lock(0, tid(RA, 4, 12), 9000).lock(1, tid(RA, 5, 13), 3000).lock(0, tid(RA, 4, 7), 256).lock(1, tid(RS, 5, 3), 700)
    s.at(20).ab(0, 1)
    for t in range(50, 1500, 13):
        s.at(t).fader(s.r.choice([0, 16383, s.r.randrange(16384)]), s.r.choice([1, 1, 2]))
    s.at(1500).line("xy=set:x:1:RT1:FRQ:50").line("xy=set:x:2:RT8:VM1:-100").line("xy=set:y:1:RYTM:PERF3:80").line("xy=set:y:2:RYTM:SCN:100")
    s.line("xy=set:y:3:RT1:FTYP:100").line("learn=RT1:RES:-30").midi(0, 0xB0, 7, 20).line("learn=RYTM:PERF12:63").midi(0, 0xB0, 8, 20)
    s.line("xy=set:y:4:RT7:P1:100").want(0)
    for t in range(1510, 2500, 17):
        s.at(t).line(f"xy=pos:{s.r.randrange(16384)}:{s.r.randrange(16384)}")
        if t % 3 == 0:
            s.midi(0, 0xB0, s.r.choice([7, 8]), s.r.randrange(128)).fader(s.r.randrange(16384), 1)
    s.at(2600).line("xy=clear:y:4").at(2700).view(0).at(2710).line("xy=up").at(2800).ab(0, 2).at(3000).unlock(0, tid(RA, 0, 5)).lock(0, tid(RA, 0, 6), 5)
    s.at(3200).rytm(0, *stock[:6], 3, 127, *stock[8:]).at(3400).rytm(1, *stock).at(3700).line("xy=pos:16383:16383")
    s.at(3900).kit(KIT_EMPTY).at(4000).line("xy=up").at(4200).kit(2).fader(100, 1).at(4600).ab(-1, -1).at(5000)

    # more of it than the link takes: two full scenes of other words, and 32 controllers on the go
    s = out["rytm_full"] = S(19)
    s.at(1).kit(2).rytm(1, *[0] * 12)
    words = [tid(RA, t, p) for t in range(12) for p in (0, 1, 2, 3, 4, 5, 6, 8, 9, 10, 12, 13)]
    s.r.shuffle(words)
    for n in range(32):
        name = f"RT{n % 12 + 1}:" + ("VOL", "PAN", "ACC")[n // 12]
        s.at(5 + n).line(f"learn={name}:{s.r.choice([-60, 63, 5])}").midi(1, 0xB0, n, 64)
    for n in range(0, 80, 16):
        s.at(50 + n)
        for k in range(n, n + 16):
            s.lock(k // 40, words[k], s.r.randrange(16384))
    s.at(200).ab(0, 1)
    for t in range(210, 3000, 3):
        s.at(t).midi(1, 0xB0, s.r.randrange(32), s.r.randrange(128)).midi(1, 0xB0, s.r.randrange(32), s.r.randrange(128))
        if t % 10 == 0:
            s.fader(s.r.randrange(16384), 1)
    s.at(3000).ab(-1, -1).at(3300).line("learn=clear:1").line("learn=clear:1").at(3600)
    return out


# ---- reading a trace: {voice: {(ms, n): [p x 16]}}, the last line of a voice standing until the next
def read(text):
    lists, rows, others = [], [], []
    for line in text.splitlines():
        w = line.split()
        if not w:
            continue
        if w[0] == "list":
            lists.append((int(w[1]), int(w[2])))
        elif w[0].isdigit():
            rows.append((int(w[0]), int(w[1]), [float(x) for x in w[2:]]))
        else:
            others.append(line)
    return lists, rows, others


def series(rows, until):
    """What each voice plays: after each report (the first of two lines in a millisecond) and after each tick."""
    out = {}
    for v in range(8):
        mine, last, at = [r for r in rows if r[1] == v], None, {}
        for ms, _, p in mine:
            at.setdefault(ms, []).append(p)
        got = []
        for ms in range(until):
            for p in at.get(ms, []):
                last = p
            got.append(last)
        out[v] = got
    return out


def compare(name, scenario, ref, got):
    until, sync = scenario.t, name.startswith("sync")
    a, b = series(ref, until), series(got, until)
    worst, bad, n = 0.0, [], 0
    for v in range(8):
        for ms in range(3, until):
            for p in range(16):
                x, y = a[v][ms][p], b[v][ms][p]
                n += 1
                d = abs(x - y)
                if sync and d > 2:                # as a phase: the same value within 1/100 of the longest cycle's way
                    near = [a[v][m][p] for m in range(max(3, ms - 2), min(until, ms + 3))]
                    d = 0 if min(near) - 2 <= y <= max(near) + 2 else d
                worst = max(worst, d)
                if d > 2:
                    bad.append((ms, v, p + 1, x, y))
    return n, worst, bad


def compare_out(scenario, ref, got):
    """LEV, PAN and WID after each millisecond's tick: within half a step, which is what 0.5.3 rounds away."""
    def by_ms(lines):
        now, at, out = {v: (100 << 7, 64 << 7, 64 << 7) for v in range(8)}, {}, []
        for w in (list(map(int, x.split()[1:])) for x in lines if x.startswith("out ")):
            at.setdefault(w[0], {})[w[1]] = tuple(w[2:])
        for ms in range(scenario.t):
            now.update(at.get(ms, {}))
            out.append(dict(now))
        return out, len(at)
    (a, n), (b, _) = by_ms(ref), by_ms(got)
    return n, [(ms, v, k, a[ms][v][k], b[ms][v][k]) for ms in range(3, scenario.t) for v in range(8) for k in range(3)
               if abs(a[ms][v][k] - b[ms][v][k]) > 64 + 2]


def compare_effects(scenario, ref, got):
    """The effects' knobs after each millisecond's tick, in whole steps: the comparisons, those a step apart, those further. A
    step apart is what the two round differently: MORPH with one side locked (0.5.3 rounds its sum, the runtime the base's
    share and the service the rest), and a wave that is at half a step in floating point. A
    wave's own jump may be a millisecond apart, a few times."""
    def by_ms(lines):
        now, at, out = {}, {}, []
        for w in (x.split() for x in lines if x.startswith(("fx ", "ins ", "mfx ", "snd ", "isn "))):
            at.setdefault(int(w[1]), {})[w[0], int(w[2])] = [int(v) for v in w[3:]]
        for ms in range(scenario.t):
            now.update(at.get(ms, {}))
            out.append(dict(now))
        return out
    a, b = by_ms(ref), by_ms(got)
    n, near, far, edges = 0, 0, [], 0
    for ms in range(30, scenario.t):              # (every knob of every effect set at once is 25 steps' worth to send)
        if a[ms].keys() != b[ms].keys():
            far.append((ms, "rows", sorted(a[ms].keys() ^ b[ms].keys())))
            continue
        for key, x in a[ms].items():
            y = b[ms][key]
            n += len(x)
            if x == y:
                continue
            for k, (u, v) in enumerate(zip(x, y)):
                near += abs(u - v) == 1
                if abs(u - v) > 1:
                    beside = [a[m].get(key, x)[k] for m in (ms - 1, ms + 1) if m < scenario.t]
                    edges += min(abs(v - w) for w in beside) <= 1
                    if min(abs(v - w) for w in beside) > 1:
                        far.append((ms, key, k, u, v))
    if edges > 5:
        far.append((edges, "edges a millisecond apart"))
    return n, near, far


def compare_words(ref, got):
    """What the console answered, the XY page showed and the Rytm was sent, word for word and in the same millisecond. The service lists many routes in more than one
    message, "learn, 6: ..." the ones after the first. The records of one message to the Rytm may stand in another order."""
    def in_order(x):
        size, first = {"04": (4, 6), "05": (5, 6), "09": (7, 5)}.get(x.split()[2][4:6], (0, 0))
        ms, d = x.split()[1], bytes.fromhex(x.split()[2])
        return f"rytm {ms} " + (d[:first] + b"".join(sorted(d[k:k + size] for k in range(first, len(d), size))) if size else d).hex()
    a, b = [], []
    for lines, out in ((ref, a), (got, b)):
        for x in lines:
            if x.startswith("line ") and x.split(" ", 2)[2].startswith(("learn, ", "scene, ")):
                out[-1] += x.split(" ", 2)[2][5:]
            elif x.startswith("rytm "):
                out.append(in_order(x))
            elif x.startswith(("line ", "view ", "mview ", "iview ", "fview ")):
                out.append(x)
    n = max(len(a), len(b))
    return [(x, y) for x, y in zip(a + ["nothing"] * (n - len(a)), b + ["nothing"] * (n - len(b))) if x != y]


def report_moments(scenario, ref, got):
    """The value right after each report (a trig's first), in both traces. MORPH with one side locked goes by the base:
    there 0.5.3 plays the mix with the old base until its next tick, up to 1 ms into the note, and the service the one
    with the new base at once, which is what 0.5.3 comes to; those are counted apart and held to that."""
    def lines(rows):
        first, final = {}, {}
        for ms, v, p in rows:
            first.setdefault((ms, v), p)
            final[ms, v] = p
        return first, final
    (first, final), (mine, _) = lines(ref), lines(got)
    n = sooner = 0
    bad = []
    for key in dict.fromkeys((int(w[0]), int(w[2])) for w in map(str.split, scenario.lines) if w[1] == "report"):
        if key[0] < 3 or key not in first or key not in mine:
            continue
        n += 1
        off = [k for k in range(16) if abs(first[key][k] - mine[key][k]) > 2]
        if off and any(abs(final[key][k] - mine[key][k]) > 260 for k in off):    # (an LFO and the fader go on meanwhile)
            bad.append((key, [(k + 1, first[key][k], mine[key][k], final[key][k]) for k in off]))
        sooner += bool(off)
    return n, sooner, bad


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--refs", type=Path, required=True)
    ap.add_argument("--build", type=Path, default=HERE / "../../services/build")
    ap.add_argument("--qemu", default="qemu-aarch64-static")
    ap.add_argument("--host", action="store_true", help="the host build of the service, not the expander's")
    ap.add_argument("--only", metavar="WORD", help="the scenarios whose name begins so, and none of the service's own ways")
    ap.add_argument("--record", type=Path, metavar="TRACE")
    a = ap.parse_args()
    all_ = {k: s for k, s in scenarios().items() if k.startswith(a.only or "")}
    if a.record:
        a.refs.mkdir(parents=True, exist_ok=True)

        def rec(name):
            (a.refs / f"{name}.txt").write_text(all_[name].text())
            r = subprocess.run([a.record.resolve(), a.refs / f"{name}.txt"], capture_output=True, text=True, check=True)
            (a.refs / f"{name}.trace").write_text("".join(x + "\n" for x in r.stdout.splitlines()
                                                           if x[:1].isdigit() or x.startswith(("list ", "out ", "line ", "view ", "mview ", "iview ", "fview ", "rytm ", "fx ", "ins ", "mfx ", "snd ", "isn "))))
        with ThreadPoolExecutor(4) as ex:
            list(ex.map(rec, all_))
        return print(f"recorded {len(all_)} scenarios in {a.refs}")
    where = a.build / ("host" if a.host else "aarch64")
    run = ([] if a.host else [a.qemu]) + [str(where / "run_modulation"), str(where / "modulation.exb")]
    tmp = a.build / "modulation"
    tmp.mkdir(exist_ok=True)

    def play(name, text):
        (tmp / f"{name}.txt").write_text(text)
        r = subprocess.run([*run, str(tmp / f"{name}.txt")], capture_output=True, text=True)
        if r.returncode:
            raise SystemExit(f"{name}: {r.stderr}")
        return r

    failed = 0

    def one(name):
        s = all_[name]
        if (a.refs / f"{name}.txt").read_text() != s.text():
            return name, None
        lists, ref, ref_out = read((a.refs / f"{name}.trace").read_text())
        r = play(name, s.text(lists))
        _, got, got_out = read(r.stdout)
        return name, (compare(name, s, ref, got), report_moments(s, ref, got), compare_out(s, ref_out, got_out), r.stderr.strip().splitlines()[-1],
                      compare_words(ref_out, got_out), compare_effects(s, ref_out, got_out))
    with ThreadPoolExecutor(4) as ex:
        for name, x in ex.map(one, all_):
            if x is None:
                failed += 1
                print(f"FAIL {name}: the reference is of another scenario, record it again")
                continue
            (n, worst, bad), (moments, sooner, late), (outs, far), stats, words, (fx_n, fx_near, fx_far) = x
            ok = not bad and not late and not far and (name != "out" or outs > 500)
            ok = ok and not fx_far and bool(fx_n) == name.startswith("fx_")
            failed += not ok
            print(f"{'ok  ' if ok else 'FAIL'} {name}: {n} values, worst {worst / 128:.4f} steps off, "
                  f"{moments} reports ({sooner} on the new base sooner); {stats}")
            if fx_n:
                print(f"     the effects: {fx_n} values, {fx_near} a step apart")
            for b in fx_far[:8]:
                print("    ", *b)
            for b in bad[:6]:
                print("     ms %d V%d:P%d 0.5.3 %.1f service %.1f" % b)
            for b in far[:12]:
                print("     ms %d V%d out %d 0.5.3 %d service %d" % b)
            failed += bool(words)
            for b in words[:6]:
                print("FAIL     0.5.3   %s\n         service %s" % b)
            for b in late[:3]:
                print("     at the report", b)
    failed += 0 if a.only else own_ways(play)
    print("ALL PASS" if not failed else f"{failed} FAILED")
    return failed != 0


# ---- what upstream has no trace for
def own_ways(play):
    failed = 0

    def check(name, ok, say=""):
        nonlocal failed
        failed += not ok
        print(("ok   " if ok else "FAIL ") + name + (f": {say}" if say else ""))

    def values(r):
        out = {}
        for ms, v, p in read(r.stdout)[1]:
            out[ms, v] = p
        return out

    def last(r, v, ms=1 << 30):
        return [p for t, w, p in read(r.stdout)[1] if w == v and t <= ms][-1]

    held = lambda s: s.at(1).report(2, 0, *[6400] * 16).lock(0, tid(V, 2, 2), 1280).ab(0, -1)
    # an instance made anew on the same handle: modulated again within 13 ms, with nothing moving
    r = play("regrant", held(S()).at(100).regrant(1).at(120).text())
    check("an instance made anew is modulated again", last(r, 2)[2] == 1280 and last(r, 2, 100)[2] != 1280)
    r = play("shed", held(S()).at(100).shed(1, 1).at(200).shed(1, 0).at(220).text())
    check("a track's request granted late too", last(r, 2)[2] == 1280)
    # TRACK OUT is there only while its track is on a Sidecar machine: V8's two tracks (2 and 3) come and go
    s = S().at(1).knob(7, 0, 100).lock(0, tid(OUT, 7, 0), 20 << 7).ab(0, -1).at(50).shed(2, 1).at(100).shed(2, 0).at(120)
    r = play("outs", s.shed(3, 1).at(200).text())
    lev = [(int(w[1]), int(w[3])) for w in (x.split() for x in r.stdout.splitlines() if x.startswith("out ")) if w[2] == "7"]
    check("a TRACK OUT made anew is modulated again", lev[-1][1] == 20 << 7 and (50, 100 << 7) in lev, lev)

    # the Play service's parameters: a cont one glides, a step one switches, one-sided on its own base
    s = S().at(1).play(3, 5, 40 << 7).play(3, 0, 2 << 7).play(3, 8, 1 << 7)
    s.lock(0, tid(SEQ, 3, 5), 0).lock(1, tid(SEQ, 3, 5), 100 << 7).lock(1, tid(SEQ, 3, 0), 7 << 7).lock(1, tid(ARP, 3, 0), 4 << 7)
    s.ab(0, 1).at(100).fader(4096, 1).at(200).fader(12288, 1).at(300).ab(-1, -1).at(330)
    r = play("play", s.text())
    seen = {}
    for w in (x.split() for x in r.stdout.splitlines() if x.startswith("play ")):
        ms, t, p, v = map(int, w[1:])
        seen.setdefault((t, p), []).append((ms, v))
    at = lambda key, ms: [v for t, v in seen[key] if t <= ms][-1]
    check("a sequencer's setting glides", abs(at((3, 5), 199) - 3200) <= 1 and abs(at((3, 5), 299) - 9600) <= 1)
    check("a stepped one switches whole", at((3, 0), 199) == 256 and at((3, 0), 299) == 896 and
          {v for _, v in seen[3, 0]} <= {0, 256, 896})
    check("an arpeggiator's too", at((3, 8), 199) == 128 and at((3, 8), 299) == 512)
    check("and all go back", [at((3, p), 330) for p in (5, 0, 8)] == [40 << 7, 256, 128])

    # an LFO may not move a sequencer or the Rytm; the answers
    s = S().at(1).tgt(4, tid(SEQ, 0, 0)).tgt(5, tid(V, 7, 15)).at(5).say(b"LG\x04".hex()).say(b"LG\x05".hex())
    s.lock(2, tid(V, 0, 1), 77).at(9).say(b"MG".hex()).say(b"Mg\x02\x00".hex()).at(12)
    r = play("answers", s.text())
    told = [bytes(int(x, 16) for x in w.split()[1:]) for w in r.stdout.splitlines() if w.startswith("tell")]
    check("an LFO on a sequencer is refused", told[0][3:5] == b"\0\0" and told[1][3:5] == tid(V, 7, 15).to_bytes(2, "little"))
    check("the answers", len(told) == 4 and told[2][:4] == b"MG\xff\xff" and told[2][13] == 1 and
          told[3] == b"Mg\x02\x00\x01" + tid(V, 0, 1).to_bytes(2, "little") + b"\x4d\x00", told)

    # MIDI learn: the routes are the box's (they outlive a project), a replaced controller, a full table, the computer's
    # controllers; a pad that no longer drags lets the service rest; the looper, which 0.5.3 has switched off
    said = lambda r: [w.split(" ", 2)[2] for w in r.stdout.splitlines() if w.startswith("line ")]
    s = S().at(1).line("learn=V1:P1").midi(0, 0xB0, 7, 1).line("learn=V1:P2").midi(0, 0xB0, 7, 1).project().at(9).line("learn")
    s.line("learn=V1:P3").midi(127, 0xB0, 9, 9).midi(128, 0xB0, 9, 9).line("learn=off")
    check("a controller learned again, kept for the box", said(play("routes", s.at(12).text()))[-3:] == [
        "learn: 1 route: 1: port 0 ch 1 CC 7 -> V1:P2 +32", "learn: 1 route, waiting for a CC: 1: port 0 ch 1 CC 7 -> V1:P2 +32",
        "learn: 1 route: 1: port 0 ch 1 CC 7 -> V1:P2 +32"])
    s = S()
    for k in range(33):
        s.at(1 + k).line(f"learn=V{1 + k % 8}:P{1 + k // 8}").midi(2, 0xB0, k, 100)
    r = play("many", s.at(40).line("learn").at(50).text())
    check("32 routes and no more, listed whole", len({x.split(": ")[-1] for w in said(r)[-7:] for x in w.split(", ") if "port 2" in x}) == 32 and "32 routes already" in r.stderr)
    s = S().at(1).line("xy=set:x:1:LOOP:BAL:1").line("xy=set:x:1:V1:P1:1").want(-1).at(100)
    r = play("feed", s.view().text())
    feed = [w for w in r.stdout.splitlines() if w.startswith(("view ", "feed "))]
    check("no looper on the pad", "cannot" in said(r)[0])
    check("the XY page's view, at rest", " 0:V1:P1=V1:ENG+1" in feed[0] and int(feed[1].split()[1]) <= 3 and
          int(feed[1].split()[5]) <= 1000, feed)

    # the Rytm's own sound. Its new kit's number may come before the runtime's word of that kit: nothing of the old one goes
    # out under it. A box that takes nothing: the same again when it does. What no longer moves is let go, then it rests
    sent = lambda r: [(int(w.split()[1]), bytes.fromhex(w.split()[2])) for w in r.stdout.splitlines() if w.startswith("rytm ")]
    s = S().at(1).kit(2).rytm(1, *[0] * 12).lock(0, tid(RA, 0, 5), 1280).ab(0, -1).at(500)
    s = s.say(bytes([0x5A, 1, 0x20, 0, 3, *[0] * 12]).hex()).at(530).kit(3).at(700)
    m = sent(play("rytm_kit", s.text()))
    check("nothing of the old kit under the new one's number", [x[1][:4] for x in m if x[1][3] == 3] == [b"\x5a\x01\x06\x03"] and
          any(x[1][:4] == b"\x5a\x01\x09\x02" for x in m), m[-3:])
    s = S().at(1).kit(2).rytm(1, *[0] * 12).deaf(1).line("learn=RT1:FRQ:63").midi(0, 0xB0, 7, 127).line("learn=RYTM:SCN:63")
    s = s.midi(0, 0xB0, 8, 6).at(300).deaf(0).at(400).line("learn=clear:1").line("learn=clear:1").at(3000)
    r = play("rytm_deaf", s.text())
    m = sent(r)
    check("a box that took nothing gets it later", m[0][0] == 300 and {x[1][2] for x in m if x[0] <= 301} == {2, 4}, m[:3])
    check("let go, then at rest", m[-1][1][-2:] == b"\0\0" and m[-1][0] < 410 and int(r.stderr.split("steps ")[1].split()[0]) < 450, m[-1:])

    # another project: its own settings, and the first one's when it comes back
    s = held(S()).at(50).project().at(100).back().at(150)
    r = play("project", s.text())
    check("a project's own settings", last(r, 2, 49)[2] == 1280 and last(r, 2, 99)[2] == 6400 and last(r, 2)[2] == 1280)
    # a kit with none of its own starts from the project's
    s = held(S()).at(50).kit(4).at(100).text()
    check("a kit without its own takes the project's", last(play("inherit", s), 2)[2] == 1280)

    # the effects' settings (effect_feed.h): FILTER on V1's slot A, V1 pumped by the Rytm's track 3, SPACE on bus 1's slot B, the master's
    # slot 1 and its LEV. They are the kit's; what the client mod is to ask for and to route goes with them
    sets = lambda *t: ("IS".encode() + bytes(x for one in t for x in one)).hex()   # noqa: E731
    mine = [(0, 0, 1), (0, 1, 33), (0, 16, 1), (0, 17, 2), (8, 6, 13), (11, 0, 1), (13, 2, 90)]
    said_fx = lambda r, w: [(int(x[1]), bytes(int(y, 16) for y in x[2:])) for x in (y.split() for y in r.stdout.splitlines()   # noqa: E731
                                                                                    if y.startswith("effects ")) if int(x[3], 16) == ord(w)]
    s = S().at(1).effect(0, 0, 0).at(5).say(sets(*mine)).at(50).kit(4).at(100).kit(2).at(150).project().at(200).back().kit(2).at(250)
    r = play("fx_kits", S().at(0).kit(2).text().replace("0 end\n", "") + s.text())
    needs = said_fx(r, "N")
    want = bytes([1, *[0] * 7, 3, 0, 0, 1, 0] + [3] + [0] * 12 + [0])
    check("a kit's effects come back with it", [m[2:] for _, m in needs if len(m) == 29][-1] == want, needs)
    check("another kit has none", any(50 <= t < 100 and not any(m[2:]) for t, m in needs) and any(150 <= t < 200 and not any(m[2:]) for t, m in needs))
    s = S().at(1).effect(0, 0, 0).at(5).say(sets(*mine)).at(20).note(2).at(30).note(3).at(40).say(b"IN\0".hex()).at(60)
    r = play("fx_pump", s.text())
    trigs = [tuple(map(int, x.split()[1:])) for x in r.stdout.splitlines() if x.startswith("trig ")]
    check("a PUMP starts with its source's notes", len(trigs) == 1 and trigs[0][0] == 20 and trigs[0][2] == 0, trigs)
    check("the mod is told all again", len([1 for t, _ in said_fx(r, "N") if t >= 40]) == 1)
    r = play("fx_filter", S().at(1).effect(0, 0, 0).at(5).say(b"IB\0\1\0\0\x7f".hex()).say(sets((8, 12, 40))).at(50).text())
    check("a bus's HPF is the kit's BASE", [m[2:5] for _, m in said_fx(r, "B")][-1] == bytes([0, 40, 127]), said_fx(r, "B"))

    # the voices' levels into the buses: the kit's, played by their TRACK OUTs, and the mod is told which there are
    s = S().at(1).effect(0, 0, 0).at(5).level(0, 0, 40).level(7, 2, 90).at(50).kit(4).at(100).kit(2).at(150).regrant(7).at(200)
    s.lfo(0, tid(LEVEL, 3, 1), SINE, 60, 20).at(250).tgt(0, 0).at(300)
    r = play("fx_levels", S().at(0).kit(2).text().replace("0 end\n", "") + s.text())
    rows = [tuple(map(int, x.split()[1:])) for x in r.stdout.splitlines() if x.startswith("isn ")]
    at = lambda ms, v: ([x[2:] for x in rows if x[0] <= ms and x[1] == v] or [(0, 0, 0)])[-1]   # noqa: E731
    check("a kit's levels come back with it", [at(ms, 0) + at(ms, 7) for ms in (49, 99, 149, 199)] ==
          [(40, 0, 0, 0, 0, 90), (0,) * 6, (40, 0, 0, 0, 0, 90), (40, 0, 0, 0, 0, 90)], rows)
    bits = [(t, m[2:10]) for t, m in said_fx(r, "N") if len(m) == 29]
    kept = bytes([8, 0, 0, 0, 0, 0, 0, 32])
    check("the mod is told of each level, and of one that an LFO moves", [[m for t, m in bits if t < ms][-1] for ms in (50, 100, 200, 250, 300)] ==
          [kept, bytes(8), kept, kept[:3] + bytes([16]) + kept[4:], kept], bits)

    # nothing to do: not called
    r = play("idle", S().at(1).rep(0).at(2000).text())
    steps = int(r.stderr.split("steps ")[1].split()[0])
    check("idle, it is not called", steps <= 2, f"{steps} steps in 2 s")

    # the worst: 26 LFOs and two full scenes of other targets, the fader never at rest
    s = S(20).at(1)
    targets = [tid(V, v, p) for v in range(8) for p in range(16)]
    for n in range(0, 128, 16):                   # (the header's queue is 64: as many edits a step)
        s.at(2 + n)
        for k in range(n, n + 16):
            s.lock(k // 64, targets[k], s.r.randrange(16384))
    s.at(200).ab(0, 1)
    for i in range(26):
        s.at(201 + i).lfo(i, targets[i * 4 + 1], i % 8, 100 + i, 40)
    for t in range(250, 3000, 20):
        s.at(t).fader(s.r.randrange(16384), 1)
    r = play("full", s.at(3000).text())
    check("full scenes and every LFO", int(r.stderr.split("calls ")[1].split()[0]) <= 175, r.stderr.strip())
    return failed


if __name__ == "__main__":
    sys.exit(main())
