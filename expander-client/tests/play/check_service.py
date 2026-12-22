#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""What the Play service does that has no counterpart in upstream's sequencer to compare with (check_play.py has that):
pads and trigs, its messages to the mod, the render instances a track was granted, its records, and the MIDI machine. Each check runs a small
case through run_play and says what must come out.

  check_service.py [--build ../../services/build] [--target host|aarch64]
"""
import argparse
import os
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
    log = run(head + "4800 note 1 60 100\n9600 note 1 64 90\n9600 note 1 60 0\n14400 note 1 64 0\n")
    check("pads on PLAITS are mono: the second takes the first one's instance, and its late off ends nothing",
          [o[1:] for o in ons(log, "1.")] == [(60, 100, "@1.0"), (64, 90, "@1.0")] and [o[1] for o in offs(log, "1.")] == [64], log)
    check("... and a melody is no chord", not tells(log, "28"), tells(log, "28"))
    log = run(head + "4800 note 2 60 100\n5040 note 2 64 90\n5040 note 2 60 0\n5280 note 2 67 80\n5280 note 2 64 0\n19200 note 2 67 0\n")
    check("the Rytm's mono pads: an off that comes with the next on keeps its note until the last pad lifts",
          [o[1] for o in ons(log, "2.")] == [60, 64, 67] and sorted(o[1] for o in offs(log, "2.")) == [60, 64, 67] and
          min(o[0] for o in offs(log, "2.")) >= 19200, log)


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


def recording():
    head = "machine 1 0x00\nbpm 125\nframes 400000\n480 edit seq=track:1:on\n480 edit seq=seed:1\n"
    # step 4 starts at 6144 + 4 x 5760 = 29184 on the box; what the player hears then was sent 386 frames before
    log = run(head + "480 6 1 0\n6144 play\n29184 note 1 60 77\n34944 note 1 60 0\n380000 stop\n")
    n = ons(log)
    check("a pad played while the box records live is a note of the next loops, at its place in the step",
          len(n) >= 3 and all(o[1:3] == (60, 77) for o in n) and n[1][0] - n[0][0] > 80000 and n[2][0] - n[1][0] == 16 * 5760, n)
    log = run(head + "6144 play\n29184 note 1 60 77\n34944 note 1 60 0\n380000 stop\n")
    check("without REC it is only played", len(ons(log)) == 1, ons(log))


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
    p = [(float(w[4])) for w in log if w[1] == "param" and w[5] == "@1.0"]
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


def main():
    global opt
    a = argparse.ArgumentParser()
    a.add_argument("--build", default=os.path.join(HERE, "../../services/build"))
    a.add_argument("--target", default="host", choices=["host", "aarch64"])
    opt = a.parse_args()
    for part in (pads, trigs, instances, recording, records, full, messages, midi_words, midi_ends, midi_wire, midi_sequenced):
        part()
    sys.exit(failed > 0)


if __name__ == "__main__":
    main()
