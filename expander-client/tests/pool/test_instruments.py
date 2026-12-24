# SPDX-License-Identifier: GPL-3.0-or-later
"""MULTISAMPLE's instruments end to end (port plan WP5.2, `make pooltest`): an .sfz and its samples on the card, a row of
the project's INSTRUMENTS list, LIBRARY that reads it, loads the samples into expander-core's BOX POOL and sends the
regions to the voices, and what is heard against upstream 0.5.3's renders of the same instruments (REFS)."""
import shutil
import struct

import pytest

import crt
import test_blobs_run as t
import world
from test_samples_pool import LABEL, LIBRARY, NONE, REFS, Track, matches
from test_sampled_machines import LATE, case, sampled_cases

pytestmark = pytest.mark.skipif(world.Pi is not crt.CPi, reason="run with EXPANDER_RUNTIME=c")
INPUTS = REFS / "inputs"
LABEL["msamp"] = "MULTISAMPLE"
FOLDER = "/shared/Samples/Set"
MODES = [None, "no_loop", "one_shot", "loop_continuous", "loop_sustain"]
NAMES = dict(tune="tune", volume="volume", amplitude="amplitude", pan="pan", width="width", position="position",
             amp_veltrack="amp_veltrack", offset="offset", end="end", loop_start="loop_start", loop_end="loop_end", lorand="lorand",
             hirand="hirand", keycenter="pitch_keycenter", attack="ampeg_attack", hold="ampeg_hold", decay="ampeg_decay",
             sustain="ampeg_sustain", release="ampeg_release")
ORDER = ["zones", "env", "robin", "release", "image"]              # sampled_cases.msamp's rows


def sfz_text(name):
    """The .sfz of a reference's regions (REFS/inputs/NAME.sfz.txt has them as numbers)."""
    lines = (INPUTS / f"{name}.sfz.txt").read_text().splitlines()
    fields, out = lines[0].split()[2:], [f"// {name}"]
    for ln in lines[1:]:
        if not ln.strip():
            continue
        sample, *v = ln.split()
        words = []
        for k, x in zip(fields, v):
            if k == "trigger":
                words.append(f"trigger={'release' if x == '1' else 'attack'}")
            elif k == "loop_mode":
                words += [f"loop_mode={MODES[int(x)]}"] * (x != "0")
            elif x != str(sampled_cases.UNSET):
                words.append(f"{NAMES.get(k, k)}={x}")
        out.append(f"<region> {' '.join(words)} sample={sample}.wav")
    return "\n".join(out) + "\n"


class Band(Track):
    """Tracks of one MULTISAMPLE voice each; the references' instruments and their samples on the card, in the rows
    A001..A005 of INSTRUMENTS."""

    def __init__(self, tmp_path, tracks=(0,), only=ORDER, project=False, more=()):
        folder = tmp_path / "Expander" / "shared" / "Samples" / "Set"
        folder.mkdir(parents=True)
        for name in sampled_cases.SAMPLES:
            shutil.copy(INPUTS / f"{name}.wav", folder)
        for name in ORDER:
            (folder / f"{name}.sfz").write_text(sfz_text(name))
        for name, text in dict(more).items():
            (folder / name).write_text(text)
        self.set, self.only, self.project = folder, only, project
        super().__init__(tmp_path, tracks=tracks, machines=("msamp",))

    def rows(self):
        self.control = self.mod.grants[LIBRARY].control
        assert self.control != NONE
        if self.project:                                          # with one, the card's index is made
            self.w.box.set_project(0x11, "ONE")
            self.w.run(2000)
        self.w.run(100)
        for name in self.only:
            self.instrument(ORDER.index(name) + 1, f"{name}.sfz")
        self.w.run(200)

    def words(self, line):
        before = len(self.mod.msgs)
        self.w.box.send("MSG", inst=self.control, stamp=NONE, data=b"PC" + line.encode())
        self.w.run(30)
        return [bytes(m[2:]).decode() for _, m in self.mod.msgs[before:] if bytes(m[:2]) == b"PA"][0]

    def instrument(self, row, name):
        assert self.words(f"pool=inst:replace:A{row:03}:{FOLDER}/{name}:force").endswith(": READING")

    def knob(self, row, track=0):
        t.param(self.w, self.voices[track]["msamp"], 0, *[x * 128 for x in (row, 127, 100, 0, 64, 64, 64, 64, 64, 64, 0, 0, 0, 0, 0, 0)])

    def hit(self, ms=300, note=60, track=0, velocity=100):
        """(frames until it sounds, the left side)"""
        start = self.mark()
        t.trig(self.w, self.voices[track]["msamp"], note=note, velocity=velocity)
        self.w.run(ms)
        late, got = self.heard(start, None if len(self.voices) == 1 else track)
        return late, got[0]

    def off(self, note, track=0):
        t.trig(self.w, self.voices[track]["msamp"], note=note, velocity=0)


@pytest.fixture
def band(tmp_path):
    return Band(tmp_path)


def params(lines):
    return [(int(ln.split()[2]), int(ln.split()[3])) for ln in lines if ln.startswith("param 0 ")]


@pytest.mark.parametrize("name,frames", [("zones", 11900), ("env", 23000), ("env_knobs", 23000), ("robin", 5900), ("release", 11900),
                                         ("chord", 17900), ("image_pre", 23000), ("image_trk", 23000)])
def test_an_instruments_first_note_is_upstreams_render(tmp_path, name, frames):
    inst = {"env_knobs": "env", "chord": "zones", "image_pre": "image", "image_trk": "image"}.get(name, name)
    x = Band(tmp_path, only=[inst])
    lines, want = case("msamp", name)
    for k, v in params(lines):
        t.param(x.w, x.voice["msamp"], k, v)
    x.w.run(700)
    start = x.mark()
    trig = next(ln.split() for ln in lines if ln.startswith("trig 0 "))
    t.trig(x.w, x.voice["msamp"], note=int(trig[2]), velocity=int(trig[3]))
    x.w.run(700)
    late, got = x.heard(start)
    assert late < LATE
    matches(got, want, 4, frames)
    x.sound()


def test_the_loop_of_the_file_itself(band):
    """A smpl chunk behind a long one: no loop in the .sfz, and the sample goes round in its own."""
    data = (INPUTS / "tone.wav").read_bytes()
    smpl = struct.pack("<9I", 0, 0, 0, 60, 0, 0, 0, 1, 0) + struct.pack("<6I", 0, 0, 2400, 16799, 0, 0)
    chunks = data[12:] + b"LIST" + struct.pack("<I", 20001) + bytes(20002) + b"smpl" + struct.pack("<I", len(smpl)) + smpl
    (band.set / "own.wav").write_bytes(b"RIFF" + struct.pack("<I", 4 + len(chunks)) + b"WAVE" + chunks)
    (band.set / "own.sfz").write_text("<region> sample=own.wav\n")
    (band.set / "told.sfz").write_text("<region> sample=tone.wav loop_mode=loop_continuous loop_start=2400 loop_end=16799\n")
    band.instrument(6, "own.sfz"), band.instrument(7, "told.sfz")
    heard = []
    for row in (6, 7):
        band.knob(row)
        band.w.run(500)
        late, y = band.hit(900)
        assert late < LATE
        heard.append(y[:40000])
        t.trig(band.w, band.voice["msamp"], note=0, velocity=1)
        band.w.run(200)
        band.knob(0)
        band.off(0)
        band.w.run(300)
    assert any(heard[0][35000:]) and heard[0] == heard[1]          # (the file is 26,000 frames)


def test_a_missing_sample_is_silent_and_comes_when_the_file_does(tmp_path):
    band = Band(tmp_path, project=True, more={"two.sfz": "<region> sample=mono.wav hikey=59\n<region> sample=late.wav lokey=60\n"})
    band.instrument(6, "two.sfz")
    band.knob(6)
    band.w.run(500)
    assert any(band.hit(note=50)[1]) and not any(band.hit(1500, note=72)[1][-4800:])
    shutil.copy(INPUTS / "steps.wav", band.set / "late.wav")
    assert "again" in band.words("lib=rescan")
    band.w.run(4000)
    late, y = band.hit(note=72)
    assert late < LATE and any(y)
    band.sound()


def test_what_the_pool_has_no_room_for_is_left_out(tmp_path):
    """Fourteen samples of which even the first half seconds, 86 KB each, do not all fit."""
    x = Band(tmp_path, only=[])                                   # 1 MB of pool
    data = (INPUTS / "steps_st.wav").read_bytes()
    for k in range(14):
        (x.set / f"big{k}.wav").write_bytes(data[:-2] + bytes([k, 0]))
    (x.set / "big.sfz").write_text("".join(f"<region> sample=big{k}.wav key={60 + k} pitch_keycenter={60 + k}\n" for k in range(14)))
    x.instrument(1, "big.sfz")
    x.knob(1)
    x.w.run(2500)
    plays = [any(x.hit(note=60 + k)[1][:9000]) for k in range(14) if x.w.run(1500) or True]
    assert plays[:2] == [True, True] and plays[-1] is False
    x.sound()


def test_every_track_gets_the_instrument_and_it_loads_once(tmp_path):
    x = Band(tmp_path, tracks=(0, 1, 2, 3), only=["env"])
    for k in range(4):
        x.knob(2, k)
    x.w.run(700)
    _, want = case("msamp", "env")
    assert x.stats()["loads"] == 1
    for k in range(2):
        late, y = x.hit(600, track=k)
        assert late < LATE
        matches([y], [want[0]], 4, 23000)
        x.off(60, k)
        x.w.run(400)
    x.sound()


def test_a_trig_at_once_waits_for_its_instrument(tmp_path):
    x = Band(tmp_path, only=["env"])
    x.knob(2)
    late, y = x.hit(900)
    _, want = case("msamp", "env")
    if late < 12000 + LATE:                                       # 250 ms, as upstream
        matches([y], [want[0]], 4, 20000)
    else:
        assert not any(y)
    assert x.hit()[0] < LATE


def test_a_new_library_gives_the_voices_their_instrument_again(band):
    band.knob(2)
    band.w.run(700)
    assert band.hit()[0] < LATE
    band.release(LIBRARY)
    band.w.run(300)
    band.grant_library()
    band.w.run(1500)
    late, y = band.hit(600)
    assert late < LATE and any(y)


def test_an_instrument_left_behind_goes_and_one_changed_plays_anew(band):
    band.knob(2)                                                  # env: tone
    band.w.run(700)
    env = band.hit(200)[1]
    band.instrument(2, "robin.sfz")                               # the row has another one: mono first
    band.w.run(900)
    band.w.run(300)
    late, robin = band.hit(200)
    assert late < LATE and robin[:4000] != env[:4000]
    band.knob(0)
    band.w.run(11500)                                             # held for 10 s, then its samples may go
    big = (INPUTS / "steps_st.wav").read_bytes()
    before = band.stats()["evictions"]
    for n in range(4):
        (band.dir / f"fill{n}.wav").write_bytes(big[:-2] + bytes([n, 1]))
        band.fill(f"fill{n}.wav")
    assert band.stats()["evictions"] > before
    band.knob(2)
    band.w.run(2000)
    late, again = band.hit(200)
    assert late < LATE and any(again)
    band.sound()


def test_more_instruments_than_there_is_room_for(tmp_path):
    """Ten rows in turn, twice: eight are kept, the one left the longest ago makes room, and each plays its own."""
    x = Band(tmp_path, only=[], more={f"n{k}.sfz": f"<region> sample=mono.wav volume=-{3 * k}\n" for k in range(10)})
    for k in range(10):
        x.instrument(k + 1, f"n{k}.sfz")
    x.w.run(300)
    loud = []
    for k in [*range(10)] * 2:
        x.knob(k + 1)
        x.w.run(700)
        x.w.run(1500)                                             # (the last note is over)
        late, y = x.hit(100)
        assert late < LATE
        loud.append(max(map(abs, y[:3000])))
    assert loud[:10] == loud[10:] and all(1.3 < a / b < 1.5 for a, b in zip(loud, loud[1:10]))
    assert x.stats()["loads"] == 1
    x.sound()
