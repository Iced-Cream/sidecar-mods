#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The stress table of the render services (port plan WP1.1 and WP4.1, Q32): does each service's stress() put it in
its costliest state?

    stress.py [--build ../../services/build] [--runs 3] [SERVICE...]

For each service, every candidate state below (each model, patch, TYPE ... struck hard, 1 s) is rendered by the host
runner (build/host/run_service, the host EXBs), and so is the stress() state (the case's `stress` line, no events).
The table gives each one's mean cost (ns of process() per frame, the best of --runs runs: the least disturbed; the five
dearest are timed again with four times the runs) and its worst block. stress() is right when its mean is at least the costliest candidate's, within 10 % (timing noise); the
script says which services fail that.

These are host timings (x86-64 or whatever runs it): they rank the states, they are not the expander's budget. The
budget comes from the AArch64 runtime's own measurements.
"""
import argparse
import array
import random
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import fx_cases as fx  # noqa: E402
import sampled_cases as sc  # noqa: E402
from check_refs import no_list, report, sample_rows, zone_value  # noqa: E402

FRAMES = 48000
HARD = 127


def hits(p, note, every=0):
    """A trig at frame 0 (and every `every` frames after, when given) with P1..P16 = p."""
    lines = report(0, p, note, HARD)
    if every:
        for f in range(every, FRAMES, every):
            lines.append(f"trig {f} {note} {HARD}")
    return lines


def candidates(service):
    if service in EFFECTS:
        return fx_candidates(service)
    out = []
    if service == "plaits":   # each model, DEC longest, the modulation amounts up
        for z in range(17):
            p = [64] * 16
            p[0], p[4], p[11], p[12] = zone_value(z, 17), 127, 127, 127
            out.append((f"model zone {z}", hits(p, 60)))
    if service == "juno":     # each patch, a held note, the knobs up
        for pat in range(128):
            out.append((f"pat {pat}", hits([pat, 127, 100, 127, 0, 127, 127, 127], 60)))
    if service == "daisy":    # each model, the longest ring, the brightest strike
        for z in range(3):
            p = [64] * 16
            p[0], p[1], p[2], p[3], p[5], p[7] = zone_value(z, 3), 127, 127, 0, 127, 127
            out.append((f"model zone {z}", hits(p, 36)))
    if service == "fm":       # each ROM voice as a held six-note chord (MAJ, SPR 2, VOI 6), and alone
        for pat in range(96):
            out.append((f"pat {pat} chord 6", hits([pat, 127, 64, 100, 127, 64, 127, 127, 64, 64, 0, 0, 1, 0, 2, 6], 48)))
        for pat in (0, 31, 63, 95):
            out.append((f"pat {pat} mono", hits([pat, 127, 64, 100, 127, 64, 127, 127], 48)))
    if service == "md":       # each set, every knob up, hit every 6000 frames
        for s in range(30):
            e = 0 if s < 8 else 1 if s < 17 else 2
            t0, nt = (0, 8) if e == 0 else (8, 9) if e == 1 else (17, 13)
            p = [127] * 8 + [zone_value(e, 3), zone_value(s - t0, nt), 127] + [64] * 5
            out.append((f"set {s}", ["param 0 17 16383"] + hits(p, 60, 6000)))
    if service == "wavetable":   # each warp x filter type, table B off and mixed in, UNI full, 8 notes ringing
        for wz in range(9):
            for fz in range(8):
                for tb in (0, 5):
                    p = [3, 64, zone_value(wz, 9), 100, 127, 100, 90, 100, 0, 127, 127, 100, tb, 64, 64, zone_value(fz, 8)]
                    lines = report(0, p, 48, HARD)
                    lines += [f"trig {12 * i} {48 + 5 * i} {HARD}" for i in range(1, 8)]
                    out.append((f"warp {wz} ftype {fz} B {'on' if tb else 'off'}", lines))
    if service in ("dsps", "sampler"):   # each MOD (PLAY) zone, each resonator model at full MIX, mono and stereo, hit every 0.25 s
        mods, models = (9, [0]) if service == "sampler" else (7, [0, 1, 2])
        for mz in range(mods):
            for ez in models:
                for smp in (1, 2):
                    p = [zone_value(ez, 3), 127, 127, 0, 127, 64, 64, 127, 64, 64, smp, zone_value(mz, mods), 0, 120, 64, 100]
                    out.append((f"mod {mz} model {ez} smp {smp}", hits(p, 60, 12000)))
    st = {"mono": [], "pair": sc.PRE}
    if service == "granular":   # six held notes at the grain cap: each kind of source, window, ANIM, the pair
        for src, name in ((sc.row_h(11), "PAD"), (1, "mono file"), (2, "stereo file"), (sc.row_h(2), "live"), (sc.row_h(2), "live fed back")):
            for win in (0, 127):
                for anim in (0, 127):
                    for out_st, pre in st.items():
                        p = [src, 64, 127, 127, 127, 127, 64, win, 0, 127, 60 if name != "live" else 0, anim, 7, 0, 2, 6]
                        out.append((f"{name} win {win} anim {anim} {out_st}", pre + sc.report(0, p) + sc.report(0, p, 48, HARD)))
    if service == "chop":   # eight POLY hits: each LOOP, MORPH, STUTTER, both directions, the pair
        for src in (1, 2):
            for loop in (1, 2):
                for morph in (0, 64):
                    for rev in (0, 1):
                        for out_st, pre in st.items():
                            slices = [[6000 * k, 6000 * (k + 1), 0, 0, 0, rev, 0, 0, loop, 0, 0, 1, 25, 20, 0, 300, 0, -1, 1, 0]
                                      for k in range(8)]
                            p = [src, 0, 64, morph, 0, 0, 0, 100] + [0] * 8
                            lines = sc.chop_map(slices, src, 48000) + pre + sc.report(0, p)
                            for k in range(8):
                                lines += [f"trig {12 * k} {60 + k} {HARD}"]
                            out.append((f"smp {src} loop {loop} morph {morph} rev {rev} {out_st}", lines))
    if service == "msamp":   # sixteen notes of one instrument (four layers, a chord), looped or not, the pair
        for src in (1, 2):
            for mode in (1, 3):
                for dec in (0, 100):
                    for out_st, pre in st.items():
                        rs = [sc.region(0, loop_mode=mode, loop_start=1000, loop_end=40000, decay=dec, sustain=60, pan=20) for _ in range(4)]
                        p = [1, 127, 100, 0, 64, 64, 64, 64, 64, 64, 0, 0, 1, 0, 2, 6]
                        lines = sc.instrument(1, [(src + 2, 48000, sc.UNSET, sc.UNSET)], rs) + pre
                        out.append((f"smp {src} mode {mode} decay {dec} {out_st}", lines + sc.report(0, p) + sc.report(0, p, 36, HARD)))
    if service == "livein":   # MON, the gate, the pair
        for mon in (0, 127):
            for gate in (0, 40):
                for out_st, pre in st.items():
                    p = [127, 80, gate, 64, mon, 64, 64, 100, 64]
                    out.append((f"mon {mon} gate {gate} {out_st}", pre + sc.report(0, p) + sc.report(0, p, 60, HARD)))
    return out


EFFECTS = {"insert": 3, "insertamp": 3, "insertbus": 3, "sendfx": 3, "sendfxins": 3, "master": 14, "masteramp": 14, "masterfx": 14, "trackout": 2}
_NOISE = None


def noise():
    """A second of noise at -12 dBFS: what every input of an effect plays."""
    global _NOISE
    if not _NOISE:
        r = random.Random(1)
        _NOISE = Path(tempfile.mkdtemp(prefix="stress-noise-")) / "noise.f32"
        array.array("f", (r.uniform(-0.25, 0.25) for _ in range(FRAMES))).tofile(_NOISE.open("wb"))
    return _NOISE


def fx_candidates(service):
    """Each TYPE on every slot (two captures at most: AMP on the first two), each sidechain mode, the EQ in, knobs at 100. The
    send FX also over each of its own TYPEs. TYPEs and modes are searched one after the other: they are stages in a row."""
    if service == "trackout":   # at rest, and an LFO on each value a millisecond, on a stereo track and at PAN's far side
        return [("at rest", fx.track(127, 90, 100)),
                ("three LFOs", [ln for i in range(330) for ln in fx.track(100 + i % 28, 64 + i % 64, 64 + i % 64, 144 * i)]),
                ("LFOs and OUT", [ln for i in range(330) for ln in fx.par(0, (100 + i % 28) * 128, (64 + i % 64) * 128, (64 + i % 64) * 128,
                                                                         1 + i % 3, frame=144 * i)])]
    master, send = service.startswith("master"), service.startswith("sendfx")
    slots = [0, 7, 14, 21] if master else [10, 16] if send else [0, 6]
    eq, scs = (28, [32, 41]) if master else (6, [22]) if send else (12, [16])
    types = list(range(1, 9)) + [fx.SAT]
    if service in ("insertbus", "sendfxins", "masterfx"):
        types += list(range(fx.CHORUS, fx.HALO + 1))
    amp = service in ("insertamp", "masteramp", "masterfx")
    names = {v: k for k, v in vars(fx).items() if isinstance(v, int) and k in
             "FILTER CRUSH DRIVE EQ COMP DELAY TREMOLO RINGMOD AMP SAT CHORUS COMB SPACE RINGS CLOUD HALO".split()}
    tail = fx.par(eq, 40, 40, 100, 100) if not send else fx.par(eq, 20, 70, 100, 100)
    tail += fx.par(51, 1) if master else [] if send else fx.par(25, 1) if service != "insertbus" else []

    def sc(mode):
        return [ln for at in scs for ln in fx.par(at, mode, fx.AINL, *[60] * 6, 0)]

    def fill(t, n=len(slots)):
        return [ln for at in slots[:n] for ln in fx.par(at, t, 100, 100, 100, 100)]
    base = fx.par(0, 8, 0, 100, 100, 100, 100) if send else []
    out = [(f"{names[t]} x{len(slots)}, DUCK", base + fill(t) + sc(fx.DUCK) + tail) for t in types]
    out.append((f"{names[fx.SAT]} x{len(slots)}, PUMP", base + fill(fx.SAT) + sc(fx.PUMP) + tail))
    if send:
        out += [(f"send TYPE {t}, SAT x2, DUCK", fx.par(0, t, 0, 100, 100, 100, 100) + fill(fx.SAT) + sc(fx.DUCK) + tail)
                for t in (1, 2, 5, 6, 15, 16, 17, 18)]
    if amp:   # both captures in from the start (the warm-up is in the timing, as a change under way is in stress()'s)
        load = fx.capture(0, 0, 1) + fx.capture(28, 1, 2)
        for t in types if master else [fx.AMP]:
            rest = [ln for at in slots[2:] for ln in fx.par(at, t, 100, 100, 100, 100)]
            out.append((f"AMP x2{', ' + names[t] + ' x2' if master else ''}, DUCK", fx.ordered(load + fill(fx.AMP, 2) + rest + sc(fx.DUCK) + tail)))
    return out


def pool_lines(service):
    """What comes ahead of every case and of the stress line: the sample services' two samples and where their rows are
    (check_refs), an effect's inputs."""
    if service in EFFECTS:
        return [f"in {k} {noise()}" for k in range(EFFECTS[service])]
    if service in ("juno", "fm"):
        return no_list(service)
    if service not in ("dsps", "sampler", "granular", "chop", "msamp"):
        return []
    return sample_rows()


def run(runner, exb, lines, runs):
    best = None
    with tempfile.TemporaryDirectory() as tmp:
        case = Path(tmp) / "case.txt"
        case.write_text("\n".join([f"frames {FRAMES}", "block 14"] + lines) + "\n")
        for _ in range(runs):
            r = subprocess.run([str(runner), str(exb), str(case), str(Path(tmp) / "o.raw")], capture_output=True, text=True)
            if r.returncode != 0:
                raise SystemExit(f"{exb}: {r.stderr.strip()}")
            t = [ln for ln in r.stderr.splitlines() if ln.startswith("time ")][-1].split()
            total, worst = int(t[1]), int(t[4])
            if best is None or total < best[0]:
                best = (total, worst)
    return best[0] / FRAMES, best[1]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", default=str(HERE.parent.parent / "services" / "build"))
    ap.add_argument("--runs", type=int, default=3)
    ap.add_argument("services", nargs="*", default=["plaits", "juno", "daisy", "fm", "md", "wavetable", "dsps", "sampler",
                                                             "livein", "granular", "chop", "msamp", *EFFECTS])
    a = ap.parse_args()
    runner = Path(a.build) / "host" / "run_service"
    bad = []
    print("service\tcostliest candidate\tns/frame\tworst block ns\tstress() ns/frame\tworst block ns\tstress/costliest")
    for svc in a.services:
        exb = Path(a.build) / "host" / f"{svc}.exb"
        pre = pool_lines(svc)
        cs = {name: pre + lines for name, lines in candidates(svc)}
        rows = [(name,) + run(runner, exb, lines, a.runs) for name, lines in cs.items()]
        # the five dearest again, with more runs: a single slow run (the machine busy) does not make a candidate dear
        rows.sort(key=lambda r: -r[1])
        rows = [(r[0],) + run(runner, exb, cs[r[0]], 4 * a.runs) for r in rows[:5]]
        top = max(rows, key=lambda r: r[1])
        st = run(runner, exb, pre + (sc.PRE if svc in sc.SERVICES else []) + ["stress"], 4 * a.runs)
        ratio = st[0] / top[1]
        print(f"{svc}\t{top[0]}\t{top[1]:.1f}\t{top[2]}\t{st[0]:.1f}\t{st[1]}\t{ratio:.2f}")
        if ratio < 0.9:
            bad.append(svc)
    if bad:
        print("stress() below the costliest candidate: " + " ".join(bad))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
