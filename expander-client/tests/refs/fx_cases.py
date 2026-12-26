# SPDX-License-Identifier: GPL-3.0-or-later
"""The cases of check_fx.py: what each effect service plays, and which of upstream's renders it must equal. See README.md.

A case is written once, in the service's parameter numbers. For the WP0.1 references the stimulus is that tool's; for the
others (`more`) the same lines go through upstream's code (check_fx.py --write-cases, then render_fx_refs)."""
import array
import struct

# Upstream's TYPE ids (core/fx/insert.h) and default P1..P4 (its kLabels), PUMP's and DUCK's S1..S6 (core/fx/insert.cpp)
FILTER, CRUSH, DRIVE, EQ, COMP, DELAY, TREMOLO, RINGMOD, AMP, SAT, CHORUS, COMB, SPACE, RINGS, CLOUD, HALO = range(1, 17)
DEFAULTS = {FILTER: (80, 20, 0, 0), CRUSH: (40, 80, 0, 127), DRIVE: (50, 0, 30, 127), EQ: (64, 64, 64, 64), COMP: (50, 60, 40, 20),
            DELAY: (90, 40, 30, 64), TREMOLO: (64, 90, 0, 0), RINGMOD: (64, 0, 0, 127), AMP: (0, 64, 64, 109), SAT: (0, 40, 64, 127),
            CHORUS: (50, 90, 40, 0), COMB: (40, 30, 40, 20), SPACE: (40, 50, 0, 20), RINGS: (50, 0, 80, 60), CLOUD: (0, 70, 40, 30),
            HALO: (70, 30, 60, 0)}
PUMP, DUCK = 1, 2
SC_DEFAULTS = {PUMP: (90, 0, 20, 60, 40, 50), DUCK: (50, 70, 10, 50, 0, 0)}
AINL, AINLR = 12, 14
# The send FX's own ids (core/fx/send_fx.h)
S_CHORUS, S_COMB, S_TAPE, S_RINGS, S_CLOUD, S_STUTTER, S_CRUSH, S_RINGMOD, S_HALO = 1, 2, 5, 6, 8, 15, 16, 17, 18


class Case:
    """One render. inputs: {port: where its signal is}, "more:NAME" a file of --more's inputs/, "ref:NAME:CHANNEL" a WP0.1
    render. outs: the output ports the reference's channels are, of nout. late / ref_late: frames the service's / the
    reference's output trails the input; skip: frames after that not compared. gain: the reference is after kVoiceGain.
    up: the lines upstream's side plays, where they differ. eight: the reference is a sum of eight tracks (Eight)."""

    eight = None

    def __init__(self, service, name, frames, lines, inputs, outs, nout, skip=0, late=0, ref_late=0, more=False, gain=False,
                 up=None, ref=None):
        self.service, self.name, self.frames, self.lines, self.inputs = service, name, frames, lines, inputs
        self.outs, self.nout, self.skip, self.late, self.ref_late = outs, nout, skip, late, ref_late
        self.rows = name.startswith("insert/")                  # upstream's chain ends in an int16 row
        self.more, self.gain, self.up, self.ref = more, gain, up, ref or name   # ref: the reference's own name


def par(at, *values, frame=0):
    return [f"param {frame} {at + k} {v}" for k, v in enumerate(values)]


def slot(at, t, p=None, frame=0, mix=None):
    """A slot's TYPE and P1..P4 (its defaults) from parameter `at`."""
    return par(at, t, *(p or DEFAULTS[t]), *([] if mix is None else [mix]), frame=frame)


# ---- INSERT: WP0.1's 19 (a PLAITS saw through slot A, mono)
INSERTS = [("filter", FILTER, (40, 90, 30, 70)), ("crush", CRUSH, (20, 100, 64, 64)), ("drive", DRIVE, (90, 40, 70, 64)),
           ("eq", EQ, (100, 30, 100, 50)), ("comp", COMP, (30, 100, 90, 64)), ("delay", DELAY, (80, 90, 40, 100)),
           ("tremolo", TREMOLO, (100, 100, 30, 80)), ("ringmod", RINGMOD, (80, 40, 90, 64)), ("sat", SAT, (90, 64, 64, 64))]


def insert_refs(service):
    def case(name, lines):
        return Case(service, f"insert/{name}", 72000, lines, {0: "more:voice"}, [0], 2, gain=True)
    out = [case("dry", [])]
    for name, t, moved in INSERTS:
        out += [case(f"{name}_default", slot(0, t)), case(f"{name}_moved", slot(0, t, moved))]
    return out


# ---- SEND FX: WP0.1's 18 (default knobs on PRE, moved ones on POST)
SENDS = [("chorus", S_CHORUS), ("comb", S_COMB), ("tape", S_TAPE), ("rings", S_RINGS), ("cloudseed", S_CLOUD), ("stutter", S_STUTTER),
         ("crush", S_CRUSH), ("ringmod", S_RINGMOD), ("halo", S_HALO)]


def sendfx_refs(service):
    out = []
    for name, t in SENDS:
        ins = {1: "more:stim"} if t == S_STUTTER else {0: "more:bus"}
        out.append(Case(service, f"send/{name}_default_pre", 192000, par(0, t, 0, 64, 64, 64, 64), ins, [0, 1], 4))
        out.append(Case(service, f"send/{name}_moved_post", 192000, par(0, t, 100, 100, 30, 90, 60), ins, [2, 3], 4))
    return out


# ---- MASTER: WP0.1's 23, renders of master::render alone: the service's own limiter trails it by 48 frames, and its fade in
# (the limiter's 48 + 240, then the chain's 480) is not compared
LOOK, FADE_IN = 48, 48 + 240 + 480 + 12
M_EQ, M_SC1, M_SC2, M_BYP, M_SRC, M_LEV, M_TRIM, M_PAN, M_OFF, M_KNOWN = 28, 32, 41, 50, 51, 52, 53, 54, 62, 63


def master_refs(service):
    ins = {0: "ref:master/off:0", 1: "ref:master/off:1"}

    def case(name, lines, wet=True, frames=144000):
        return Case(service, f"master/{name}", frames, lines, ins, [0, 1], 4, FADE_IN if wet else 0, LOOK if wet else 0)
    out = [case("off", [], False)]
    out += [case(f"slot1_{name}", slot(0, t)) for name, t, _ in INSERTS]
    if service == "masterfx":
        out += [case(f"slot1_{name}_mix90", slot(0, t, mix=90)) for name, t in
                (("chorus", CHORUS), ("comb", COMB), ("space", SPACE), ("rings", RINGS), ("cloud", CLOUD), ("halo", HALO))]
    for name, k, v in (("hpf", 0, 40), ("lpf", 1, 60), ("low", 2, 90), ("high", 3, 30)):
        out.append(case(f"peq_{name}_{v}", par(M_EQ + k, v)))
        if name == "low":   # the boosted kick meets the limiter, which that render has not: from its release on (more: path_peq_low)
            out[-1].skip = 9600
    out += [case(f"drive_lev{v}", slot(0, DRIVE) + par(M_LEV, v)) for v in (50, 127)]
    # bypassed, the Pi sends what came in (WP0.1's drive_bypassed is the chain running on behind that); and again after it played
    for name, lines, skip in (("drive_bypassed", par(M_BYP, 1), 0), ("drive_bypassed_later", par(M_BYP, 1, frame=48000), 49200)):
        out.append(case(name, slot(0, DRIVE) + lines, False))
        out[-1].ref, out[-1].skip = "master/off", skip
    return out


# ---- WP4.1's own references: upstream's code over the same lines (render_fx_refs; the project's wp4.1 files)

# AMP's captures: upstream's synthetic weights (core/fx/amp.cpp synthetic_weights) in the messages of fx/amp_svc.h. A capture
# plays WARM frames after its message; upstream's side picks the same one by P1 (0 weights 1, 127 weights 2), at once
WEIGHTS, WARM = 1871, 529 * 12


def capture(frame, slot_no, seed):
    x, w = (seed * 2654435761 + 12345) & 0xFFFFFFFF, []
    scale = struct.unpack("<f", struct.pack("<f", 0.35))[0]
    for _ in range(WEIGHTS):
        x = (x * 1664525 + 1013904223) & 0xFFFFFFFF
        w.append(((x >> 8) / 8388608.0 - 1.0) * scale)
    w[-1] = 0.6
    raw, out = struct.pack(f"<{WEIGHTS}f", *w), []
    for at in range(0, WEIGHTS, 255):
        out.append(f"msg {frame} " + (struct.pack("<BBH", 2, 0, at) + raw[4 * at:4 * (at + 255)]).hex())
    return out + [f"msg {frame} 03{slot_no:02x}"]


def ordered(lines):
    return sorted(lines, key=lambda ln: int(ln.split()[1]))


def trigs(*frames, note=0):
    return [f"trig {f} {note} 100" for f in frames]


HITS = range(0, 72000, 12000)          # key.f32's
TONES = {0: "more:tone_l", 1: "more:tone_r"}


def moves(at, n, every, knobs, seed=1):
    """n knob moves from frame 6000 on, `every` frames apart: each a knob of `knobs` (parameters from `at`) and a value."""
    out, x = [], seed
    for i in range(n):
        x = (x * 1103515245 + 12345) & 0x7FFFFFFF
        out += par(at + knobs[(x >> 8) % len(knobs)], (x >> 16) % 128, frame=6000 + i * every)
    return out


def chain_changes(at):
    """Both slots' TYPEs changing with their knobs moving, then off again: the fades, the DELAY line, the smoothing."""
    lines = slot(at, FILTER) + slot(at + 6, DELAY)
    for i, (a, b) in enumerate(((CRUSH, COMP), (DELAY, SAT), (RINGMOD, EQ), (TREMOLO, DRIVE), (0, 0))):
        f = 12000 * (i + 1)
        lines += slot(at, a, frame=f) if a else par(at, 0, frame=f)
        lines += slot(at + 6, b, frame=f + 6000) if b else par(at + 6, 0, frame=f)
    return ordered(lines + moves(at, 60, 600, (1, 2, 3, 4, 7, 8, 9, 10)))


def insert_more(service):
    def case(name, lines, inputs=None, frames=72000, up=None):
        return Case(service, f"insert/{name}", frames, lines, inputs or {0: "more:voice"}, [0, 1], 2, more=True, up=up)
    key = {0: "more:tone_l", 2: "more:key"}
    st = par(25, 1)
    pump = lambda src, p=SC_DEFAULTS[PUMP], mon=0: par(16, PUMP, src, *p, mon)
    duck = lambda src, p=SC_DEFAULTS[DUCK], mon=0: par(16, DUCK, src, *p, mon)
    if service == "insert":
        return [case("changes", chain_changes(0)),
                case("changes_eq", ordered(chain_changes(0) + par(12, 40, 50, 90, 30, frame=9000) + moves(12, 40, 900, (0, 1, 2, 3), 7) +
                                           par(12, 0, 0, 64, 64, frame=60000))),
                case("stereo_changes", st + chain_changes(0), TONES),
                case("mono_to_stereo", ordered(slot(0, DELAY) + slot(6, TREMOLO, (90, 90, 40, 100)) + par(12, 30, 0, 80, 64) +
                                               par(25, 1, frame=24000) + par(25, 0, frame=48000)), TONES),
                case("pump_trigs", pump(0) + trigs(*HITS), key),
                case("pump_moved", pump(0, (60, 40, 60, 90, 100, 50)) + trigs(*HITS, 30000, 31200), key),
                case("pump_onset", pump(AINL), key),
                case("duck", duck(AINL), key),
                case("duck_band", duck(AINL, (90, 110, 40, 80, 50, 30)), key),
                case("duck_monitor", ordered(duck(AINL, (90, 110, 40, 80, 20, 60)) + par(24, 1, frame=24000) + par(24, 0, frame=48000)), key),
                case("duck_ainlr_stereo", st + duck(AINLR, (80, 90, 30, 60, 0, 90)), {**TONES, 2: "more:key"}),
                case("duck_moves", ordered(duck(AINL) + slot(0, SAT) + par(12, 20, 0, 64, 90) + moves(18, 50, 1200, range(6), 5) +
                                           par(16, PUMP, frame=36000) + par(16, 0, frame=66000)), key)]
    two = capture(0, 0, 1) + capture(24, 1, 2)
    a, b = (0, 64, 64, 109), (127, 90, 30, 100)
    return [case("amp", capture(0, 0, 1) + slot(0, AMP, a, 9600), up=slot(0, AMP, a, 9600)),
            case("amp_moved", ordered(capture(0, 0, 2) + slot(0, AMP, b, 9600) + moves(0, 40, 1200, (2, 3, 4), 3)),
                 up=ordered(slot(0, AMP, b, 9600) + moves(0, 40, 1200, (2, 3, 4), 3))),
            case("amp_two", ordered(two + slot(0, AMP, a, 14400) + slot(6, AMP, b, 14400)),
                 up=slot(0, AMP, a, 14400) + slot(6, AMP, b, 14400)),
            case("amp_change", ordered(capture(0, 0, 1) + slot(0, AMP, a, 9600) + capture(24000, 0, 2)),
                 up=slot(0, AMP, a, 9600) + par(1, 127, frame=24000 + WARM)),
            case("amp_left_and_back", ordered(capture(0, 0, 1) + slot(0, AMP, a, 9600) + slot(0, DRIVE, frame=24000) + slot(0, AMP, a, 40000)),
                 up=slot(0, AMP, a, 9600) + slot(0, DRIVE, frame=24000) + slot(0, AMP, a, 40000)),
            case("amp_stereo", ordered(st + capture(0, 0, 1) + slot(0, AMP, a, 9600) + slot(6, DELAY)), TONES,
                 up=ordered(st + slot(0, AMP, a, 9600) + slot(6, DELAY))),
            case("amp_no_capture", slot(0, AMP, (0, 100, 90, 100), 9600), up=["nocard"] + slot(0, AMP, (0, 100, 90, 100), 9600))]


def bus_more(service):
    def case(name, lines, frames=96000):
        return Case(service, f"bus/{name}", frames, lines, {**TONES, 2: "more:key"}, [0, 1], 2, more=True)
    out = [case("changes", ordered(chain_changes(0) + par(12, 30, 40, 80, 50, frame=9000)))]
    out += [case(name, slot(0, t, mix=90)) for name, t in (("chorus", CHORUS), ("comb", COMB), ("space", SPACE), ("rings", RINGS),
                                                           ("cloud", CLOUD), ("halo", HALO))]
    out.append(case("send_changes", ordered(slot(0, CHORUS, mix=70) + slot(6, RINGS, mix=100) + slot(0, COMB, frame=18000) +
                                            slot(6, DRIVE, frame=30000) + slot(6, HALO, frame=42000) + slot(0, CLOUD, frame=54000) +
                                            ["msg 72000 01"] + moves(0, 60, 1200, (1, 2, 3, 4, 5, 7, 8, 9, 10, 11), 9))))
    return out


def sendfx_more(service):
    bus = {0: "more:bus", 1: "more:stim", 2: "more:key"}

    def case(name, lines, inputs=bus, frames=192000):
        return Case(service, f"sendfx/{name}", frames, lines, inputs, [0, 1, 2, 3], 4, more=True)

    def moved(name, lines, ref, up):                       # Modulation's way to what another case's knobs give
        return Case(service, f"sendfx/{name}", 192000, lines, bus, [0, 1, 2, 3], 4, more=True, up=up, ref=ref)
    fx = lambda t, route=0, p=(64, 64, 64, 64), frame=0: par(0, t, route, *p, frame=frame)
    clock = ["clock 0 1250 1 0"]
    tones = {0: "more:tone_l", 1: "more:tone_r", 2: "more:key"}
    if service == "sendfxins":
        return [case("chorus_in_return", fx(S_COMB) + slot(10, CHORUS, mix=100)),
                case("two_in_return", ordered(fx(S_TAPE) + slot(10, HALO, mix=60) + slot(16, RINGS, mix=80) + slot(16, CLOUD, frame=90000) +
                                              ["msg 140000 01"]))]
    base_width = ordered(fx(S_COMB) + par(6, 40, 50, 80, 30) + par(6, 90, frame=60000) + par(7, 127, frame=120000))
    return [case("changes", ordered(fx(S_CHORUS) + fx(S_CLOUD, 0, (40, 90, 50, 70), 30000) + par(1, 100, frame=50000) +
                                    fx(S_RINGS, 100, frame=80000) + fx(S_CRUSH, 100, frame=100000) + par(0, 0, frame=130000) +
                                    fx(S_HALO, 0, frame=140000) + moves(0, 80, 1500, (2, 3, 4, 5), 11)), tones),
            case("sound_off", ordered(fx(S_CLOUD) + ["msg 60000 01"] + ["msg 120000 01"]), tones),
            case("base_width", base_width),
            moved("base_width_moved", ordered(fx(S_COMB) + par(6, 30, 50, 80, 30) + par(31, 127 + 10, 127 - 10) + par(6, 80, frame=60000) +
                                              par(7, 127, frame=120000)), "sendfx/base_width", base_width),
            case("return_chain", ordered(fx(S_TAPE) + slot(10, COMP) + slot(16, DELAY) + par(22, DUCK, AINL, *SC_DEFAULTS[DUCK], 0) +
                                         slot(10, SAT, frame=90000)), {**tones}),
            case("return_pump", fx(S_CLOUD) + par(22, PUMP, 0, *SC_DEFAULTS[PUMP], 0) + trigs(*range(0, 192000, 12000)), tones),
            case("space_clock", clock + fx(S_TAPE, 0, (100, 60, 30, 100))),
            case("stutter_clock", ordered(clock + fx(S_STUTTER, 0, (0, 40, 30, 20)) + par(2, 100, frame=50000) + par(2, 0, frame=120000) +
                                          par(2, 100, frame=150000)), tones),
            case("stutter_free", ordered(fx(S_STUTTER, 100, (0, 20, 90, 0)) + par(2, 100, frame=30000) + ["msg 90000 01"]), tones)]


# The Pi hands the chain to another core: what comes back is 96 frames late (its ring), the stems 60 more (theirs), the limiter's
# 48 on top on both sides; so the renders are compared at their own lateness, once every fade in is done (the stems' start and an
# AMP's TYPE at 9600 or 14400 leave the limiter and COMP a different past, which their releases forget by the frame given). Its channels are int32
PI_RING, PI_STEMS = 96, 60


def master_more(service):
    def case(name, lines, inputs=None, frames=144000, skip=2400, late=LOOK, ref_late=PI_RING + LOOK, up=None):
        return Case(service, f"path/{name}", frames, lines,
                    inputs or {0: "ref:master/off:0", 1: "ref:master/off:1", 2: "more:tone_l", 3: "more:tone_r", 12: "more:key", 13: "more:key"},
                    [0, 1, 2, 3], 4, skip, late, ref_late, more=True, up=up)
    stems = {4 + k: "more:" + ("tone_l", "tone_r", "key", "stim")[k % 4] for k in range(8)}
    mix = par(M_SRC, 1) + par(M_TRIM, 12) + par(M_PAN, 0, 20, 64, 90, 127, 64, 30, 100) + par(M_OFF, 0b11101111) + par(M_KNOWN, 1)
    if service == "masteramp":
        pair = [f"param 0 6 1"]
        return [case("amp_pair", ordered(pair + capture(0, 0, 1) + slot(0, AMP, frame=9600)), skip=28800, up=pair + slot(0, AMP, frame=9600)),
                case("amp_two", ordered(capture(0, 1, 1) + capture(24, 2, 2) + slot(7, AMP, frame=14400) + slot(14, AMP, (127, 80, 90, 100), 14400)), skip=19200,
                     up=slot(7, AMP, frame=14400) + slot(14, AMP, (127, 80, 90, 100), 14400))]
    if service == "masterfx":
        return [case("four_sends", slot(0, CHORUS, mix=60) + slot(7, RINGS, mix=50) + slot(14, CLOUD, mix=70) + slot(21, SPACE, mix=40)),
                case("send_changes", ordered(slot(0, COMP) + slot(7, HALO, mix=80) + slot(14, COMB, mix=60) + slot(7, CLOUD, frame=40000) +
                                             slot(0, CHORUS, mix=90, frame=60000) + slot(14, DRIVE, frame=80000) + ["msg 100000 01"]))]
    return [case("peq_low", par(M_EQ + 2, 90)),
            case("four", ordered(slot(0, EQ, (90, 40, 80, 60)) + slot(7, COMP) + slot(14, TREMOLO) + slot(21, SAT) + par(M_EQ, 20, 20, 70, 80) +
                                 moves(0, 80, 1200, (1, 2, 3, 4, 8, 9, 10, 11, 15, 16, 17, 18, 22, 23, 24, 25), 13))),
            case("type_changes", ordered(slot(0, FILTER) + slot(7, DRIVE, frame=20000) + slot(14, DELAY, frame=30000) + slot(0, CRUSH, frame=50000) +
                                         par(7, 0, frame=70000) + slot(21, RINGMOD, frame=90000) + par(M_LEV, 60, frame=100000))),
            case("loud", slot(0, DRIVE, (100, 0, 30, 127)) + par(M_LEV, 127)),
            case("pump_m1", par(M_SC1, PUMP, 0, *SC_DEFAULTS[PUMP], 0) + trigs(*range(0, 144000, 12000))),
            case("duck_m2", par(M_SC2, DUCK, AINL, *SC_DEFAULTS[DUCK], 0)),
            case("stems", mix, stems, skip=19200, ref_late=PI_STEMS + LOOK),
            case("stems_chain", mix + slot(0, COMP), stems, skip=48000, ref_late=PI_STEMS + PI_RING + LOOK),
            case("stems_moves", ordered(mix + moves(M_PAN, 60, 1500, range(8), 17) + par(M_OFF, 0b00010001, frame=60000) + par(M_KNOWN, 0, frame=90000) +
                                        par(M_TRIM, 0, frame=110000)), stems, skip=19200, ref_late=PI_STEMS + LOOK)]


# ---- TRACK OUT (WP4.3). Its values are x 128
T_LEV, T_PAN, T_WID = range(3)


class Eight:
    """WP0.1's out/ renders: eight tracks through the output stage at once, onto their own channels ("trksum"), the PRE or the
    POST pair. The pair as sent is the box return's (its trim, tenths of a dB, and its limit), so the check puts that on the sum."""

    def __init__(self, tracks, values, gain, ceiling=None, trim=0):
        self.tracks, self.values, self.ceiling, self.trim = tracks, values, ceiling, trim
        self.gain = gain                                   # the most a track is raised by, LEV and PAN, before the trim


def track(lev=100, pan=64, wid=64, frame=0):
    return par(0, lev * 128, pan * 128, wid * 128, frame=frame)


def trackout_refs(service):
    trk, pre, post = range(3)
    pans, routes = (0, 20, 40, 64, 64, 90, 110, 127), (0, 1, 2, 0, 1, 2, 1, 2)

    def case(name, to, route=None, lev=100, pan=None, wid=64, trim=0):
        c = Case(service, f"out/{name}_{('trksum', 'pre', 'post')[to]}", 36000, [], {}, [0] if to == trk else [1, 2], 6,
                 skip=0 if to == trk else 384)              # (upstream comes off TRK over 8 ms at the start)
        c.eight = Eight([v for v in range(8) if (route or [to] * 8)[v] == to], [track(lev, (pan or [64] * 8)[v], wid) for v in range(8)],
                        lev / 100 * (2 ** 0.5 if pan else 1), None if to == trk else 0.5 if to == pre else 0.25, trim)
        return c
    return [case("all_trk", trk), case("all_pre", pre), case("all_post", post), case("mixed_routes", pre, routes),
            case("mixed_routes", post, routes), case("post_pans", post, pan=pans), case("post_lev127", post, lev=127),
            case("post_lev50", post, lev=50), case("post_wid0", post, wid=0), case("post_wid127", post, pan=pans, wid=127),
            case("pre_hot", pre, lev=127, trim=60), case("post_hot", post, lev=127, trim=60), case("post_trim_cut", post, trim=-60)]


def trackout_more(service):
    def case(name, lines, inputs=TONES):
        return Case(service, f"out/{name}", 72000, lines, inputs, [0, 1, 2, 3], 6, more=True)
    mono, change = {0: "more:tone_l", 1: "more:tone_l"}, {0: "more:change_l", 1: "more:change_r"}
    knobs = [ln for i in range(110) for ln in par((0, 1, 2, 1, 0, 2)[i % 6], (i * 53 + 17) % 128 * 128, frame=1200 + 612 * i)]
    sweep = [ln for i in range(1400) for ln in par(i % 3, (20 + i * 7 % 100, abs(i % 254 - 127), i * 3 % 128)[i % 3] * 128, frame=48 * i)]   # LFOs' pace
    return [case("stereo", track()), case("stereo_set", track(110, 30, 100)), case("stereo_moves", track() + knobs),
            case("mono_moves", track() + knobs, mono), case("stereo_lfo", sweep), case("mono_lfo", sweep, mono),
            case("mono_stereo_mono", track(100, 100, 90), change), case("lev0", track(0) + track(100, frame=24000) + track(0, frame=48000)),
            case("hot", track(127, 20, 127), {0: "more:hot_l", 1: "more:hot_r"})]


REFS = {"insert": (insert_refs, insert_more), "insertamp": (insert_refs, insert_more), "insertbus": (None, bus_more),
        "sendfx": (sendfx_refs, sendfx_more), "sendfxins": (sendfx_refs, sendfx_more),
        "master": (master_refs, master_more), "masteramp": (master_refs, master_more), "masterfx": (master_refs, master_more),
        "trackout": (trackout_refs, trackout_more)}


def cases(service):
    return [c for f in REFS.get(service, ()) if f for c in f(service)]


def write(out):
    """Every `more` case as a file render_fx_refs reads: OUT/<name>.txt (its inputs: files of OUT/inputs/, and the WP0.1 ones a
    path below OUT/refs)."""
    for c in (c for s in REFS for c in cases(s) if c.more):
        p = out / f"{c.name}.txt"
        p.parent.mkdir(parents=True, exist_ok=True)
        lines = [f"frames {c.frames}"]
        for port, src in c.inputs.items():
            where, name = src.split(":", 1)
            lines.append(f"in {port} inputs/{name if where == 'more' else name.replace('/', '_').replace(':', '_')}.f32")
        p.write_text("\n".join(lines + (c.lines if c.up is None else c.up)) + "\n")
    return 0
