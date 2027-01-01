# SPDX-License-Identifier: GPL-3.0-or-later
"""The auto sampler (services/library/autosamp.h): LIBRARY plays notes, RECORDER takes them, and they become an instrument on
the card. The mod's part is here: the spare machine comes and goes as it is asked for. What the loop finder gives is compared
with upstream's code in samp_check.cpp."""
import math

import pytest
from lib_world import CODEC, SPARE, needs_c, t
from test_recorder import AMP
from test_sampler import Samp, regions, wav

pytestmark = needs_c
COMPUTER = CODEC.const["NOTE_SRC_COMPUTER"]
IDLE, TAKING, WRITING, DONE, FAILED, CANCELLED = range(6)
WORDS = ("idle", "taking", "writing", "done", "failed", "cancelled")
MACHINES = ("6-OP FM", "JUNO")
KEY = {"C": 0, "D": 2, "E": 4, "F": 5, "G": 7, "A": 9, "B": 11}


def key(name):                                                    # "Cs4"
    return KEY[name[0]] + (name[1] == "s") + 12 * (int(name[1 + (name[1] == "s"):]) + 1)


def read(path):
    """A sample's (channels, frames, loop): the loop's first and last frame, None without; its key is the name's."""
    b = path.read_bytes()
    if b[36:40] != b"smpl":
        return (*wav(path), None)
    w = [int.from_bytes(b[k:k + 4], "little") for k in range(44, 104, 4)]
    n = int.from_bytes(b[108:112], "little")
    assert w[7] == 1 and w[3] == key(path.name.split("_")[-3]) and b[104:108] == b"data" and len(b) == 112 + n + n % 2
    v = [int.from_bytes(b[k:k + 3], "little", signed=True) / 8388608 for k in range(112, 112 + n, 3)]
    ch = b[22]
    return ch, list(zip(*[v[c::ch] for c in range(ch)])), (w[11], w[12])


def period(f, at, hz):
    """The best lag near hz: the note it plays."""
    n, x = 2400, f[at:at + 6000]
    lags = range(int(48000 / hz * 0.9), int(48000 / hz * 1.1) + 1)
    return 48000 / max(lags, key=lambda k: sum(x[i] * x[i + k] for i in range(0, n, 3)))


class Auto(Samp):
    def __init__(self, card, **kw):
        self.spare, self.heard_of, self.comes = 0, 0, True
        super().__init__(card, spares=MACHINES, **kw)

    def tick(self, ms=10):
        """The mod's part: 'P' 'V' 1 or 2, the machine it wants; 0 none."""
        for _ in range(ms // 10):
            self.w.run(10)
            news, self.heard_of = self.mod.msgs[self.heard_of:], len(self.mod.msgs)
            for _, m in news:
                if m[:2] == b"PV":
                    self.spare = m[2]
                    if m[2] and self.comes:
                        self.mod.set_parts(SPARE, [[MACHINES[m[2] - 1], 1, 1]])
                    elif SPARE in self.mod.grants:
                        self.mod.release(SPARE)

    def plan(self, *words):
        for w in words:
            said = self.pool(f"asamp={w}")
            assert said.split(": ")[1].split()[0] in WORDS, said

    def asamp(self, *states, ms=60000):
        """Until it is in one of these states; the page's status of it."""
        for _ in range(ms // 50):
            self.tick(50)
            self.heard()                                         # (the page reads all along, as a browser does)
            if self.pool("asamp").split()[1] in [WORDS[s] for s in states]:
                self.tick(1000)                                   # (the page is told twice a second)
                return self.now()["asamp"]
        raise AssertionError(self.pool("asamp"))

    def made(self, name):
        """The instrument's regions with their files' frames."""
        d = self.shared / "MULTISAMPLE" / name
        rows = regions(d / f"{name}.sfz")
        assert sorted(p.name for p in (d / "samples").iterdir()) == sorted(r["sample"] for r in rows)
        got = [(r, *read(d / "samples" / r["sample"])) for r in rows]
        for r, _, _, loop in got:
            assert (r["loop_mode"], r.get("loop_start"), r.get("loop_end")) == (("loop_sustain", *map(str, loop)) if loop else ("no_loop", None, None))
        return got

    def left(self):
        return [p.name for d in ("autosamp", "sampler") for p in (self.shared.parent / "boxes").glob(f"*/*/library/{d}/*")]


@pytest.fixture
def x(tmp_path):
    return Auto(tmp_path)


def test_a_juno_patch_becomes_an_instrument(x):
    x.plan("src:juno:3", "notes:48:60:12", "vel:60,120", "hold:300", "tail:1000", "loop:off", "name:pad one", "start")
    s = x.asamp(TAKING, ms=2000)
    assert s["total"] == 4 and s["label"].endswith("/4") and x.refused("samp=arm").startswith("busy: the auto-sampler records")
    assert x.refused("asamp=start").startswith("busy: ")
    s = x.asamp(DONE, FAILED)
    assert (s["error"], s["written"], s["name"], s["sfz"]) == ("", 4, "pad_one", "/MULTISAMPLE/pad_one/pad_one.sfz")
    assert x.spare == 0 and x.left() == []
    got = x.made("pad_one")
    assert [(r["lokey"], r["hikey"], r["pitch_keycenter"], r["lovel"], r["hivel"]) for r, *_ in got] == [
        ("0", "54", "48", "1", "90"), ("0", "54", "48", "91", "127"), ("55", "127", "60", "1", "90"), ("55", "127", "60", "91", "127")]
    tops = []
    for r, ch, f, _ in got:
        f = [v[0] for v in f]
        hz = 440 * 2 ** ((int(r["pitch_keycenter"]) - 69) / 12)
        assert ch == 1 and abs(f[0]) > 1e-5 and r["loop_mode"] == "no_loop"
        assert 1200 * abs(math.log2(period(f, 4800, hz) / hz)) < 40, r["sample"]   # (a lag is whole frames)
        tops.append(max(map(abs, f)))
    assert max(tops) == pytest.approx(0.891, abs=1e-3)            # one gain for all of them
    x.w.run(3000)
    assert [r[4] for r in x.bank("inst", "A")["rows"]] == ["/shared/MULTISAMPLE/pad_one/pad_one.sfz"]
    assert x.sample(ms=200)[0]["error"] == ""                     # the sampler is free again


def test_a_sustained_note_of_fm_gets_a_loop(x):
    """The factory's first voice that holds: its loop goes round without a step."""
    looped = []
    for pat in (12, 17, 33):
        x.plan(f"src:fm:{pat}", "notes:60:60", "vel:100", "hold:1500", "tail:1500", f"name:fm{pat}", "start")
        s = x.asamp(DONE, FAILED)
        assert s["error"] == "" and s["written"] == 1
        (r, _, f, loop), = x.made(f"fm{pat}")
        assert s["loops"] == (loop is not None) and (r["lokey"], r["hikey"], r["lovel"], r["hivel"]) == ("0", "127", "1", "127")
        if loop:
            a, b = loop
            f = [v[0] for v in f]
            steps = [abs(p - q) for p, q in zip(f[a:b], f[a + 1:b + 1])]
            assert 12000 < b < 72000 and b - a >= 4790 and abs(f[b] - f[a]) <= 1.5 * max(steps)
            looped.append(pat)
    assert looped


def test_a_copy_of_what_a_voice_plays(tmp_path):
    """JUNO on the box's first track is upstream's voice 1; a knob turned away from its patch is copied too."""
    y = Auto(tmp_path, machine="JUNO")
    for i, v in enumerate((5, 127, 0, 0, 0, 64, 10, 127)):
        turn(y, i, v)
    y.w.run(300)
    turn(y, 1, 20)                                         # CUT, nearly shut
    y.w.run(300)
    y.plan("src:voice:1", "notes:60:60", "vel:100", "hold:300", "tail:500", "loop:off", "start")
    s = y.asamp(DONE, FAILED)
    assert s["error"] == "" and s["name"].startswith("JUNO_") and y.spare == 0
    dark = brightness(y.made(s["name"])[0][2])
    y.plan("src:juno:5", "name:own", "start")
    assert y.asamp(DONE, FAILED)["error"] == ""
    assert brightness(y.made("own")[0][2]) > 2 * dark
    y.plan("src:voice:2", "start")
    assert y.asamp(DONE, FAILED)["error"] == "voice 2 plays neither 6-OP FM nor JUNO"


def turn(y, i, v):
    t.param(y.w, y.voice, i, v * 128)


def brightness(f):
    x = [v[0] for v in f[4800:9600]]
    return sum(abs(a - b) for a, b in zip(x, x[1:])) / sum(map(abs, x))


def notes(got):
    return [m[1:] for m in got if m[1] & 0xE0 == 0x80]


def test_a_synth_on_usb_a_is_cut_by_its_latency(x):
    """The first device there is gets its notes, its sound comes 30 ms later."""
    x.pi.input(x.w.port, 0, 0, 0)
    x.plan("src:track:3:5", "start")
    s = x.asamp(FAILED)
    assert (s["name"], s["error"]) == ("RYTM_RS", "nothing takes its notes")
    x.plan("src:ext:dev:5:l", "notes:60:60", "vel:90,30", "rr:2", "hold:200", "tail:200", "gap:50", "loop:off")
    assert x.refused("asamp=start").startswith("no USB MIDI device")
    x.pi.midi_plug(3, "SYNTH")
    x.pi.midi_plug(5, "ANOTHER")
    x.w.run(50)
    x.plan("start")
    on = []
    for _ in range(1500):
        x.tick(10)
        for m in notes(x.pi.midi_out()):
            if m[0] == 0x84 and not on:                           # (it asked who is there)
                continue
            on.append(m)
            x.tick(30)
            x.pi.input(x.w.port, 0, 100 if m[0] == 0x94 else 0, AMP if m[0] == 0x94 else 0)
        if x.pool("asamp").split()[1] in ("done", "failed"):
            break
    s = x.asamp(DONE, FAILED)
    assert s["error"] == "" and s["name"] == "EXT_CH5" and s["written"] == 4 and x.spare == 0
    assert on == [(0x94, 60, 30), (0x84, 60, 0)] * 2 + [(0x94, 60, 90), (0x84, 60, 0)] * 2
    assert 28 <= s["latMs"] <= 62
    got = x.made("EXT_CH5")
    assert [(r["lovel"], r["hivel"], r["seq_length"], r["seq_position"]) for r, *_ in got] == [
        ("1", "60", "2", "1"), ("1", "60", "2", "2"), ("61", "127", "2", "1"), ("61", "127", "2", "2")]
    for r, ch, f, _ in got:
        first = next(i for i, v in enumerate(f) if v[0])
        assert ch == 1 and first < 20 * 48


def rytm(x):
    """The box's own MIDI, which the runtime's loop has and this bench does not: its tracks as measured on a Rytm, notes 0 to
    11 each a track and 12 to 59 the selected one; the sound comes into the box's channel 0."""
    got = []

    def take(_, m):
        got.append(tuple(m))
        on = m[0] & 0xF0 == 0x90 and m[1] < 60
        x.pi.input(x.w.port, 0, 100 if on else 0, AMP if on else 0)
        return True
    x.pi.box_midi(take)
    return got


def test_a_track_of_the_rytm_by_its_own_note(x):
    x.pi.input(x.w.port, 0, 0, 0)
    got = rytm(x)
    x.plan("src:track:3:5", "vel:100", "hold:200", "tail:200", "gap:50", "loop:off", "start")
    s = x.asamp(DONE, FAILED)
    assert (s["name"], s["error"], s["written"]) == ("RYTM_RS", "", 1)
    assert got == [(0x94, 2, 100), (0x84, 2, 0)]
    (r, *_), = x.made("RYTM_RS")
    assert (r["pitch_keycenter"], r["lokey"], r["hikey"]) == ("60", "0", "127")


def test_a_track_chromatically_by_the_notes_it_plays(x):
    """It sounds two octaves over its MIDI note, from 36 to 83: the plan's other notes are left out."""
    x.pi.input(x.w.port, 0, 0, 0)
    got = rytm(x)
    x.plan("src:track:3:14:chro", "notes:24:96:24", "vel:100", "hold:200", "tail:200", "gap:50", "loop:off", "start")
    s = x.asamp(DONE, FAILED)
    assert s["error"] == "" and [m[:2] for m in got if m[0] == 0x9D] == [(0x9D, 24), (0x9D, 48)]
    assert [r["pitch_keycenter"] for r, *_ in x.made("RYTM_RS")] == ["48", "72"]
    x.plan("notes:84:96")
    assert x.refused("asamp=start").startswith("a track plays notes 36 to 83")


def test_another_project_does_not_cost_a_run(x):
    x.plan("src:juno:0", "notes:48:60:12", "vel:100", "hold:400", "tail:200", "loop:off", "start")
    x.tick(1500)
    x.w.box.set_project(0x22, "TWO")
    s = x.asamp(DONE, FAILED)
    assert s["error"] == "" and s["written"] == 2


def test_an_external_synth_in_stereo(x):
    x.plan("src:ext:usb:3:lr", "notes:c3:c4:12", "vel:100", "hold:200", "tail:200", "gap:50", "loop:off")
    assert x.refused("asamp=start").startswith("no computer on the USB MIDI port")
    x.pi.midi_plug(COMPUTER, "")
    x.w.run(50)
    x.pi.midi_out()
    x.plan("start")
    s = x.asamp(DONE, FAILED)
    assert s["error"] == "" and s["name"] == "EXT_CH3" and s["written"] == 2
    assert notes(x.pi.midi_out())[-4:] == [(0x92, 48, 100), (0x82, 48, 0), (0x92, 60, 100), (0x82, 60, 0)]
    for _, ch, f, _ in x.made("EXT_CH3"):
        assert ch == 2 and max(abs(v[1]) for v in f) > max(abs(v[0]) for v in f) > 0.5


def test_cancelled_or_failed_it_leaves_nothing(x):
    x.plan("src:juno:3", "notes:48:72:3", "hold:300", "tail:500", "name:gone", "start")
    x.asamp(TAKING, ms=2000)
    x.tick(1500)
    x.plan("cancel")
    assert x.asamp(CANCELLED, ms=1000) and x.spare == 0
    x.tick(1000)
    assert x.left() == [] and not (x.shared / "MULTISAMPLE" / "gone").exists()
    x.plan("notes:48:48", "start")                                # at once again, and cut off while it writes
    x.asamp(WRITING)
    x.plan("cancel")
    x.tick(1000)
    assert x.now()["asamp"]["state"] == CANCELLED and x.left() == [] and not (x.shared / "MULTISAMPLE" / "gone").exists()
    x.comes = False
    x.plan("start")
    assert x.asamp(FAILED)["error"] == "the Expander has no room for the machine that plays it"
    x.plan("notes:0:127:1", "vel:20,40,60,80,100", "hold:100", "tail:100")
    assert x.refused("asamp=start").startswith("more than 512 takes")
    x.plan("vel:100", "hold:9000", "tail:9000")
    assert "at most 96" in x.refused("asamp=start")


def test_the_same_name_again_takes_the_place_of_the_first(x):
    x.plan("src:juno:3", "notes:60:60", "hold:200", "tail:500", "loop:off", "name:two", "start")
    assert x.asamp(DONE, FAILED)["error"] == ""
    first = x.made("two")[0][2]
    x.plan("hold:600", "start")
    assert x.asamp(TAKING) and x.asamp(DONE, FAILED)["error"] == ""
    assert len(x.made("two")[0][2]) > len(first)
