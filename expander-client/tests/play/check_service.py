#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""What the Play service does that has no counterpart in upstream's sequencer to compare with (check_play.py has that):
pads and trigs, its messages to the mod, the render instances a track was granted, and its records. Each check runs a small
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
    check("the box's own turn of a locked knob does not undo the lock, and is what comes back after it", p[:2] == [9, 9] and p[-1] == 33, p)
    log = run(head + "480 edit seq=track:1:on\n480 edit seq=step:1:1:48:100\n4800 play\n5400 reset\n6000 stop\n")
    check("a RESET ends what sounds", len(offs(log)) == 1 and offs(log)[0][0] <= 5400 + 60, log)


def main():
    global opt
    a = argparse.ArgumentParser()
    a.add_argument("--build", default=os.path.join(HERE, "../../services/build"))
    a.add_argument("--target", default="host", choices=["host", "aarch64"])
    opt = a.parse_args()
    for part in (pads, trigs, instances, recording, records, full, messages):
        part()
    sys.exit(failed > 0)


if __name__ == "__main__":
    main()
