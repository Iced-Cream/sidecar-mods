# SPDX-License-Identifier: GPL-3.0-or-later
"""The reference cases of GRANULAR, CHOP, MULTISAMPLE and LIVE IN (port plan WP1.1): core/tests/demo/
render_refs_sampled.h of the render tool, case for case, as run_service lines.

    cases(service, refs)    [(reference name, frames, case lines, channels compared)], as check_refs.cases

The audio the references were rendered from is kept beside them: REFS/inputs has the card's samples, the live inputs
and each case's slice map or instrument as numbers. What the control service would tell a voice (pool slots, maps,
instruments) is sent here in its place, in the messages each service's head describes.
"""
import struct
import wave
from pathlib import Path


def report(frame, p, note=None, vel=100):
    """A 0x04 (note given) or 0x03 report; the render tool pads P1..P16 with 0."""
    p = list(p) + [0] * (16 - len(p))
    lines = [f"param {frame} {k} {int(x) * 128 + (int((x - int(x)) * 128) & 127)}" for k, x in enumerate(p)]
    if note is not None:
        lines.append(f"trig {frame} {note} {vel}")
    return lines


PRE = ["param 0 16 16383"]
SAMPLES = ("mono", "stereo", "steps", "steps_st", "tone")   # the project's rows A001..A005, in pool slots 1..5


def u14(v):
    return bytes([v & 127, v >> 7 & 127])


def frames_of(path):
    """A 16-bit WAV's frames."""
    with wave.open(str(path), "rb") as w:
        return w.getnframes()


def sample_rows(refs, names=SAMPLES):
    """The samples in the pool stand-in, and LIBRARY's answer where each row is ('S' 'S')."""
    out = []
    for name in names:
        row = SAMPLES.index(name) + 1
        path = Path(refs) / "inputs" / f"{name}.wav"
        n = frames_of(path)
        told = b"SS" + u14(row) + u14(row) + bytes(n >> (7 * i) & 127 for i in range(5))
        out += [f"pool {row} {path}", f"msg 0 {told.hex()}"]
    return out


def row_h(r):
    """Bank H's row r as P1 (the live inputs, PAD, BELLS)."""
    return r + 0.875


def granular(refs):
    d = Path(refs) / "inputs"
    pad, bells = row_h(11), row_h(12)
    out = []
    for name, note, frames, off, st, p in [
            ("pad", 60, 36000, 24000, False, [pad, 30, 20, 64, 64, 0, 0, 0, 20, 40, 0, 0]),
            ("bells_tri", 67, 36000, 24000, False, [bells, 5, 40, 50, 100, 64, 64, 40, 0, 50, 0, 0]),
            ("cap_tukey", 57, 36000, 24000, False, [pad, 64, 60, 120, 127, 20, 30, 70, 0, 60, 30, 0]),
            ("card_perc", 55, 36000, 24000, False, [1, 10, 10, 70, 70, 0, 0, 120, 0, 40, 60, 0]),
            ("card_freeze", 60, 36000, 24000, False, [1, 40, 0, 64, 80, 0, 20, 0, 10, 40, 127, 0]),
            ("card_stereo_trk", 60, 36000, 24000, False, [2, 20, 20, 64, 80, 10, 20, 0, 10, 40, 20, 0]),
            ("card_stereo_pre", 60, 36000, 24000, True, [2, 20, 50, 64, 80, 10, 20, 0, 10, 40, 20, 0]),
            ("pad_pre", 60, 36000, 24000, True, [pad, 20, 70, 60, 90, 0, 0, 0, 10, 40, 0, 0]),
            ("chord", 48, 36000, 24000, False, [pad, 30, 20, 64, 70, 0, 0, 0, 20, 40, 0, 0, 7, 1, 1, 5]),
            ("anim_free", 60, 72000, 60000, False, [1, 40, 10, 60, 80, 0, 0, 0, 10, 40, 60, 100]),
            ("anim_clock", 60, 72000, 60000, False, [1, 40, 10, 60, 80, 0, 0, 0, 10, 40, 60, 100])]:
        lines = sample_rows(refs) + (PRE if st else []) + report(0, p) + report(0, p, note) + [f"release {off} {note}"]
        if name == "anim_clock":
            lines.append("clock 1 1250")
        out.append((f"machines/granular_{name}", frames, lines, 2 if st else 1))
    # new trigs over ringing notes, two source switches (the old grains fade), a steal, WID 100
    a = [pad, 30, 40, 64, 90, 0, 20, 0, 0, 90, 0, 0]
    b, c = [bells] + a[1:], [1] + a[1:]
    lines = sample_rows(refs) + PRE + ["param 0 17 12800"] + report(0, a) + report(0, a, 60) + report(9000, b, 64, 60)
    for k in range(8):
        lines += report(12000 + 1200 * k, b, 60 + k, 90)
    out.append(("machines/granular_switch", 48000, lines + report(24000, c) + ["release 30000 67"], 2))
    live = [f"in {(c + 2) % 12} {d / 'live12.wav'} {c}" for c in range(12)]   # port 0 is the stream's channel 10, AUDIO IN L
    for name, st, p in [
            ("live_in", False, [row_h(1), 0, 10, 40, 80, 0, 0, 0, 5, 40, 0, 0]),
            ("live_main_back", False, [row_h(2), 60, 30, 40, 80, 20, 30, 0, 5, 40, 0, 0]),
            ("live_stem_fb", True, [row_h(5), 5, 30, 40, 80, 0, 0, 0, 5, 40, 90, 0])]:
        lines = live + (PRE if st else []) + report(0, p) + report(12000, p, 62) + ["release 60000 62"]
        out.append((f"machines/granular_{name}", 72000, lines, 2 if st else 1))
    # the ring frozen, thawed, then another live source
    p = [row_h(1), 10, 20, 40, 80, 0, 0, 0, 5, 40, 0, 0]
    z, s = list(p), [row_h(6)] + p[1:]
    z[10] = 124
    lines = live + report(0, p) + report(12000, p, 60) + report(24000, z) + report(40800, p) + report(52800, s)
    out.append(("machines/granular_live_freeze", 72000, lines + ["release 66000 60"], 1))
    return out


def read_map(path):
    """REFS/inputs/CASE.map.txt: a row a slice, slicemap.h Slice's fields."""
    return [[int(x) for x in ln.split()] for ln in path.read_text().splitlines() if ln and ln[0] != "#"]


def no_map(row, at=0):
    """LIBRARY's word that a row has no slice map: GRID 16."""
    return [f"msg {at} {(b'CK' + struct.pack('<HIB', row, 0, 0)).hex()}"]


def chop_map(slices, row, frames, at=0, alts=(), id=1):
    """A slice map as LIBRARY sends it: 'C' 'B', 'C' 'S', 'C' 'E'. alts: (pool slot, frames)."""
    out = [b"CB" + struct.pack("<HBBIB", row, len(slices), len(alts), frames, 0) + b"".join(struct.pack("<HI", *a) for a in alts)]
    for k in range(0, len(slices), 40):
        part = slices[k:k + 40]
        out.append(b"CS" + struct.pack("<HBB", row, k, len(part)) +
                   b"".join(struct.pack("<IIbbbBHHBBhBBBBHBbBB", *s) for s in part))
    return [f"msg {at} {m.hex()}" for m in out + [b"CE" + struct.pack("<HI", row, id)]]


def chop(refs):
    d = Path(refs) / "inputs"

    def par(src=3, **knobs):   # P1 SRC .. P16 LOOP
        p = [src, 0, 64, 0, 0, 0, 64, 100, 0, 0, 0, 0, 0, 0, 0, 0]
        for k, v in knobs.items():
            p[int(k[1:]) - 1] = v
        return p

    def slc(k):   # P2 for slice k
        return 2 * k + 1

    out = []

    def case(name, p, frames, events, st=False):   # events: (frame, note, velocity, P) a trig, (frame,) a note-off
        path = d / f"chop_{name}.map.txt"
        lines = sample_rows(refs, ("steps", "steps_st"))
        if path.exists():
            lines += chop_map(read_map(path), p[0], frames_of(d / ("steps.wav" if p[0] == 3 else "steps_st.wav")))
        else:
            lines += no_map(p[0])
        lines += (PRE if st else []) + report(0, p)
        for e in events:
            lines += [f"release {e[0]} 60"] if len(e) == 1 else report(e[0], e[3] if len(e) > 3 else p, e[1], e[2])
        out.append((f"machines/chop_{name}", frames, lines, 2 if st else 1))

    p = par(p2=slc(5))
    q, u = par(p2=slc(12)), par(p3=80)
    case("grid", p, 36000, [(0, 60, 100), (6000, 63, 40), (12000, 68, 127, q), (18000, 50, 100, u), (27000, 60, 1, q)])
    one = slc(1)
    for name, p, frames, off, st in [
            ("stutter", par(p2=one, p9=40, p10=60), 36000, None, False),
            ("tape_stop", par(p2=one, p11=84, p12=90), 36000, None, False),
            ("tape_spin", par(p2=one, p11=120, p12=80, p3=60), 36000, None, False),
            ("atk_dec_rev", par(p2=one, p13=40, p14=70, p15=120), 36000, None, False),
            ("loop_fwd", par(p2=one, p16=80, p3=100), 60000, 48000, False),
            ("loop_ping_rev", par(p2=one, p16=120, p15=120, p3=90), 60000, 48000, False),
            ("morph", par(p2=one, p4=50), 36000, None, False),
            ("morph_rev_441", par(4, p2=one, p4=90, p15=120), 36000, None, False),
            ("stereo_pre", par(4, p2=one, p4=30, p7=127), 36000, None, True)]:
        case(name, p, frames, [(0, 60, 100)] + ([(off,)] if off else []), st)
    case("shuffle_nbr", par(p5=37, p6=90), 48000, [(3000 * k, 60 + k, 100) for k in range(16)])
    case("map", par(), 84000, [(0, 60, 100), (2400, 61, 100), (4800, 62, 100), (9600, 63, 100), (27600,), (36000, 64, 100),
                               (39600, 64, 60), (42000,), (45600,), (48000, 65, 100), (57600, 66, 100), (61200, 66, 100),
                               (66000, 67, 100)])
    case("steal", par(p14=100), 24000, [(600 * k, 60 + k, 100) for k in range(10)])
    # the sequencer's lane: a note is its slice, released by its own note-off
    lines = sample_rows(refs, ("steps",)) + chop_map(read_map(d / "chop_lane.map.txt"), 3, frames_of(d / "steps.wav"))
    lines += ["param 0 17 16383"] + report(0, par())
    lines += ["trig 0 0 100", "trig 0 5 100", "trig 48 9 100", "release 9600 5", "trig 12000 18 100", "trig 12000 3 100",
              "release 24000 18", "release 26400 3"]
    out.append(("machines/chop_lane", 36000, lines, 1))
    return out


UNSET = 0xFFFFFFFF


def region(sample, **fields):
    """A region's numbers, sfz.h Region's fields with their SFZ defaults, packed as 'M' 'R' has them."""
    f = dict(lokey=0, hikey=127, keycenter=60, lovel=1, hivel=127, trigger=0, loop_mode=0, transpose=0, pitch_keytrack=100,
             tune=0, volume=0, amplitude=100, pan=0, width=100, position=0, amp_veltrack=100, offset=0, end=UNSET,
             loop_start=UNSET, loop_end=UNSET, seq_length=1, seq_position=1, lorand=0, hirand=1, attack=0, hold=0, decay=0,
             sustain=100, release=0.001)
    f.update(fields)
    v = [f[k] for k in ("lokey", "hikey", "keycenter", "lovel", "hivel", "trigger", "loop_mode")]
    w = [f[k] for k in ("transpose", "pitch_keytrack", "seq_length", "seq_position")]
    x = [f[k] for k in ("offset", "end", "loop_start", "loop_end")]
    y = [f[k] for k in ("tune", "volume", "amplitude", "pan", "width", "position", "amp_veltrack", "lorand", "hirand", "attack",
                        "hold", "decay", "sustain", "release")]
    return struct.pack("<H8BhhHHHIIII14f", sample, *v, 0, *w, 0, *x, *y)


def instrument(row, samples, regions, at=0):
    """An instrument as the control service sends it: 'M' 'B', 'S', 'R', 'E'. samples: (pool slot, frames, loop start, end)."""
    out = [b"MB" + struct.pack("<HHH", row, len(regions), len(samples)),
           b"MS" + struct.pack("<HHH", row, 0, len(samples)) + b"".join(struct.pack("<HIII", *x) for x in samples)]
    out += [b"MR" + struct.pack("<HHH", row, k, len(regions[k:k + 44])) + b"".join(regions[k:k + 44])
            for k in range(0, len(regions), 44)]
    return [f"msg {at} {m.hex()}" for m in out + [b"ME" + struct.pack("<H", row)]]


def sfz(path, row, refs):
    """REFS/inputs/NAME.sfz.txt (a sample's name, then the fields its first line names) as 'M' messages."""
    lines = path.read_text().splitlines()
    fields = lines[0].split()[2:]
    regions = []
    for ln in lines[1:]:
        v = ln.split()
        regions.append((v[0], {k: float(x) if "." in x or "e" in x else int(x) for k, x in zip(fields, v[1:])}))
    names = list(dict.fromkeys(name for name, _ in regions))
    samples = []
    for name in names:
        loop = (UNSET, UNSET)
        for n, f in regions:   # the files have no loop of their own: the first region's with a loop_end (plan_sample)
            if n == name and f["loop_end"] != UNSET:
                loop = (f["offset"] if f["loop_start"] == UNSET else f["loop_start"], f["loop_end"])
                break
        samples.append((SAMPLES.index(name) + 1, frames_of(Path(refs) / "inputs" / f"{name}.wav"), *loop))
    return instrument(row, samples, [region(names.index(n), **f) for n, f in regions])


def msamp(refs):
    d = Path(refs) / "inputs"
    names = ["zones", "env", "robin", "release", "image"]
    out = []

    def case(name, inst, knobs, frames, events, st=False):   # events: (frame, note, velocity) a trig, (frame,) a note-off
        row = names.index(inst) + 1
        p = [row, 127, 100, 0, 64, 64, 64, 64, 64, 64, 0, 0, 0, 0, 0, 0]
        for k, v in knobs.items():
            p[k - 1] = v
        lines = sample_rows(refs) + sfz(d / f"{inst}.sfz.txt", row, refs) + (PRE if st else []) + report(0, p)
        for e in events:
            lines += [f"release {e[0]} 60"] if len(e) == 1 else report(e[0], p, e[1], e[2])
        out.append((f"machines/msamp_{name}", frames, lines, 2 if st else 1))

    case("zones", "zones", {}, 60000, [(0, 50, 100), (12000, 60, 60), (24000, 58, 110), (36000, 74, 100), (48000,)])
    case("env", "env", {}, 48000, [(0, 60, 100), (24000,)])
    case("env_knobs", "env", {2: 60, 3: 80, 5: 90, 6: 40, 7: 100, 8: 90, 9: 67, 10: 80}, 48000, [(0, 57, 50), (24000,)])
    case("robin", "robin", {}, 48000, [(0, 60, 100), (6000, 60, 100), (12000, 62, 100), (18000, 60, 100), (24000, 65, 100),
                                       (30000, 60, 100), (36000,)])
    case("release", "release", {4: 127}, 48000, [(0, 60, 90), (12000,), (24000, 64, 100), (36000,)])
    case("chord", "zones", {12: 100, 13: 1, 15: 1, 16: 6}, 48000, [(0, 45, 100), (18000, 43, 127), (36000,)])
    case("image_pre", "image", {}, 36000, [(0, 60, 100), (24000,)], True)
    case("image_trk", "image", {11: 20, 12: 60}, 36000, [(0, 60, 100), (24000,)])
    case("steal", "env", {8: 127}, 36000, [(1200 * k, 48 + k, 100) for k in range(20)] + [(26400,)])
    return out


def livein(refs):
    d = Path(refs) / "inputs"
    b, hot, loop = (d / "in_bursts.wav", 48000), (d / "in_hot.wav", 48000), (d / "in_loop.wav", 180000)
    cs = [
        ("l", b, False, [0, 64, 0, 0, 0, 0, 64, 127, 40], False),
        ("r_gain", b, False, [40, 80, 0, 0, 0, 0, 64, 127, 40], False),
        ("mono_gate", b, False, [70, 64, 90, 30, 0, 0, 64, 127, 40], False),
        ("stereo_pre", b, True, [120, 70, 60, 10, 0, 0, 64, 127, 40], False),
        ("stereo_trk", b, False, [120, 50, 0, 0, 0, 0, 64, 127, 40], False),
        ("trig_adsr", hot, True, [120, 50, 0, 0, 100, 40, 50, 70, 45], True),
        ("trig_oneshot", hot, False, [0, 50, 0, 0, 100, 0, 40, 0, 45], True),
        ("limit", hot, True, [120, 110, 0, 0, 0, 0, 64, 127, 40], False),
        ("guard", loop, False, [0, 64, 0, 0, 0, 0, 64, 127, 40], False),
    ]
    out = []
    for name, (path, frames), st, p, trigs in cs:
        lines = [f"in 0 {path} 0", f"in 1 {path} 1"] + (PRE if st else []) + report(0, p)
        for k in range(4 if trigs else 0):
            lines += report(6000 + 9600 * k, p, 60) + [f"release {12000 + 9600 * k} 60"]
        out.append((f"machines/livein_{name}", frames, lines, 2 if st else 1))
    return out


SERVICES = {"chop": chop, "granular": granular, "livein": livein, "msamp": msamp}


def cases(service, refs):
    return SERVICES[service](refs)
