#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""SONG in the Play service, end to end: a take recorded, its file, its journal after a power cut, its replay and that
replay undone, against run_play's stand-ins for the Rytm (its working buffers) and the card (a folder). Checked after
upstream's own test (sidecar-firmware core/tests/test_song.cpp).

  check_song.py [--build ../../services/build] [--target host|aarch64]
"""
import argparse
import base64
import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
opt = None
failed = 0
card = None
F = 60                                      # frames a tick at 125 BPM
HEAD = "machine 1 0x00\n480 name SONG TEST\n480 pattern 0 127\n480 05 0 0\n"
DIR = "songs/SONG TEST/"


def run(case, *options, keep=False):
    if not keep:
        shutil.rmtree(card, ignore_errors=True)
        os.mkdir(card)
    with tempfile.NamedTemporaryFile("w", suffix=".case") as f:
        lines = (HEAD + case).splitlines(True)   # what is set up first, then the commands in the order of their frames
        f.writelines(sorted(lines, key=lambda l: int(l.split()[0]) if l[0].isdigit() else -1))
        f.flush()
        cmd = ([] if opt.target == "host" else ["qemu-aarch64-static"]) + [
            f"{opt.build}/{opt.target}/run_play", f"{opt.build}/{opt.target}/play.exb", f.name, "--card", card, *options]
        r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"run_play: {r.returncode}\n{r.stderr}")
    return [l.split() for l in r.stdout.splitlines()]


def check(what, ok, got=None):
    global failed
    print(f"{'ok  ' if ok else 'FAIL'} {what}")
    if not ok:
        failed += 1
        print(f"     got {str(got)[:3000]}")


def said(log, text):
    """The frames of the log lines that have this text."""
    return [int(w[0]) for w in log if w[1] == "log" and text in " ".join(w[2:])]


def of(log, kind):
    return [w for w in log if w[1] == kind]


def files():
    d = f"{card}/{DIR}"
    return sorted(os.listdir(d)) if os.path.isdir(d) else []


def take(name):
    with open(f"{card}/{DIR}{name}") as f:
        return json.load(f)


def put(name, text):
    os.makedirs(f"{card}/{DIR}", exist_ok=True)
    with open(f"{card}/{DIR}{name}", "w") as f:
        f.write(text)


def payload(b64):
    return base64.b64decode(b64)[10:-5]


def buffer(n, seed, first=None):
    b = bytearray((i * 31 + seed * 17 + (i >> 7)) & 127 for i in range(n))
    if first is not None:
        b[0] = first
    return bytes(b)


def kit(seed):
    return buffer(2988, seed)


def pat(seed, links):
    return buffer(14978, seed, links)


def state(log, at=-1):
    """What the Rytm holds, as the last (or at'th) `rytm state` says."""
    all_, one = [], None
    for w in log:
        if w[1] == "is":
            if w[2] == "pattern0":
                one = {}
                all_.append(one)
            one[w[2]] = w[3]
    return all_[at]


# A take on A01 from frame 48000 on: a knob, a mute, the send FX, A02 queued and played, a mark, STOP after 2 bars and a bit
TAKE = """480 fx 3 20
4800 edit song=arm
48000 play
60000 nrpn 2 1 3 5000
61200 nrpn 2 1 3 5100
80400 midi b7 94 1
80400 05 0 1
100200 fx 3 44
120000 midi cd 1
120000 pattern 0 1
140160 switch 1
150000 edit song=mark
180000 nrpn 3 1 4 77
240000 stop
"""
EVENTS = [[0, "play", {"ms": 0}], [200, "p", {"trk": 1, "nrpn": [1, 3], "v": 5000}], [220, "p", {"trk": 1, "nrpn": [1, 3], "v": 5100}],
          [540, "mute", {"mask": 128}], [870, "sc", {"k": "send", "i": 3, "v": 44}], [1200, "pc", {"to": 1}], [1536, "sw", {"from": 0, "to": 1}],
          [1700, "mark", {}], [2200, "p", {"trk": 2, "nrpn": [1, 4], "v": 77}], [3200, "stop", {"ms": 4000}]]


def near(got, want):
    """The same events, each within a tick (a step comes once a millisecond)."""
    return len(got) == len(want) and all(abs(g[0] - w[0]) <= 1 and g[1] == w[1] and (g[2] == w[2] or "ms" in w[2]) for g, w in zip(got, want))


def recording():
    log = run("frames 480000\n" + TAKE)
    check("arm, PLAY, knobs, a mute, a pattern change, STOP: one file, take-001.json", files() == ["take-001.json"], (files(), log))
    t = take("take-001.json")
    check("... its events at their ticks", near(t["events"], EVENTS), t["events"])
    check("... upstream's format, the project's name, the length", (t["format"], t["version"], t["project"], t["name"]) ==
          ("sidecar-song", 1, "SONG TEST", "take-001") and abs(t["length"] - 3200) <= 1, {k: t[k] for k in t if k not in ("events", "start")})
    s = t["start"]
    check("... the start: pattern, tempo, the Rytm's kit, pattern and settings as it sent them, the send FX",
          s["pattern"] == 0 and s["tempo"] == 125 and payload(s["rytm_sysex"]["kit_x"]) == kit(0) and
          payload(s["rytm_sysex"]["pattern_x"]) == pat(40, 0) and payload(s["rytm_sysex"]["settings_x"]) == buffer(1204, 90) and
          s["sidecar"]["send_fx"]["send"][1] == [0, 20], s)
    check("... the MIDI CONFIG read from the GLOBAL", t["midi_config"]["read"] == 1 and t["midi_config"]["param"] == "nrpn" and
          t["midi_config"]["track_ch"] == list(range(1, 13)) and t["midi_config"]["auto_ch"] == 14, t["midi_config"])
    a = [w for w in of(log, "job") if w[2] == "append" and w[-3].endswith(".jsonl")]
    check("... the journal went out while it played, not at STOP only", len(a) >= 3 and int(a[0][0]) < 60000, of(log, "job"))
    log = run("frames 480000\n" + TAKE + "300000 edit song=arm\n400000 edit song=disarm\n", keep=True)
    check("the next takes are numbered on", files() == ["take-001.json", "take-002.json"] and said(log, "arming take-003"), files())
    log = run("frames 480000\n4800 edit song=arm\n48000 play\n94080 pause\n144000 play 1\n148800 midi b1 16 9\n192000 stop\n")
    e = take("take-001.json")["events"]
    check("a pause freezes the time", [x[1] for x in e] == ["play", "pause", "cont", "cc", "stop"] and abs(e[1][0] - 768) <= 1 and
          abs(e[2][0] - 768) <= 2 and abs(e[3][0] - 848) <= 2 and abs(e[4][0] - 1568) <= 2, e)
    log = run("frames 400000\nmachine 5 0x3a\n4800 edit song=arm\n48000 play\n60000 knob 5 1 33\n60000 midi b4 16 33\n70000 midi b4 17 5\n192000 stop\n")
    e = take("take-001.json")["events"]
    check("GRANULAR's SRC is recorded at 14 bits from the box's value, its 7-bit CC is not",
          [x[1:] for x in e[1:-1]] == [["src", {"trk": 4, "v": 33 * 128}], ["cc", {"ch": 5, "n": 17, "v": 5}]], e)
    log = run("frames 300000\n1000 rytm global 0\n4800 edit song=arm\n48000 edit song\n60000 edit song=disarm\n")
    check("a MIDI CONFIG that sends nothing is said", said(log, "armed: check the MIDI CONFIG") and not files(), log)
    log = run("frames 900000\n1000 rytm quiet 1\n4800 edit song=arm\n")
    check("a Rytm that does not answer is asked again, four times each",
          [w[2] for w in of(log, "ask")][:5] == ["x6d"] * 4 + ["x68"], of(log, "ask"))


def power_cut():
    log = run("frames 480000\n130000 card cut 100\n" + TAKE)
    check("the power cut while the journal is written", files() == ["take-001.jsonl"] and log[-1][1:] == ["power", "cut"], (files(), log[-3:]))
    lines = open(f"{card}/{DIR}take-001.jsonl").read()
    log = run("frames 300000\n100000 edit song=next\n200000 edit song\n", keep=True)
    t = take("take-001.json") if "take-001.json" in files() else {}
    whole = [json.loads(l) for l in lines.split("\n")[1:-1]]
    check("... afterwards the take is there with what the journal had, and no journal", files() == ["take-001.json"] and
          t.get("recovered") == 1 and t["events"] == whole and len(whole) >= 2, (files(), t.get("events")))
    check("... and it loads", said(log, "loaded take-001"), log)
    put("take-007.jsonl", '{"format":"sidecar-song","version":1,"journal":1,"project":"X","na')
    log = run("frames 200000\n100000 edit song=arm\n", keep=True)
    check("a journal with no whole header is set aside, and its number is not used again",
          "take-007.jsonl.bad" in files() and "take-007.jsonl" not in files() and said(log, "cannot recover"), (files(), log))
    # STOP, then a cut at each of the jobs that turn the journal into the song: something whole is always there
    for n in range(1, 6):
        log = run(f"frames {240000 + n * 144 + 40}\n" + TAKE)
        had = files()
        run("frames 200000\n", keep=True)
        t = take("take-001.json") if "take-001.json" in files() else {}
        check(f"power off {n} card jobs after STOP: the take is whole at the next start", files() == ["take-001.json"] and
              near(t["events"], EVENTS), (had, files(), t.get("events")))


def card_trouble():
    log = run("frames 700000\n100000 card fail 2\n" + TAKE)
    check("two card errors under the journal: written again, no line twice or missing", files() == ["take-001.json"] and
          said(log, "cannot write the journal") and near(take("take-001.json")["events"], EVENTS), (files(), log))
    log = run("frames 700000\n239990 card fail 1000\n" + TAKE)
    check("the card gone at STOP: said, and the journal stays", files() == ["take-001.jsonl"] and said(log, "could not write take-001.json"), (files(), log))
    run("frames 200000\n", keep=True)
    check("... for the next start", files() == ["take-001.json"] and near(take("take-001.json")["events"][:7], EVENTS[:7]), files())
    log = run("frames 480000\n1000 card fail 1000\n" + TAKE)
    check("no card at all: SONG says so and ends", said(log, "could not write") and not files(), log)


# Then the Rytm goes on: other kits and patterns there; the take replayed onto them. A03 (2) selected
CHANGED = "300000 rytm own 0 60\n300000 rytm own 1 64\n300000 rytm own 2 68\n300000 rytm at 2\n300100 rytm state 0\n"
REPLAY = CHANGED + "310000 edit song=replay\n312000 edit song=confirm\n"


def replaying():
    log = run("frames 900000\n" + TAKE + REPLAY + "420000 rytm state 0\n432000 play\n")
    t = take("take-001.json")
    b = [take(f) for f in (".backup-1.json", ".backup-1-1.json", ".backup-1-2.json")]
    check("a confirmed replay backs up the pattern selected and the two the take plays",
          [x["start"]["pattern"] for x in b] == [2, 0, 1] and
          [payload(x["start"]["rytm_sysex"]["kit_x"]) for x in b] == [kit(68), kit(60), kit(64)] and
          [payload(x["start"]["rytm_sysex"]["pattern_x"]) for x in b] == [pat(69, 2), pat(61, 0), pat(65, 1)], [x["start"]["pattern"] for x in b])
    first = int(of(log, "set")[0][0])
    check("... the files on the card before anything is written to the Rytm",
          max(int(w[0]) for w in of(log, "job") if ".backup-1" in w[-3]) <= first, (first, of(log, "job")))
    check("... then pattern, kit, both verified", [w[2] for w in of(log, "set")] == ["5a", "58"] and said(log, "restored (kit and pattern verified)"), of(log, "set"))
    st = state(log)
    check("... and the Rytm is as at the take's start, but for its settings", st["pattern0"] != state(log, 0)["pattern0"] and
          st["kit1"] == state(log, 0)["kit1"] and st["settings"] == state(log, 0)["settings"], st)
    box = [(int(w[0]), " ".join(w[2:])) for w in of(log, "box") if int(w[0]) >= 432000]
    at = {}
    for f, m in box:
        at.setdefault(m, f)
    late = lambda m, tick: m in at and -60 <= at[m] - (432000 + tick * F) <= 200
    check("PLAY: the knob, the mute and the program change come at their ticks",
          late("b1 06 27", 200) and late("b1 26 6c", 220) and late("b7 5e 01", 540) and late("cd 01", 1200) and late("b2 26 4d", 2200), box)
    check("... the send FX go to the mod", [w[3:] for w in of(log, "tell") if w[2:5] == ["64", "01", "03"]] == [["01", "03", "00", "03", "2c"]], of(log, "tell")[-8:])
    check("... and the Rytm is stopped where the take was", late("fc", 3200) and said(log, "replay at its end: STOP sent"), box[-3:])
    return log


def told_back(log):
    """Each dump written to the Rytm, and the 64 01 05 straight before it: (its kind, whether that names it)."""
    out, last = [], None
    for w in log:
        if w[1] == "tell":
            last = w[2:]
        elif w[1] in ("set", "write"):
            kind = w[2] if w[1] == "set" else "54"
            out.append((kind, bool(last and last[:4] == ["64", "01", "05", kind] and len(last) == 7)))
            last = None
    return out


def numbers():
    """core-ar2 gives a kit it takes other record numbers: that is no difference, everything next to them is."""
    log = run("frames 1300000\n" + TAKE + REPLAY + "432000 play\n710000 edit song=undo\n")
    b = told_back(log)
    check("the mod is told of each kit and pattern straight before it is written back, in the replay and the undo",
          [k for k, _ in b[:2]] == ["5a", "58"] and len(b) >= 7 and all(ok for k, ok in b if k != "5c"), b)
    unpacked = {"a sound's number": (46 + 162 * 3 + 0x70, 0xFF, 0), "its last four bits": (46 + 162 * 3 + 0x71, 0xF0, 0), "the kit's number": (0x816, 0xFF, 0),
                "its last bit": (0x817, 0x80, 0), "the bits after a sound's": (46 + 162 * 3 + 0x71, 0x0F, 1), "those after the kit's": (0x817, 0x7F, 1),
                "the byte before a sound's": (46 + 0x6F, 0xFF, 1), "the byte before the kit's": (0x815, 0xFF, 1),
                "the same place past the last sound": (46 + 162 * 12 + 0x70 - 0x40, 0xFF, 1), "the same place before the first": (46 + 0x70 - 162 + 60, 0xFF, 1)}
    for what, (k, bits, differs) in unpacked.items():
        for at, m in ((k // 7 * 8 + 1 + k % 7, bits & 127), (k // 7 * 8, (bits >> 7) << (6 - k % 7))):
            for bit in (1 << i for i in range(7)):
                if not m & bit:
                    continue
                # (the pattern, written first, takes no harm: the kit is the second dump written)
                log = run("frames 420000\n" + TAKE + CHANGED + f"310000 edit song=replay\n312000 edit song=confirm\n310000 rytm garblekit 1 {at} {bit}\n")
                bad = bool(said(log, "restore not verified: kit differs, pattern ok"))
                if bad != bool(differs) or bool(said(log, "restored (kit and pattern verified)")) == bad:
                    return check(f"{what} (byte {at}, bit {bit}): {'' if differs else 'not '}a difference", False, log[-6:])
        check(f"{what}: {'a difference' if differs else 'no difference'}", True)


def undoing():
    log = run("frames 1300000\n" + TAKE + REPLAY + "432000 play\n700000 rytm state 0\n710000 edit song=undo\n900000 rytm state 0\n")
    before, played, after = state(log, 0), state(log, 1), state(log, 2)
    check("UNDO: every kit and pattern as before the replay", before == after and before != played and said(log, "replay undone (3 patterns"), (before, played, after, log[-20:]))
    check("... and it is offered once", said(run("frames 1300000\n" + TAKE + REPLAY + "432000 play\n710000 edit song=undo\n950000 edit song=undo\n"), "no replay to undo"))
    for what, line in (("an edit on the Rytm", "720000 midi b1 16 5"), ("another pattern", "720000 pattern 3 127"), ("the send FX", "720000 fx 5 9"),
                       ("another project", "720000 name OTHER")):
        log = run("frames 1300000\n" + TAKE + REPLAY + f"432000 play\n{line}\n730000 edit song=undo\n")
        check(f"... no more after {what}", said(log, "no longer offered") and len(of(log, "set")) == 2, log[-12:])
    log = run("frames 2300000\n" + TAKE + REPLAY + "432000 play\n")
    e = said(log, "no longer offered (30 s stopped)")
    end = said(log, "replay at its end")
    check("... or 30 s after the end", e and abs(e[0] - end[0] - 30 * 48000) < 4800, (e, end))
    # the settings too, when they were replayed
    log = run("frames 1300000\n" + TAKE + CHANGED + "309000 edit song=settings:on\n310000 edit song=replay\n312000 edit song=confirm\n"
              "432000 play\n710000 edit song=undo\n")
    check("with settings:on the settings are written, and put back", [w[2] for w in of(log, "set")].count("5c") == 2 and said(log, "replay undone"), of(log, "set"))
    # the pattern the take writes names another kit than the one there: that kit is saved first and comes back
    log = run("frames 1300000\n" + TAKE + "300000 rytm links 0 5\n300000 rytm own 5 90\n300000 rytm links 5 5\n300100 rytm state 0\n"
              "310000 edit song=replay\n312000 edit song=confirm\n432000 play\n700000 edit song=undo\n900000 rytm state 0\n")
    check("a kit only the take's pattern names is backed up before it is written", "kit2_x" in take(".backup-1-1.json")["start"]["rytm_sysex"] or
          "kit2_x" in take(".backup-1.json")["start"]["rytm_sysex"], files())
    check("... and undone too", state(log, 0) == state(log, 1) and said(log, "replay undone"), (state(log, 0), state(log, 1), log[-20:]))


def refusing():
    log = run("frames 700000\n" + TAKE + CHANGED + "310000 edit song=replay\n311000 card fail 1000\n312000 edit song=confirm\n600000 rytm state 0\n")
    check("no card for the backup: nothing is written to the Rytm", not of(log, "set") and said(log, "nothing written") and state(log, 0) == state(log, 1), log[-12:])
    check("... and its pattern is the one it had", [" ".join(w[2:]) for w in of(log, "box")][-1:] == ["cd 02"], of(log, "box"))
    log = run("frames 700000\n" + TAKE + CHANGED + "310000 edit song=replay\n312000 edit song=confirm\n312480 edit song=cancel\n600000 rytm state 0\n")
    check("cancelled during the backup: the same", not of(log, "set") and state(log, 0) == state(log, 1) and said(log, "cancelled"), log[-12:])
    log = run("frames 1200000\n" + TAKE + CHANGED + "310000 edit song=replay\n312000 edit song=confirm\n312480 edit song=cancel\n330000 edit song=replay\n"
              "332000 edit song=confirm\n600000 edit song=undo\n900000 rytm state 0\n")
    check("... and the next confirm and its undo work", said(log, "replay undone") and state(log, 0) == state(log, 1), log[-20:])
    log = run("frames 700000\n" + TAKE + CHANGED + "310000 edit song=replay\n312000 play\n313000 edit song=confirm\n")
    check("while the Rytm plays it is not replayed", said(log, "stop the Rytm first") and not of(log, "set"), log[-8:])
    log = run("frames 1200000\n" + TAKE + CHANGED + "310000 rytm garble 1\n310000 edit song=replay\n312000 edit song=confirm\n600000 edit song=undo\n900000 rytm state 0\n")
    check("a kit or pattern that reads back wrong is said, and the undo puts all back",
          said(log, "restore not verified") and said(log, "replay undone") and state(log, 0) == state(log, 1), log[-20:])
    log = run("frames 1500000\n" + TAKE + CHANGED + "309000 rytm quiet 1\n310000 edit song=replay\n312000 edit song=confirm\n")
    check("a Rytm that does not answer: nothing written", not of(log, "set") and said(log, "nothing written"), log[-8:])
    # FILL and SONG keep out of each other's way
    fill = "raw 65 01 01 00 00 01 00 00 00 01 00 00 00 05 00"
    log = run("frames 700000\n480 rytm trigs 0 1 1 5\n" + TAKE + "300000 pattern 0 127\n310000 edit song=replay\n312000 edit song=confirm\n312500 " + fill + "\n")
    check("no FILL while a replay is being set up", [w[5] for w in of(log, "tell") if w[2] == "65"] == ["02"], [w for w in of(log, "tell") if w[2] == "65"])
    log = run("frames 200000\n480 rytm trigs 0 1 1 5\n4800 " + fill + "\n4900 edit song=arm\n")
    check("no arming while a FILL writes", said(log, "a FILL is writing the pattern: not armed"), log)
    # a pattern the take does not play is not in the backup: the replay reaching it ends the undo
    log = run("frames 900000\n" + TAKE + REPLAY + "432000 play\n460000 pattern 0 5\n480000 switch 5\n")
    check("the replay on a pattern not backed up: the undo ends", said(log, "UNDO ended: the replay reached A06"), log[-10:])


def reading():
    run("frames 480000\n" + TAKE)
    t = open(f"{card}/{DIR}take-001.json").read()
    head, rest = t.split('"events":[\n')
    big = [[i, "p", {"trk": i % 12, "nrpn": [1, i % 40], "v": i % 16384}] for i in range(65536)]
    text = lambda ev: head.replace("take-001", "take-002") + '"events":[\n' + ",\n".join(json.dumps(e, separators=(",", ":")) for e in ev) + "\n]}\n"
    shutil.rmtree(card), os.mkdir(card)
    put("take-002.json", text(big))
    log = run("frames 960000\n48000 edit song=load:take-002\n900000 edit song\n", keep=True)
    out = bytes(int(x, 16) for x in of(log, "tell")[-1][4:]).decode()
    check("a take of 65536 events (3 MB) loads", said(log, "loaded take-002") and "65536 events" in out, (out, log[-5:]))
    for what, body, why in (("one event more", text(big + big[:1]), "too many events"), ("cut in the middle", text(big)[:100000], "bad event"),
                            ("another program's JSON", '{"format":"other"}', "bad header"), ("a dump that is no base64", t.replace('"kit_x":"8', '"kit_x":"!'), "bad header")):
        put("take-002.json", body)
        log = run("frames 960000\n48000 edit song=load:take-002\n900000 edit song=replay\n", keep=True)
        check(f"... {what}: refused, and nothing to replay", said(log, "cannot read the take: " + why) and said(log, "no take to replay"), log[-5:])
    put("take-002.json", json.dumps(json.loads(t), indent=1))
    log = run("frames 960000\n48000 edit song=load:take-002\n100000 edit song=replay\n102000 edit song=confirm\n", keep=True)
    check("the same take written by another program (other spaces) loads and restores", said(log, "restored (kit and pattern verified)"), log[-9:])


def main():
    global opt, card
    a = argparse.ArgumentParser()
    a.add_argument("--build", default=os.path.join(HERE, "../../services/build"))
    a.add_argument("--target", default="host")
    a.add_argument("parts", nargs="*")
    opt = a.parse_args()
    with tempfile.TemporaryDirectory() as d:
        card = d + "/card"
        for f in (recording, power_cut, card_trouble, replaying, numbers, undoing, refusing, reading):
            if not opt.parts or f.__name__ in opt.parts:
                f()
    print(f"{failed} FAIL")
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
