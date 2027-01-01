#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""What the Play service does that has no counterpart in upstream's sequencer to compare with (check_play.py has that):
pads and trigs, its messages to the mod, the render instances a track was granted, its records, and the MIDI machine. Each check runs a small
case through run_play and says what must come out.

  check_service.py [--build ../../services/build] [--target host|aarch64]
"""
import argparse
import os
import re
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
opt = None
failed = 0


def run(case, *options):
    with tempfile.NamedTemporaryFile("w", suffix=".case") as f:
        f.write(case)
        f.flush()
        cmd = ([] if opt.target == "host" else ["qemu-aarch64-static"]) + [
            f"{opt.build}/{opt.target}/run_play", f"{opt.build}/{opt.target}/play.exb", f.name, *options]
        r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"run_play: {r.returncode}\n{r.stderr}")
    return [l.split() for l in r.stdout.splitlines()]


def ons(log, at=""):
    return [(int(w[0]), int(w[3]), int(w[4]), w[5]) for w in log if w[1] == "on" and w[5].startswith("@" + at)]


def offs(log, at=""):
    return [(int(w[0]), int(w[3]), w[4]) for w in log if w[1] == "off" and w[4].startswith("@" + at)]


def tells(log, op):
    return [(int(w[0]), [int(x, 16) for x in w[3:]]) for w in log if w[1] == "tell" and w[2] == op]


def check(what, ok, got=None):
    global failed
    print(f"{'ok  ' if ok else 'FAIL'} {what}")
    if not ok:
        failed += 1
        print(f"     got {got}")


def pads():
    head = "machine 2 0x4a\nmachine 1 0x00\nframes 96000\n"
    log = run(head + "4800 note 2 60 100\n4848 note 2 64 90\n4896 note 2 67 80\n9600 note 2 60 0\n9600 note 2 64 0\n9600 note 2 67 0\n")
    check("three pads on 6-OP FM play three notes together", [o[1:3] for o in ons(log, "2.")] == [(60, 100), (64, 90), (67, 80)] and
          len({o[3] for o in ons(log, "2.")}) == 3 and [o[1] for o in offs(log, "2.")] == [60, 64, 67], log)
    check("... and are written back to the Rytm as its chord: track 2, C MAJ, 3 notes",
          [b for _, b in tells(log, "28")] == [[1, 1, 60, 1, 0, 0, 3]], tells(log, "28"))
    check("... within a pass and a block of the pad", 4800 < ons(log, "2.")[0][0] <= 4800 + 24, ons(log))
    for name, code in ("6-OP FM", 0x4a), ("MULTISAMPLE", 0x32), ("GRANULAR", 0x3a):
        log = run(f"machine 2 {code:#x}\nframes 96000\n4800 note 2 60 100\n4848 note 2 64 90\n4896 note 2 67 80\n"
                  "9600 note 2 60 0\n9600 note 2 64 0\n9600 note 2 67 0\n")
        chd = [(int(w[0]), float(w[4])) for w in log if w[1] == "param" and w[3] == "12" and w[5] == "@2.0"]
        played = [o[0] for o in ons(log, "2.")]
        check(f"{name}: a hand's notes come without the sound's own CHD, and the Rytm's next trig has it again",
              len(played) == 3 and len(chd) > 1 and chd[0][1] == 0 and chd[0][0] <= played[0] and chd[-1][1] == 64 and
              played[-1] <= chd[-1][0] < played[-1] + 4800, (played, chd))
    log = run(head + "4800 note 1 60 100\n9600 note 1 64 90\n9600 note 1 60 0\n14400 note 1 64 0\n")
    check("pads on PLAITS are mono: the second takes the first one's instance, and its late off ends nothing",
          [o[1:] for o in ons(log, "1.")] == [(60, 100, "@1.0"), (64, 90, "@1.0")] and [o[1] for o in offs(log, "1.")] == [64], log)
    check("... and a melody is no chord", not tells(log, "28"), tells(log, "28"))
    log = run(head + "4800 note 2 60 100\n5040 note 2 64 90\n5040 note 2 60 0\n5280 note 2 67 80\n5280 note 2 64 0\n19200 note 2 67 0\n")
    check("the Rytm's mono pads: an off that comes with the next on keeps its note until the last pad lifts",
          [o[1] for o in ons(log, "2.")] == [60, 64, 67] and sorted(o[1] for o in offs(log, "2.")) == [60, 64, 67] and
          min(o[0] for o in offs(log, "2.")) >= 19200, log)


def written():
    head = "machine 2 0x4a\nframes 24000\n"
    said = [" ".join(w[2:]) for w in run(head + "4800 written 2 6 0\n9600 written 2 0 1\n14400 written 2 6 2\n19200 written 2 0 3\n")
            if w[1] == "log" and "chord" in w]
    check("the Rytm's answer to a chord is logged", said == [
        "chord write-back track 2 step 6: ok", "chord write-back track 2: no recent step",
        "chord write-back track 2 step 6: lock slots full", "chord write-back track 2: not recording, or no chord on its machine"], said)


def trigs():
    head = "machine 2 0x4a\nmachine 1 0x00\nframes 48000\n"
    log = run(head + "4800 trig 1 50 99 0\n9600 trigoff 1\n14400 trig 1 52 98 1\n")
    check("a trig of the box's on a track Play does not sequence plays, and ends with its 11",
          [o[1:3] for o in ons(log, "1.")] == [(50, 99), (52, 98)] and [o[1] for o in offs(log, "1.")] == [50], log)
    log = run(head + "480 edit seq=track:1:on\n4800 trig 1 50 99 0\n14400 trig 1 52 98 1\n")
    check("on a sequenced track the box's own trig makes no note, a pad's does", [o[1:3] for o in ons(log, "1.")] == [(52, 98)], log)
    log = run(head + "480 edit arp=1:mode=1,spd=3,rng=1,gate=1,swng=0\n4800 trig 1 50 99 0\n40000 trigoff 1\n")
    n = [o[1] for o in ons(log, "1.")]
    check("a trig on a track with its arpeggiator on is arpeggiated", len(n) > 3 and n[:4] == [50, 62, 50, 62], n)


def instances():
    head = "machine 1 0x00\nvoices 1 {}\nframes 96000\n480 edit seq=track:1:on\n480 edit seq=poly:1:voices=4\n"
    chord = "".join(f"480 edit seq=step:1:1:{n}:100\n" for n in (48, 52, 55, 59))
    log = run(head.format(4) + chord + "4800 play\n90000 stop\n")
    check("four voices: a chord's notes on an instance each", len({o[3] for o in ons(log)}) == 4, ons(log))
    log = run(head.format(1) + chord + "4800 play\n90000 stop\n")
    check("one instance granted: the chord is played on it, nothing sent past it",
          {o[3] for o in ons(log)} == {"@1.0"} and not [w for w in log if w[1] == "bad"], log)
    log = run(head.format(1) + "frames 200000\n" + chord + "4800 play\n30000 grant 1 4\n180000 stop\n")
    late = [o for o in ons(log) if o[0] > 95000]
    check("more instances granted while it plays are used from then on", len({o[3] for o in late}) == 4, late)
    log = run(head.format(0) + chord + "4800 play\n90000 stop\n")
    check("no instances: nothing is sent", not ons(log) and not [w for w in log if w[1] == "bad"], log)


def chop():
    """CHOP's notes are slices when the sequencer plays them (LANE), and all on its one instance"""
    head = "machine 1 0x18\ngrant 1 4\nframes 96000\n"
    log = run(head + "480 edit seq=track:1:on\n480 edit seq=step:1:1:0:100\n480 edit seq=step:1:1:5:100\n4800 play\n90000 stop\n")
    words = [(w[1], w[3]) for w in log if w[1] in ("on", "param") and (w[1] == "on" or w[3] == "17")]
    values = [float(w[4]) for w in log if w[1] == "param" and w[3] == "17"]
    n = ons(log)
    check("CHOP: a step's notes are its slices, each a trig of its one instance with LANE on, and off again behind it",
          {o[3] for o in n} == {"@1.0"} and {o[1] for o in n} == {0, 5} and len(values) == 2 * len(n)
          and words[:3] == [("param", "17"), ("on", words[1][1]), ("param", "17")] and values[1] == 0 < values[0], words[:6])
    check("CHOP: each slice is released by its own note", {o[1] for o in offs(log)} == {0, 5}, offs(log))
    check("CHOP: Play asks for one instance of it", all(b[0] == 1 for _, b in tells(log, "66")), tells(log, "66"))


def counts():
    head = "machine 1 0x00\nmachine 2 0x4a\nmachine 3 0x4a\nframes 96000\n"
    said = lambda log: [b for _, b in tells(log, "66")]
    one = [1] * 12
    check("every track plays one instance until Play has its notes, and nothing is said of that", not said(run(head)), said(run(head)))
    log = run(head + "480 edit seq=track:1:on\n9600 edit seq=poly:1:voices=4\n48000 hello\n72000 edit seq=track:1:off\n")
    four = [1, 4] + one[1:]
    check("a sequenced track asks for its poly config's voices, again at a hello, and for one when Play leaves it",
          said(log)[-3:] == [four, four, [1] + one], said(log))
    log = run(head + raw(480, 0x49, 1, 2, 1) + raw(48000, 0x49, 1, 2, 2) + raw(72000, 0x49, 1, 2, 0))
    n = said(log)
    check("the FM track selected last has a hand's voices, the one before it gives them back, a mono machine takes none",
          len(n) == 2 and n[0][2] > 1 and n[0][3] == 1 and n[1][2] == 1 and n[1][3] == n[0][2], n)


def recording():
    head = "machine 1 0x00\nbpm 125\nframes 400000\n480 edit seq=track:1:on\n480 edit seq=seed:1\n"
    # step 4 starts at 6144 + 4 x 5760 = 29184 on the box; what the player hears then was sent 386 frames before
    log = run(head + "480 6 1 0\n6144 play\n29184 note 1 60 77\n34944 note 1 60 0\n380000 stop\n")
    n = ons(log)
    check("a pad played while the box records live is a note of the next loops, at its place in the step",
          len(n) >= 3 and all(o[1:3] == (60, 77) for o in n) and n[1][0] - n[0][0] > 80000 and n[2][0] - n[1][0] == 16 * 5760, n)
    log = run(head + "6144 play\n29184 note 1 60 77\n34944 note 1 60 0\n380000 stop\n")
    check("without REC it is only played", len(ons(log)) == 1, ons(log))


COPY, PASTE, CLEARED, UNDONE, RELOAD, SAVE = 5, 6, 7, 8, 18, 19        # 2D 0A's, a track's


def track_op(at, op, track, arg=0):
    return f"{at} 0a {op:x} 0 {track - 1:x} 1 0 {arg & 127:x} {arg >> 7:x} 0\n"


def track_edits():
    head = ("machine 1 0x00\nmachine 2 0x00\nbpm 125\nframes 700000\n480 edit seq=track:1:on\n480 edit seq=len:1:32\n"
            "480 edit seq=step:1:1:48:100\n480 edit seq=step:1:20:50:101\n")
    play = "200000 play\n390000 stop\n"

    def steps(log, track):
        return [(o[1], round((o[0] - 200000) / 5760) + 1) for o in ons(log, f"{track}.")]

    def recs(log, item):
        return sorted({w[4] for w in log if w[1] == "put" and w[3] == str(item) and w[5] != "0"} -
                      {w[4] for w in log if w[1] == "put" and w[3] == str(item) and w[5] == "0"})
    both = [(48, 1), (50, 20), (48, 33)]
    # each within the 200 ms before an edit is saved
    log = run(head + track_op(960, COPY, 1) + track_op(1440, PASTE, 2) + play)
    check("COPY TRACK and PASTE TRACK carry the steps and the length, an edit just made too", steps(log, 1) == steps(log, 2) == both, ons(log))
    check("... and they are the other track's records", recs(log, 16001) == ["200", "201"], [w for w in log if w[1] == "put"])
    log = run(head + track_op(48000, CLEARED, 1) + play)
    check("CLEAR TRACK takes the steps", not ons(log), ons(log))
    log = run(head + track_op(48000, CLEARED, 1) + track_op(96000, UNDONE, 1, 1) + play)
    check("... and its UNDO brings them back", steps(log, 1) == both, ons(log))
    log = run(head + track_op(48000, COPY, 1) + "50000 pattern 3 127\n96000 0a 6 3 1 1 0 0 0 0\n" + play)
    check("a track copied in one pattern is pasted in another", steps(log, 2) == both, ons(log))
    kept, edit = 1200, "96000 edit seq=step:1:3:55:102\n"
    log = run(head + track_op(48000, SAVE, 1, kept) + edit + track_op(144000, RELOAD, 1, kept) + play)
    check("SAVE TRACK writes the track's records under the saved state's item", recs(log, kept * 16) == ["200", "201"], [w for w in log if w[1] == "put"])
    check("... and RELOAD TRACK takes them back", steps(log, 1) == both, ons(log))
    log = run(head + edit + track_op(144000, RELOAD, 1, kept) + play)
    check("a track the saved state has no steps of has none after RELOAD TRACK", not ons(log), ons(log))
    log = run(head + track_op(48000, SAVE, 1) + edit + track_op(144000, RELOAD, 1) + play)
    check("with no item of its own the saved state is the pattern: nothing moves", len(ons(log)) == 4 and not recs(log, 0), ons(log))


def records():
    head = "machine 1 0x00\nbpm 125\nframes 500000\n"
    edit = "480 edit seq=track:1:on\n480 edit seq=len:1:48\n480 edit seq=step:1:1:48:100\n480 edit seq=step:1:40:50:101\n"
    log = run(head + edit + "96000 project\n100800 play\n480000 stop\n")
    puts = [w for w in log if w[1] == "put"]
    check("an edit is saved a while after it, a record a page: scope 5, the pattern's item x 16 + the track",
          [w[2:5] for w in puts] == [["5", "16000", "200"], ["5", "16000", "202"]], puts)
    check("... and read again it plays the same: steps 1 and 40 of 48",
          [(o[1], round((o[0] + 386 - 100800) / 5760, 1)) for o in ons(log)][:3] == [(48, 0.1), (50, 39.0), (48, 48.0)], ons(log))
    log = run(head + "0 records 0\n" + edit + "48000 records 1\n48480 edit seq=track:1:on\n96000 play\n100000 stop\n")
    said = [bytes(b[1:]).decode() for _, b in tells(log, "60")]
    check("while the records are not in, an edit is refused and says so", said[:4] == ["seq: the pattern is still being read"] * 4 and
          "sequenced" in said[4], said)
    log = run(head + "0 pattern 5 127\n" + edit + "96000 pattern 6 127\n144000 pattern 5 127\n192000 play\n400000 stop\n")
    check("a pattern left and come back to has its notes; the one between has none",
          [o[1] for o in ons(log)] == [48], ons(log))


def full():
    head = "machine 1 0x00\nroom 1\nbpm 125\nframes 200000\n480 edit seq=track:1:on\n480 edit seq=len:1:32\n480 edit seq=step:1:1:48:100\n"
    log = run(head + "480 edit seq=step:1:20:50:100\n40000 pattern 3 127\n45000 pattern 4 127\n50000 pattern 0 127\n60000 edit seq=step:1:3:48:100\n"
              "60200 pattern 3 127\n60300 pattern 0 127\n60400 pattern 3 127\n96000 pattern 0 127\n100800 play\n190000 stop\n")
    check("no room for a record: the pattern is not kept, and Play goes on", any(w[1] == "log" and "not saved" in " ".join(w) for w in log) and
          len(ons(log)) >= 1, [w for w in log if w[1] in ("put", "log", "on")])


def messages():
    head = "machine 1 0x00\nmachine 9 0x14\nframes 96000\n"
    log = run(head + "480 edit seq=track:1:on\n480 edit seq=track:9:on\n48000 hello\n")
    m = tells(log, "2e")
    check("the mask goes out when it changes, and again at a hello, with the resync asked for",
          [b[:4] for _, b in m] == [[1, 0, 0, 2], [1, 1, 2, 0], [1, 1, 2, 2]], m)
    log = run(head + "stamplead 480\nbpm 125\n480 edit seq=track:1:on\n480 edit seq=step:1:5:48:100\n4800 play\n90000 stop\n")
    check("the profile's stamp lead is taken off the marks: a step's note is on the box's own step, the output latency early",
          [o[0] for o in ons(log)] == [(4800 + 4 * 5760 - 386 + 6) // 12 * 12], ons(log))
    log = run(head + "bpm 125\n480 edit seq=track:1:on\n480 edit seq=step:1:5:48:100\n600 lead 1000\n4800 play\n90000 stop\n")
    check("the clock's lead is the latency Play plans with", [o[0] for o in ons(log)] == [(4800 + 4 * 5760 - 1000 + 6) // 12 * 12], ons(log))
    log = run(head + "bpm 125\n480 edit seq=track:1:on\n480 edit seq=step:1:1:48:100\n480 edit seq=lock:1:1:3:9\n"
              "4800 play\n10800 knob 1 3 33\n90000 stop\n")
    p = [(float(w[4])) for w in log if w[1] == "param" and w[3] == "2" and w[5] == "@1.0"]
    check("the box's own turn of a locked knob does not undo the lock, and is what comes back after it", p[0] == 9 and p[1] == 33, p)
    log = run(head + "480 edit seq=track:1:on\n480 edit seq=step:1:1:48:100\n4800 play\n5400 reset\n6000 stop\n")
    check("a RESET ends what sounds", len(offs(log)) == 1 and offs(log)[0][0] <= 5400 + 60, log)


# The MIDI machine. P1 DST P2 CHN P3 BNK P4 SBK P5 PRG P6 PB P7 AT P8 MW P9..12 VL P13..16 CC; what must come out is what
# upstream's own test of it says (sidecar-firmware core/tests/test_midim.cpp), written as there: destination, bytes
DST, CHN, BNK, SBK, PRG, PB, AT, MW, VL1, VL2, VL3, VL4, CC1, CC2, CC3, CC4 = range(16)
DIN, USBC, USBA = 32, 64, 96


def words(dst=DIN, channel=0, **more):
    p = [0] * 16
    p[DST], p[CHN] = dst, channel * 8
    for k, x in more.items():
        p[globals()[k]] = x
    return p


def change(p, **more):
    p = list(p)
    for k, x in more.items():
        p[globals()[k]] = x
    return p


def raw(at, *b):
    return f"{at} raw " + " ".join(f"{x:02x}" for x in b) + "\n"


def two(p):
    return [b for x in p for b in (int(x * 128) >> 7, int(x * 128) & 127)]


def trig(at, track, note, vel, p, pad=0):
    return raw(at, 0x44, 1, track - 1, note, vel, pad, *two(p))


def knobs(at, track, p):
    return raw(at, 0x43, 1, track - 1, *two(p))


def off(at, track):
    return raw(at, 0x11, 1, track - 1)


def plays(at, machines, midi=()):
    """The 33: {track: voice byte}, and the tracks on the MIDI machine"""
    m = sum(1 << (t - 1) for t in midi)
    return raw(at, 0x33, 1, *[machines.get(t, 0x7F) for t in range(1, 13)], m >> 7, m & 127)


def out(log):
    """[(frame, "1:903C64")]: 1 the Rytm's MIDI OUT, 2 the computer, 3 USB-A"""
    r = []
    for w in log:
        if w[1] == "tell" and w[2] == "4f":
            b = [int(x, 16) for x in w[4:]]
            r.append((int(w[0]), "1:" + "".join(f"{x:02X}" for x in [b[0] | 0x80] + b[1:])))
        elif w[1] == "midi":
            b = [int(x, 16) for x in w[3:]]
            n = 1 if b[0] >= 0xF8 else 2 if b[0] >> 4 in (0xC, 0xD) else 3
            r.append((int(w[0]), {"usbc": "2:", "usba": "3:"}[w[2]] + "".join(f"{x:02X}" for x in b[:n])))
    return r


def said(what, log, *steps):
    """Each of steps: a frame, and what comes out from there to the next one's"""
    got = out(log)
    for i, (at, want) in enumerate(steps):
        end = steps[i + 1][0] if i + 1 < len(steps) else 1 << 60
        have = " ".join(m for f, m in got if at <= f < end)
        if have != want:
            return check(what, False, f"from {at}: [{have}], not [{want}]")
    check(what, not [w for w in log if w[1] == "bad"], log)


def midi_words():
    head = "midi 3 2\nframes 200000\n"
    log = run(head + trig(4800, 3, 60, 100, words()) + off(9600, 3) + trig(14400, 3, 127, 0, words()) + off(19200, 3))
    said("MIDI machine: a trig on DIN is the note and nothing else, velocity 0 no note-off, its 11 ends it", log,
         (4800, "1:903C64"), (9600, "1:803C00"), (14400, "1:907F01"), (19200, "1:807F00"))
    check("... no render instance and no chord word is sent", not ons(log) and not [w for w in log if w[1] == "param"] and not tells(log, "28"), log)
    p = words(USBC, 2, BNK=6, SBK=8, PRG=11, PB=64, AT=1, MW=127, VL1=90, CC1=75, VL2=0, CC2=3)
    q = change(p, VL1=20, PRG=12)
    log = run(head + trig(4800, 3, 48, 90, p) + trig(9600, 3, 50, 90, p) + trig(14400, 3, 50, 90, q) + trig(19200, 3, 50, 90, p) +
              knobs(24000, 3, change(p, VL2=33)))
    said("bank, sub bank, program, bend, touch, wheel, CCs, then the note; then what changed only", log,
         (4800, "2:B20005 2:B22007 2:C20A 2:E20040 2:D200 2:B2017F 2:B24A5A 2:B20200 2:92305A"), (9600, "2:823000 2:92325A"),
         (14400, "2:823200 2:B20005 2:B22007 2:C20B 2:B24A14 2:92325A"), (19200, "2:823200 2:B20005 2:B22007 2:C20A 2:B24A5A 2:92325A"),
         (24000, "2:B20221"))
    b = change(p, PB=127)
    log = run(head + knobs(4800, 3, p) + knobs(9600, 3, b) + knobs(14400, 3, change(b, PB=1)) + knobs(19200, 3, change(b, PB=64.5)) +
              knobs(24000, 3, change(b, MW=0, PB=64)) + knobs(28800, 3, change(b, MW=2, PB=64)) +
              knobs(33600, 3, change(b, MW=2, PB=64, CC1=11)) + knobs(38400, 3, change(b, MW=2, PB=64, CC1=0)))
    said("bend from end to end with its fraction, OFF sends nothing, another CC number sends the value on it", log,
         (9600, "2:E27F7F"), (14400, "2:E20000"), (19200, "2:E24140"), (24000, "2:E20040"), (28800, "2:B20101"), (33600, "2:B20A5A"), (38400, ""))
    log = run(head + trig(4800, 3, 48, 90, p) + knobs(9600, 3, change(p, CHN=24)) + off(14400, 3) + trig(19200, 3, 40, 80, words(USBA, 3)) +
              knobs(24000, 3, words(DIN, 3)) + off(28800, 3) + trig(33600, 3, 40, 80, words(0, 3)))
    said("another channel or destination: every value again there, and a held note ends where it began", log,
         (9600, "2:B30005 2:B32007 2:C30A 2:E30040 2:D300 2:B3017F 2:B34A5A 2:B30200"), (14400, "2:823000"), (19200, "3:932850"),
         (24000, ""), (28800, "3:832800"), (33600, ""))


def midi_ends():
    head = "midi 3 2\nmidi 5 4\nframes 200000\n"
    w = words(DIN, 5)
    log = run(head + trig(4800, 3, 62, 100, w) + trig(4800, 5, 62, 100, w) + off(9600, 3) + off(14400, 5))
    said("two voices share a note on a channel: it ends with the last", log, (4800, "1:953E64 1:953E64"), (9600, ""), (14400, "1:853E00"))
    log = run(head + "2400 play\n" + trig(4800, 3, 36, 100, words()) + "9600 stop\n")
    said("STOP ends a trig's note", log, (4800, "1:902464"), (9600, "1:802400"))
    log = run(head + "2400 play\n" + knobs(3000, 3, words(USBC)) + "4800 note 3 60 90\n4800 note 3 64 90\n9600 stop\n14400 note 3 60 0\n14400 note 3 64 0\n")
    said("pads are polyphonic, and STOP is not their end", log, (4800, "2:903C5A 2:90405A"), (9600, ""), (14400, "2:803C00 2:804000"))
    check("... and a chord of them is not written into the sound", not tells(log, "28"), tells(log, "28"))
    log = run(head + trig(4800, 3, 36, 100, words()) + plays(9600, {3: 0x0A, 5: 4}, [5]) + trig(14400, 3, 36, 100, words()))
    said("another machine on the track ends its note, and a late 44 plays nothing", log, (4800, "1:902464"), (9600, "1:802400"), (14400, ""))
    two_on = "midi 3 2\nmidi 4 2\nframes 100000\n"
    log = run(two_on + trig(4800, 3, 60, 100, words()) + plays(9600, {3: 2}, [3]) + plays(14400, {}))
    said("a voice's other track leaving the machine does not end the note; the last one does", log, (4800, "1:903C64"), (9600, ""), (14400, "1:803C00"))
    log = run(two_on + trig(4800, 3, 60, 100, words()) + knobs(9600, 4, words(DIN, 7)) + "14400 note 4 65 80\n")
    said("the words of the voice's silent track wait for its note", log, (4800, "1:903C64"), (9600, ""), (14400, "1:974150"))
    log = run("midi 3 2\nmachine 4 0x02\nframes 100000\n" + trig(4800, 3, 60, 100, words()) + "9600 trig 4 50 99 0\n")
    said("another machine's track taking the voice ends the note", log, (4800, "1:903C64"), (9600, "1:803C00"))
    p = words(DIN, 1, PRG=5)
    log = run(head + trig(4800, 3, 60, 100, p) + knobs(9600, 3, p) + raw(14400, 0x3B, 1) + knobs(19200, 3, p))
    said("another kit: the note ends, and the next report sends the program again", log,
         (4800, "1:C104 1:913C64"), (9600, ""), (14400, "1:813C00"), (19200, "1:C104"))
    log = run(head + trig(12000, 3, 60, 100, p) + raw(14400, 0x3B, 1) + off(24000, 3))
    said("... but a trig of the last 100 ms is the new kit's", log, (12000, "1:C104 1:913C64"), (14400, ""), (24000, "1:813C00"))
    log = run(head + trig(4800, 3, 62, 100, p) + trig(4800, 5, 64, 100, words(DIN, 2)) + "14400 hello\n" + knobs(19200, 3, p))
    said("a hello: every note ends and every value goes again", log, (14400, "1:813E00 1:824000"), (19200, "1:C104"))


def midi_wire():
    head = "midi 3 2\nframes 200000\n"
    p = words(DIN, 0, CC1=75)
    log = run(head + "".join(knobs(4800 + 48 * i, 3, change(p, VL1=i % 128)) for i in range(1000)) + knobs(52800, 3, change(p, VL1=111)))
    n = [m for f, m in out(log) if f < 52800]
    check("a knob turned for a second stays under DIN's byte rate, and its last value arrives", 700 < len(n) <= 2400 // 3 + 60 and out(log)[-1][1] == "1:B04A6F",
          (len(n), out(log)[-1:]))
    w = words(USBA)
    log = run(head + trig(4800, 3, 70, 100, w) + "9500 ports 0\n" + off(9600, 3) + "14400 ports 1\n")
    said("a note-off a USB port refused goes when it takes one", log, (4800, "3:904664"), (9600, ""), (14400, "3:804600"))
    log = run(head + trig(4800, 3, 70, 100, words()) + "9500 ports 0\n" + off(9600, 3) + "14400 ports 1\n")
    said("... and one that did not get to the Rytm goes again a second later", log, (4800, "1:904664"), (9600, ""), (9600 + 47000, "1:804600"))


def midi_sequenced():
    head = "midi 1 0\nbpm 125\nframes 300000\n480 edit seq=track:1:on\n"
    w = words(USBA)
    log = run(head + knobs(480, 1, w) + "".join(f"480 edit seq=step:1:1:{n}:100\n" for n in (60, 64, 67)) + "4800 play\n90000 stop\n")
    got = out(log)
    check("a sequenced track plays its chord as messages, each note with its end",
          [m for _, m in got[:3]] == ["3:903C64", "3:904064", "3:904364"] and sorted(m for _, m in got[3:6]) == ["3:803C00", "3:804000", "3:804300"], got)
    log = run(head + knobs(480, 1, w) + "480 edit seq=poly:1:voices=2\n" + "".join(f"480 edit seq=step:1:1:{n}:100\n" for n in (60, 64, 67)) + "4800 play\n9000 stop\n")
    check("... VOICES caps how many are held: the oldest gives way", [m for _, m in out(log)][:4] == ["3:903C64", "3:904064", "3:803C00", "3:904364"], out(log))
    log = run(head + knobs(480, 1, w) + "480 edit seq=step:1:5:60:100\n4800 play\n90000 stop\n")
    due = 4800 + 4 * 5760 - 386
    check("... a step's note goes out within a pass of the block it is in", due - 72 <= out(log)[0][0] <= due + 48, (due, out(log)))
    log = run(head + knobs(480, 1, words(USBA, 0, CC1=75, VL1=10)) + "480 edit seq=step:1:5:60:100\n480 edit seq=step:1:9:62:100\n480 edit seq=lock:1:5:9:99\n"
              "4800 play\n90000 stop\n")
    got = [m for _, m in out(log)]
    check("... a lock's value goes before its note, and the box's comes back after the step",
          got[:3] == ["3:B04A0A", "3:B04A63", "3:903C64"] and got.count("3:B04A0A") == 2 and got.index("3:B04A0A", 1) < got.index("3:903E64"), got)
    log = run(head + knobs(480, 1, w) + "480 edit seq=step:1:1:60:100\n480 edit seq=slen:1:1:16\n4800 play\n6000 stop\n")
    check("... STOP ends what sounds, once", [m for _, m in out(log)] == ["3:903C64", "3:803C00"], out(log))
    log = run(head + trig(480, 1, 50, 99, w) + trig(9600, 1, 52, 98, w, 1))
    said("the box's own trig on it makes no note, a pad's does", log, (480, ""), (9600, "3:903462"))
    log = run("midi 1 0\nframes 48000\n480 edit arp=1:mode=1,spd=3,rng=1,gate=1,swng=0\n" + trig(4800, 1, 50, 99, w) + off(40000, 1))
    got = [m for _, m in out(log)]
    check("the arpeggiator plays it, and every note ends", [m for m in got if m[2] == "9"][:4] == ["3:903263", "3:903E63", "3:903263", "3:903E63"] and
          len([m for m in got if m[2] == "9"]) == len([m for m in got if m[2] == "8"]), got)
    log = run(head + knobs(480, 1, w) + "4800 edit midim\n")
    check("the console's line says where each voice sends", b"USBA/1" in bytes(tells(log, "60")[-1][1][1:]), tells(log, "60"))


def midi_realtime():
    """core/tests/test_midim.cpp's realtime: to USB-A only while a voice sends there"""
    head = "midi 3 2\nframes 100000\n"
    def bytes_(at):
        return "".join(f"{at + 480 * i} midi {s} 0\n" for i, s in enumerate(("fa", "f8", "fc", "fb")))
    log = run(head + knobs(480, 3, words(USBA)) + bytes_(4800) + knobs(9600, 3, words(DIN)) + bytes_(14400))
    said("the Rytm's start, clock, stop and continue go to USB-A while a voice sends there", log,
         (4800, "3:FA 3:F8 3:FC 3:FB"), (9600, ""), (14400, ""))
    log = run(head + knobs(480, 3, words(USBC)) + bytes_(4800))
    said("... and not for the computer", log, (4800, ""))


def moves(at, *entries, every=0):
    """Modulation's: (voice, P, scale, offset) each"""
    return f"{at} mod " + " ".join(f"{x:02x}" for x in b"WM" + bytes([every]) + b"".join(
        struct.pack("<BBHh", v << 4 | p, 0, s, o) for v, p, s, o in entries)) + "\n"


def midi_moved():
    head = "midi 3 2\nmodulation\nframes 200000\n"
    p = words(DIN, 1, CC1=75, VL1=10)
    one = 16384
    log = run(head + knobs(480, 3, p) + moves(4800, (2, VL1, one, 20 * 128)) + moves(9600, (2, VL1, one // 2, 20 * 128)) +
              knobs(14400, 3, change(p, VL1=20)) + moves(19200, (2, VL1, one, -128 * 128)) + trig(24000, 3, 60, 100, change(p, VL1=20)) +
              moves(28800, every=1) + off(33600, 3))
    said("Modulation moves a word: scaled and added to what the box has, and held in its range", log,
         (4800, "1:B14A1E"), (9600, "1:B14A19"), (14400, "1:B14A1E"), (19200, "1:B14A00"), (24000, "1:913C64"), (28800, "1:B14A14"),
         (33600, "1:813C00"))
    log = run(head + knobs(480, 3, p) + moves(4800, (2, CHN, one, 8 * 128), (2, PRG, one, 5 * 128)) + trig(9600, 3, 60, 100, p))
    got = [m for f, m in out(log) if f >= 4800]
    check("... the channel and the program as any other", got[-1] == "1:923C64" and "1:C204" in got, got)
    told = [(int(w[0]), bytes(int(x, 16) for x in w[3:])) for w in log if w[1:3] == ["tell", "mod"]]
    check("Modulation is told the tracks, the voice's words as they change, and the notes",
          [m for _, m in told if m[1:2] == b"T"][-1] == b"WT\x04\x00" and b"WN\x04\x00" in [m for f, m in told if 9600 <= f < 9700] and
          [struct.unpack("<16H", m[3:]) for _, m in told if m[:3] == b"WW\x02"][-1] == tuple(x * 128 for x in p), told)
    log = run(head + knobs(480, 3, p) + moves(4800, (2, VL1, one, 20 * 128)) + plays(9600, {3: 2}) + plays(14400, {3: 0x7F}, [3]) + knobs(19200, 3, p))
    check("... a track that leaves the machine is moved no more when it returns", [m for f, m in out(log) if f >= 14400 and m.startswith("1:B14A")][-1:] == ["1:B14A0A"], out(log))


# FILL. The patterns are run_play's Rytm's, written and read as stock dumps
VALUES, CLEAR, UNDO = 1, 2, 3
UP, DOWN, PING, RND, SHUF, SPRD = range(6)
ALL, EMPTY, LOCKED = range(3)


def fill(at, job, track=2, values=(), p=11, fine=0, vel=0, order=UP, trigs=ALL, every=1, offset=0, seed=0):
    v = [x if isinstance(x, tuple) else (x, 0) for x in values]
    return raw(at, 0x65, 1, job, *([] if job == UNDO else
               [track - 1, vel, 0 if vel else p - 1, fine, order, trigs, every, offset, seed >> 7, seed & 127, *[b for x in v for b in x]]))


def results(log):
    """[(state, undo left, text)] of the jobs' ends"""
    return [(b[2], b[3], bytes(b[4:]).decode()) for _, b in tells(log, "65") if b[2]]


def pattern(log, n=-1):
    """What the n-th `rytm show` said: {"lock 2 11": [...]}, the velocities, the rest's sum"""
    ends = [i for i, w in enumerate(log) if w[1] == "rest"]
    i = ends[n]
    j = max([0] + [e + 1 for e in ends if e < i])
    r = {}
    for w in log[j:i + 1]:
        if w[1] == "lock":
            r[f"lock {w[2]} {w[3]}"] = w[4:]
        elif w[1] == "vel":
            r[f"vel {w[2]} {w[3]}"] = int(w[4])
    return r, log[i][2]


def writes(log):
    return [w[2] for w in log if w[1] == "write"]


FILL_HEAD = "frames 200000\n0 pattern 0 127\n0 rytm trigs 0 2 1 5 9 13 20\n0 rytm trigs 0 3 1 2 3 4\n1000 rytm show 0\n"


def fills():
    end = "100000 rytm show 0\n"
    log = run(FILL_HEAD + fill(4800, VALUES, values=[(3, 16), (4, 16), (5, 16)], fine=1) + end)
    a, b = pattern(log, 0), pattern(log)
    check("FILL: a track's trigs within its length get the values in order, with their banks, as the Rytm's own locks",
          b[0] == {"lock 2 11": ["1:3.16", "5:4.16", "9:5.16", "13:3.16"]}, b)
    at = next(i for i, w in enumerate(log) if w[1] == "write")
    before = [w[2:] for w in log[:at] if w[1] == "tell"][-1]
    check("... the mod is told of it straight before, so the pattern keeps what is with it", before[:5] == ["64", "01", "05", "54", "00"] and
          len(before) == 7, before)
    check("... every other byte of the pattern stays, and it is written once, by its number", a[1] == b[1] and writes(log) == ["0"], (a, b, writes(log)))
    check("... the mod hears that it runs, then what it did", [x[2] for x in ((b[1], b[2], bytes(b[4:]).decode()) for _, b in tells(log, "65"))] ==
          ["FILLING..", "FILLED 4: FN+NO UNDO"] and results(log) == [(1, 1, "FILLED 4: FN+NO UNDO")], tells(log, "65"))
    log = run(FILL_HEAD + fill(4800, VALUES, values=[10, 20, 30, 40, 50], p=1, order=SPRD) + fill(48000, VALUES, 3, [7], p=1, every=2, offset=1) +
              "90000 rytm show 0\n" + fill(96000, CLEAR, p=1, every=2) + "140000 rytm show 0\n" + fill(144000, UNDO) + "190000 rytm show 0\n")
    both = {"lock 2 1": ["1:10", "5:20", "9:40", "13:50"], "lock 3 1": ["2:7", "4:7"]}
    check("... spread over the trigs, and every second one from the second", pattern(log, 1)[0] == both, pattern(log, 1))
    check("... CLEAR takes the target off the trigs it names", pattern(log, 2)[0] == {"lock 2 1": ["5:20", "13:50"], "lock 3 1": ["2:7", "4:7"]}, pattern(log, 2))
    check("... UNDO puts it back, once", pattern(log)[0] == both and results(log)[-1] == (1, 0, "UNDONE"), (pattern(log), results(log)))
    log = run(FILL_HEAD + fill(4800, VALUES, values=[60, 90, 127], vel=1, order=DOWN) + end)
    check("... VELOCITY is the track's own", pattern(log)[0] == {"vel 2 1": 127, "vel 2 5": 90, "vel 2 9": 60, "vel 2 13": 127}, pattern(log))
    log = run(FILL_HEAD + fill(4800, VALUES, values=range(1, 101), order=RND, seed=5) + "48000 rytm show 0\n" +
              fill(52800, VALUES, values=range(1, 101), order=RND, seed=5) + end)
    check("... the same seed gives the same values", len(pattern(log, 1)[0]["lock 2 11"]) == 4 and results(log)[-1] == (1, 1, "NO CHANGE") and
          writes(log) == ["0"], (pattern(log, 1), results(log)))


def fill_page():
    """What the page offers, by what its YES writes; the names by what it shows"""
    rows_ = "row smp A010 KICK\nrow smp A011 SNARE\nrow smp A012 HAT\nrow smp A013 CLAP\n"
    head = rows_ + FILL_HEAD.replace("200000", "400000") + "4800 select 2\n9600 open 16\n"
    yes, show_ = "24000 tap 44\n", "96000 shot a\n100000 rytm show 0\n"

    def target(k, before=""):
        return run(f"machine 2 0x52\n{head}0 knob 2 1 100\n{before}" + "".join(f"{14400 + 480 * i} tap 41\n" for i in range(k)) + yes + show_)

    def wrote(log):
        return {k: v for k, v in pattern(log)[0].items() if k.startswith("lock")}
    dsps = "machine 2 0x22\n" + head
    log = run(dsps.replace("4800 select", "4800 quick 2 smp 11 13\n4800 select") + yes + show_)
    check("FILL's page: FROM and TO are the track's last quick load", wrote(log) == {"lock 2 11": ["1:11.0", "5:12.0", "9:13.0", "13:11.0"]}, pattern(log))
    log = run(dsps.replace("4800 select", "4800 quick 3 smp 11 13\n4800 select") + yes + show_)
    check("... and not another track's", "1:10.0" in wrote(log).get("lock 2 11", []), pattern(log))
    log = run("row j A005 MINE\nrow j A009 OTHER\nmachine 2 0x0a\n" + head + yes + show_)
    check("... a project's own JUNO presets: the rows that hold one", wrote(log) == {"lock 2 1": ["1:5", "5:9", "9:5", "13:9"]}, pattern(log))
    shots = [[w[-1] for w in run("row j A005 " + n + "\nrow j A009 OTHER\nmachine 2 0x0a\n" + head + show_) if w[1] == "shot"] for n in ("MINE", "YOURS")]
    check("... by their own names", shots[0] and shots[0] != shots[1], shots)
    got = [wrote(target(k)) for k in range(3)]
    check("... a user slot's machine: its list knob, the one whose names follow it, its sample", got ==
          [{"lock 2 1": ["1:0", "5:64", "9:0", "13:64"]}, {"lock 2 2": ["1:0", "5:43", "9:86", "13:0"]}, got[2]] and list(got[2]) == ["lock 2 5"], got)
    names = "".join(f"0 upreset {n}\n" for n in ("Loud", "Native", "Quiet"))
    got = [wrote(target(k, names)) for k in (2, 3)]
    check("... its presets, once it has some", got[0] == {"lock 2 4": ["1:0", "5:1", "9:2", "13:0"]} and list(got[1]) == ["lock 2 5"], got)
    late = target(2, names.replace("0 upreset", "12000 upreset"))
    check("... also when they come with the page open", wrote(late) == got[0], pattern(late))


def fill_guards():
    end = "150000 rytm show 0\n"
    one = fill(4800, VALUES, values=[9])

    def ends(what, log, text, wrote=0, left=None):
        good = [r[2] for r in results(log)] == [text] and len(writes(log)) == wrote and (left is None or pattern(log)[0] == left)
        check(what, good, (results(log), writes(log), pattern(log)))
    filled = {"lock 2 11": ["1:9", "5:9", "9:9", "13:9"]}
    ends("FILL while the Rytm plays writes nothing", run(FILL_HEAD + "2400 play\n" + one + end), "STOP TO FILL", 0, {})
    ends("... PLAY before the answer: nothing either", run(FILL_HEAD + "0 rytm late 100\n" + one + "6000 play\n" + end), "PLAY PRESSED: NOT WRITTEN", 0, {})
    ends("... an edit on the Rytm before the answer: read again, both are there",
         run(FILL_HEAD + "0 rytm late 100\n" + one + "6000 rytm vel 0 5 1 77\n" + end), "FILLED 4: FN+NO UNDO", 1, {**filled, "vel 5 1": 77})
    ends("... a pattern change before the answer: the new pattern is the one filled",
         run(FILL_HEAD + "0 rytm trigs 1 2 3\n0 rytm late 100\n" + one + "6000 pattern 1 127\n150000 rytm show 1\n"), "FILLED 1: FN+NO UNDO", 1, {"lock 2 11": ["3:9"]})
    ends("... a project change before the answer: nothing is written", run(FILL_HEAD + "0 rytm late 100\n" + one + "6000 project\n" + end),
         "PROJECT LOADED: STOPPED", 0, {})
    ends("... a Rytm that does not answer: five tries", run(FILL_HEAD + "frames 600000\n0 rytm quiet 1\n" + one + "500000 rytm show 0\n"),
         "NO ANSWER FROM RYTM", 0, {})
    ends("... a Rytm that does not take the write", run(FILL_HEAD + "0 rytm deaf 1\n" + one + end), "NOT TAKEN: UNCHANGED", 1, {})
    ends("... what is read back differs: the pattern as it was goes back", run(FILL_HEAD + "0 rytm garble 1\n" + one + end), "VERIFY FAILED: RESTORED", 2, {})
    ends("... no pattern known", run(FILL_HEAD.replace("0 pattern 0 127\n", "", 1) + one + end), "PATTERN UNKNOWN", 0, {})
    ends("... no trigs", run(FILL_HEAD + fill(4800, VALUES, 7, [9]) + end), "NO TRIGS TO FILL", 0, {})
    ends("... no values", run(FILL_HEAD + fill(4800, VALUES, 2, []) + end), "NO VALUES IN RANGE", 0, {})
    ends("... numbers no pattern has", run(FILL_HEAD + fill(4800, VALUES, 13, [9]) + end), "NOT WRITTEN", 0, {})
    ends("... the port is busy for some milliseconds: it goes then", run(FILL_HEAD + "0 rytm refuse 20\n" + one + end), "FILLED 4: FN+NO UNDO", 1, filled)
    ends("... a dump of another pattern, asked for by another client, is not taken",
         run(FILL_HEAD + "0 rytm late 100\n0 rytm trigs 3 2 1 2\n" + one + "6000 rytm gives 3\n" + end), "FILLED 4: FN+NO UNDO", 1, filled)
    log = run(FILL_HEAD + one + fill(4900, VALUES, 3, [9]) + end)
    check("... a second one while it runs is refused and changes nothing of it",
          results(log) == [(2, 0, "A FILL IS RUNNING"), (1, 1, "FILLED 4: FN+NO UNDO")] and pattern(log)[0] == filled, (results(log), pattern(log)))
    log = run(FILL_HEAD + one + "48000 rytm vel 0 2 1 5\n" + fill(52800, UNDO) + end)
    check("an edit elsewhere since the fill stays when it is undone", pattern(log)[0] == {"vel 2 1": 5} and results(log)[-1][2] == "UNDONE", (pattern(log), results(log)))
    log = run(FILL_HEAD + fill(4800, VALUES, values=[90], vel=1) + "48000 rytm vel 0 2 1 5\n" + fill(52800, UNDO) + fill(100000, UNDO) + end)
    check("... an edit of the target itself ends the undo", [r[2] for r in results(log)][1:] == ["CHANGED SINCE: NO UNDO", "NOTHING TO UNDO"] and
          pattern(log)[0]["vel 2 1"] == 5, (pattern(log), results(log)))
    for what, line in (("PATTERN", "48000 pattern 1 127\n"), ("PROJECT", "48000 project\n")):
        log = run(FILL_HEAD + one + line + fill(52800, UNDO) + end)
        check(f"... another {what.lower()} ends it", results(log)[-1] == (2, 0, f"UNDO EXPIRED ({what})") and len(writes(log)) == 1, results(log))
    log = run(FILL_HEAD + one + "4848 records 0\n" + end)
    check("the project's records leave before the answer: another project is loading, nothing is written",
          [r[2] for r in results(log)] == ["PROJECT LOADED: STOPPED"] and not writes(log), results(log))


def effect_locks():
    """The locks of the send FX's and the INSERT's knobs: where each instance got them (H fxlock REQUEST PARAM VALUE)"""
    def locks(log, req):
        return [(int(w[3]), w[4]) for w in log if w[1] == "fxlock" and w[2] == str(req)]
    head = ("machine 1 0x00\nmachine 2 0x01\nmachine 3 0x08\nframes 130000\n0 effect 16 1\n0 effect 17 1\n0 effect 34 1\n0 effect 35 1\n"
            "0 effect 36 1\n480 edit seq=track:1:on\n480 edit seq=step:1:1:60:100\n480 edit seq=step:1:5:60:100\n")
    play = "4800 play\n120000 stop\n"
    log = run(head + "480 edit seq=lock:1:1:18:90\n480 edit seq=lock:1:1:21:30\n" + play)
    on = ons(log, "1.")
    at = [int(w[0]) for w in log if w[1] == "fxlock" and w[2] == "16"]
    check("a step's lock of send FX 1's P4 is set with its note, and the knob's own value is back at the next trig",
          locks(log, 16)[:2] == [(3, "90"), (3, "-")] and at[:2] == [on[0][0], on[1][0]], (locks(log, 16), on))
    check("... and send FX 2's P3 in its own instance", locks(log, 17)[:2] == [(2, "30"), (2, "-")], locks(log, 17))
    log = run(head + "0 effect 31 1\n480 edit seq=lock:1:1:18:90\n" + play)
    check("... in a user slot's plugin as a machine's knob is, 128 to a step", locks(log, 31)[:2] == [(1, str(90 * 128)), (1, "-")], locks(log, 31))
    log = run(head + "480 edit seq=lock:1:1:25:11\n480 edit seq=lock:1:1:32:22\n" + play)
    want = [(1, "11"), (10, "22"), (1, "-"), (10, "-")]
    check("a lock of INSERT A P1 and B P4 is the voice's: both tracks on it, no other", locks(log, 34)[:4] == want and
          locks(log, 36)[:4] == want and not locks(log, 35) and not locks(log, 16), (locks(log, 34), locks(log, 36), locks(log, 35)))
    log = run(head + "480 edit seq=lock:1:1:25:11\n480 edit seq=lock:1:1:17:12\n4800 play\n9600 stop\n")
    check("STOP gives both back", locks(log, 34)[-1] == (1, "-") and locks(log, 16)[-1] == (2, "-"), (locks(log, 34), locks(log, 16)))
    log = run(head + "480 edit seq=lock:1:1:25:11\n4800 play\n9600 effect 34 0\n14400 effect 34 1\n")
    check("an INSERT granted under a lock has it from then on", locks(log, 34)[:2] == [(1, "11"), (1, "11")], locks(log, 34))
    log = run(head + "480 edit seq=lock:1:1:25:11\n4800 play\n9600 voice 3 0x09\n")
    check("... a track that leaves the voice loses it", locks(log, 36)[:2] == [(1, "11"), (1, "-")], locks(log, 36))
    log = run(head + "480 edit seq=track:2:on\n480 edit seq=step:2:3:60:100\n480 edit seq=lock:1:1:18:90\n480 edit seq=lock:2:3:18:50\n" + play)
    check("two tracks lock the same knob: the last one has it, and the other's next trig leaves it alone",
          locks(log, 16)[:3] == [(3, "90"), (3, "50"), (3, "90")], locks(log, 16))
    log = run(head + "480 edit seq=lock:1:1:18:10\n480 edit seq=lock:1:5:18:100\n480 edit seq=slide:1:1:18:1\n" + play)
    v = [int(x[1]) for x in locks(log, 16) if x[1] != "-"][:91]
    check("a slide between two locks moves the knob", len(set(v)) > 50 and v[0] == 10 and v[-1] == 100 and v == sorted(v), v)


def unison():
    """POLY CONFIG's UNISON, DETUNE and SPREAD on the instance pool's machines (upstream core/inst.cpp play_on, start)"""
    def told(log, at, before):
        """{parameter: value} as instance `at` has them at stream frame `before`"""
        return {int(w[3]): round(float(w[4]) * 128) for w in log if w[1] == "param" and w[5] == "@" + at and int(w[3]) > 16 and int(w[0]) <= before}
    head = "machine 1 0x00\nframes 130000\n480 edit seq=track:1:on\n480 edit seq=step:1:1:60:100\n"
    play = "4800 play\n24000 stop\n"
    cfg = "0 edit seq=poly:1:voices=1,unison=3,detune=127,spread=127\n"
    log = run(head + "voices 1 3\n" + cfg + play)
    on = ons(log, "1.")[:3]
    check("UNISON 3: a note is a trig in three instances at one frame", sorted(o[3] for o in on) == ["@1.0", "@1.1", "@1.2"] and len({o[0] for o in on}) == 1 and
          all(o[1:3] == (60, 100) for o in on), log)
    got = [told(log, f"1.{k}", on[0][0]) for k in range(3)]
    check("... 50 cents down, in tune and 50 up, left, middle and right, of the pool",
          [(g.get(17, 8192), g.get(18, 8192), g.get(19)) for g in got] == [(4096, 0, 16383), (8192, 8192, 16383), (12288, 16383, 16383)], got)
    first = {w[5]: k for k, w in reversed(list(enumerate(log))) if w[1] == "on"}
    check("... told before their trig", all(k < first[w[5]] for k, w in enumerate(log) if w[1] == "param" and int(w[3]) > 16), log)
    off = offs(log, "1.")
    check("... and end together", sorted(o[2] for o in off[:3]) == ["@1.0", "@1.1", "@1.2"] and len({o[0] for o in off[:3]}) == 1, off)
    check("the mod is asked for as many instances", any(b[1] == 3 for _, b in tells(log, "66")), tells(log, "66"))
    log = run(head + "voices 1 4\n0 edit seq=poly:1:voices=2,unison=2,detune=64\n480 edit seq=step:1:3:64:100\n" + play)
    on = ons(log, "1.")
    check("VOICES 2, UNISON 2: the next note has the other pair", [o[3] for o in on[:4]] == ["@1.0", "@1.1", "@1.2", "@1.3"] and [o[1] for o in on[:4]] == [60, 60, 64, 64], on)
    log = run(head + "voices 1 2\n" + cfg + play)
    on = ons(log, "1.")[:2]
    check("fewer instances granted: the stack is cut to them", [o[3] for o in on] == ["@1.0", "@1.1"] and
          [told(log, f"1.{k}", on[0][0]).get(17) for k in range(2)] == [4096, 12288] and told(log, "1.0", on[0][0]).get(19) == 16383, log)
    log = run(head.replace("0x00", "0x48") + "voices 1 3\n" + cfg + play)   # 6-OP FM has a pool of its own
    check("a machine with its own voices has no stack", {int(w[3]) for w in log if w[1] == "param" and int(w[3]) > 16} == {17} and
          not any(b[1] == 3 for _, b in tells(log, "66")), log)
    log = run(head + "voices 1 3\n" + cfg + "4800 play\n12000 edit seq=poly:1:voices=1,unison=1\n")
    last = [o for o in ons(log, "1.") if o[0] > 12000]
    check("UNISON back at 1: one instance, in tune, in the middle and the voice's own", last and all(o[3] == "@1.0" for o in last) and
          told(log, "1.0", last[0][0]) == {17: 8192, 18: 8192, 19: 0}, log)
    log = run(head + "voices 1 3\n" + cfg + "4800 play\n12000 stop\n14400 grant 1 1\n14400 edit seq=track:1:off\n")
    after = [(int(w[3]), float(w[4])) for w in log if w[1] == "param" and int(w[0]) >= 14400]
    check("the instance a smaller grant keeps is told again, for the Rytm's own trigs", sorted(after) == [(17, 64), (18, 64), (19, 0)], after)
    # the machines with a pool of their own: how loud upstream has the note (core/poly.cpp seq_on, live_start)
    for name, vb, k, seq in (("6-OP FM", 0x48, 17, 8192), ("MULTISAMPLE", 0x30, 17, 9830), ("WAVETABLE", 0x28, 18, 9830), ("GRANULAR", 0x38, 18, 9830)):
        own = head.replace("0x00", hex(vb)) + "voices 1 3\n0 edit seq=poly:1:voices=3\n"
        log = run(own + play)
        on = ons(log, "1.")
        check(f"{name}: the sequencer's note is at {seq / 16384:.1f}", on and told(log, on[0][3][1:], on[0][0]) == {k: seq}, log)
        log = run(own + "480 select 1\n4800 usb 0 90 60 100\n")
        on = ons(log, "1.")
        check("... a keyboard's at 0.6", on and told(log, on[0][3][1:], on[0][0]) == {k: 9830}, log)
        log = run(own + play + "28800 grant 1 1\n28800 edit seq=track:1:off\n")
        check("... and the Rytm's own trigs at all of it again", told(log, "1.0", 130000) == {k: 16383}, log)


def keyboards():
    """MIDI keyboards on the Pi and the computer's notes (EXB_EV_MIDI), after upstream core/keys.cpp"""
    def box(log):
        return [(int(w[0]), " ".join(w[2:])) for w in log if w[1] == "box"]
    head = "machine 1 0x00\nmachine 2 0x4a\nframes 96000\n480 select 2\n"
    chord = "4800 usb 0 90 60 100\n4848 usb 0 90 64 90\n4896 usb 0 90 67 80\n"
    up = "9600 usb 0 80 60 0\n9600 usb 0 80 64 0\n14400 usb 0 90 67 0\n"
    log = run(head + chord + up)
    check("a keyboard's chord plays the selected track, each note to its own end", [o[1:3] for o in ons(log, "2.")] == [(60, 100), (64, 90), (67, 80)] and
          len({o[3] for o in ons(log, "2.")}) == 3 and [(o[1], o[0] > 14000) for o in offs(log, "2.")] == [(60, False), (64, False), (67, True)], log)
    check("... and the Rytm hears nothing of it", not box(log) and not tells(log, "28"), box(log))
    log = run(head + "4700 usb 0 b0 64 127\n" + chord + up + "24000 usb 0 b0 64 0\n")
    check("the sustain pedal holds them until it is let go", len(offs(log, "2.")) == 3 and min(o[0] for o in offs(log, "2.")) >= 24000 and not box(log), offs(log, "2."))
    log = run(head + chord + "9600 usb 0 b0 123 0\n")
    check("all notes off ends them", len(offs(log, "2.")) == 3 and box(log) == [(9600, "bd 7b 00")], (offs(log, "2."), box(log)))
    log = run(head + "4800 usb 0 90 60 100\n9600 usb 1 90 60 90\n14400 usb 0 80 60 0\n19200 usb 1 80 60 0\n")
    check("a note two keyboards hold ends with the last of them", [o[0] > 19000 for o in offs(log, "2.")][-1:] == [True] and
          not [o for o in offs(log, "2.") if 14000 < o[0] < 19000], offs(log, "2."))
    log = run(head + "4800 usb 0 e3 0 70\n4848 usb 0 b3 20 9\n4896 usb 127 b3 20 9\n")
    check("bend and controllers are the Rytm's, on its auto channel; the computer's reach it without Play",
          [b for _, b in box(log)] == ["ed 00 46", "bd 14 09"], box(log))
    log = run(head + "4700 select 1\n4800 usb 0 90 60 100\n9600 usb 0 80 60 0\n")
    check("a mono machine on a track the Rytm sequences: the Rytm plays and records it", not ons(log) and
          [b for _, b in box(log)] == ["9d 3c 64", "8d 3c 00"], log)
    log = run(head + "4700 select 5\n4800 usb 0 90 60 100\n9600 usb 0 80 60 0\n")
    check("... and a track of its own", [b for _, b in box(log)] == ["9d 3c 64", "8d 3c 00"], log)
    log = run(head + "480 keys 1\n4800 usb 127 91 60 100\n4848 usb 127 91 64 100\n4900 usb 0 94 50 70\n9600 usb 127 81 60 0\n9600 usb 0 84 50 0\n")
    check("KEYS at CHANNEL: each channel its track, the Rytm's on theirs", [o[1] for o in ons(log, "2.")] == [60, 64] and
          [b for _, b in box(log)] == ["94 32 46", "84 32 00"], log)
    log = run(head.replace("480 select 2", "480 select 1") + "480 keys 1\n4800 usb 127 91 60 100\n")
    check("... and the instances for a chord, on a track that is not the selected one", tells(log, "66")[-1][1][2] == 6, tells(log, "66"))

    rec = "machine 1 0x00\nmachine 2 0x4a\nbpm 125\nframes 400000\n480 select %d\n480 edit seq=track:%d:on\n480 edit seq=seed:1\n480 6 1 0\n6144 play\n"
    log = run(rec % (1, 1) + "29184 usb 0 90 60 77\n34944 usb 0 80 60 0\n380000 stop\n")
    n = ons(log, "1.")
    check("recorded live: a key is a note of the next loops, at its place in the step",
          len(n) >= 3 and all(o[1:3] == (60, 77) for o in n) and n[2][0] - n[1][0] == 16 * 5760 and not box(log), (n, box(log)))
    pad = run(rec % (1, 1) + "29184 note 1 60 77\n34944 note 1 60 0\n380000 stop\n")
    check("... as a pad is", n == ons(pad, "1."), (n, ons(pad, "1.")))
    log = run(rec % (2, 2) + "480 edit seq=poly:2:chord=1\n29184 usb 0 90 60 77\n29184 usb 0 90 64 77\n34944 usb 0 80 60 0\n34944 usb 0 80 64 0\n380000 stop\n")
    check("... a chord too, with CHORD REC on", [o[1] for o in ons(log, "2.")][:6] == [60, 64] * 3, ons(log, "2."))
    log = run("machine 1 0x00\nframes 48000\n480 select 1\n480 edit arp=1:mode=1,spd=3,rng=1,gate=1,swng=0\n"
              "4800 usb 0 90 50 99\n4848 usb 0 90 53 99\n40000 usb 0 80 50 0\n40000 usb 0 80 53 0\n")
    n = [o[1] for o in ons(log, "1.")]
    check("the arpeggiator takes a keyboard's notes, on a mono machine too", len(n) > 4 and {50, 53} <= set(n) and not box(log) and
          max(o[0] for o in ons(log)) < 46000, (n, box(log)))

    log = run("machine 2 0x4a\nframes 96000\n480 select 2\n480 6 1 0\n4800 play\n" + "9600 usb 0 90 60 100\n9648 usb 0 90 64 100\n9700 usb 0 90 67 100\n"
              "9888 note 2 60 100\n19200 usb 0 80 60 0\n19200 usb 0 80 64 0\n19200 usb 0 80 67 0\n19300 note 2 60 0\n48000 note 2 72 100\n")
    check("the Rytm records a track it sequences: it gets a chord's first note, whose trig plays nothing more, then the chord",
          [b for _, b in box(log)] == ["9d 3c 64", "8d 3c 00"] and [o[1] for o in ons(log, "2.")] == [60, 64, 67, 72] and
          [b for _, b in tells(log, "28")] == [[1, 1, 60, 1, 0, 0, 3]], (box(log), ons(log, "2."), tells(log, "28")))
    log = run(head + chord + "9600 reset\n9700 usb 0 80 60 0\n14400 usb 0 90 72 100\n")
    check("the box's stream came back: the keys start over", [o[1] for o in ons(log, "2.")] == [60, 64, 67, 72] and len(offs(log, "2.")) == 3, log)
    log = run(head + "".join(f"{4800 + 480 * k} usb {k} 90 {60 + k} 100\n" for k in range(7)) + "".join(f"{24000 + 480 * k} usb {k} 80 {60 + k} 0\n" for k in range(7)))
    check("seven keyboards: none leaves a note behind", sorted(o[1] for o in offs(log, "2.")) == list(range(60, 67)), offs(log, "2."))


def views(log):
    """What the touchscreen's PAT page has at each `view pat`: {field: text}"""
    out = []
    for w in log:
        if w[1:3] == ["view", "pat"]:
            out.append(dict(re.findall(r"(\w+)=(.*?)(?= \w+=|$)", " ".join(w[4:]))))
    return out


def asks(log):
    return [(int(w[0]) // 48, w[2]) for w in log if w[1] == "ask"]


def touch_pattern():
    head = "display\nframes %d\n0 pattern 2 127\n0 rytm trigs 2 3 1 5 9\n0 rytm trigs 4 1 7\n"
    log = run(head % 480000 + "48000 view pat A\n48000 show pat\n50400 view pat B\n96000 view pat C\n288000 view pat D\n"
              "288000 pattern 4 127\n336000 view pat E\n336000 show seq\n336100 pattern 2 127\n")
    a, b, c, d, e = views(log)
    check("The touchscreen's PAT page: no pattern is asked for until it shows, then the one that plays", a["where"] == "" and
          [n for _, n in asks(log)] == ["2", "4"] and 1000 <= asks(log)[0][0] <= 1020, (a, asks(log)))
    check("... its trigs, and since when", (c["index"], c["trigs3"], c["where"], c["stale"]) == ("2", "1,5,9,", "from the Rytm", "0") and
          d["where"] == "from the Rytm 4 s ago", (b, c, d))
    check("... another pattern is fetched, but none with the page closed", e["index"] == "4" and e.get("trigs1") == "7," and "trigs3" not in e, e)
    log = run(head % 480000 + "0 show pat\n96000 rytm trigs 2 3 1 5 9 13\n96000 rytm vel 2 3 1 100\n120000 view pat A\n192000 view pat B\n"
              "192000 play\n240000 rytm vel 2 3 1 90\n264000 rytm vel 2 3 1 80\n288000 rytm vel 2 3 1 70\n")
    a, b = views(log)
    check("... an edit on the Rytm: said at once, read a second after the last one", (a["where"], a["stale"], a["trigs3"]) ==
          ("edited: updates when edits settle", "1", "1,5,9,") and b["trigs3"] == "1,5,9,13,", (a, b))
    check("... while it plays, once in four seconds", len(asks(log)) == 3 and asks(log)[2][0] - asks(log)[1][0] >= 4000, asks(log))
    log = run(head % 384000 + "0 play\n0 show voice\n96000 rytm vel 2 3 1 100\n240000 view pat A\n240000 stop\n336000 view pat B\n")
    a, b = views(log)
    check("... for VOICE's locks alone, not before STOP", len(asks(log)) == 2 and a["where"] == "edited: updates after STOP" and
          b["where"].startswith("from the Rytm"), (a, b, asks(log)))
    log = run(head % 480000 + "0 rytm quiet 1\n0 show pat\n24000 view pat A\n240000 view pat B\n")
    a, b = views(log)
    check("... a Rytm that does not answer: asked twice, then said", len(asks(log)) == 2 and a["where"] == "fetching..." and
          (b["where"], b["stale"]) == ("no answer from the Rytm", "1"), (a, b, asks(log)))


def main():
    global opt
    a = argparse.ArgumentParser()
    a.add_argument("--build", default=os.path.join(HERE, "../../services/build"))
    a.add_argument("--target", default="host", choices=["host", "aarch64"])
    opt = a.parse_args()
    for part in (pads, written, trigs, counts, chop, instances, recording, track_edits, records, full, messages, midi_words, midi_ends, midi_wire, midi_sequenced, midi_realtime, midi_moved, fills, fill_page, fill_guards, effect_locks, unison, keyboards, touch_pattern):
        part()
    sys.exit(failed > 0)


if __name__ == "__main__":
    main()
