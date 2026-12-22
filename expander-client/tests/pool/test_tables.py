# SPDX-License-Identifier: GPL-3.0-or-later
"""WAVETABLE's card tables end to end (port plan WP5.2, `make pooltest`): a file on the card, a row of the project's
WAVETABLES list, LIBRARY that works its frames out into levels in its own sample block, and the voice that plays them. The
levels' numbers are ../library/levels_check.cpp's to check; the built-in tables' sound ../refs has. So a file with a
built-in's frames has to sound as the built-in does."""
import math
import os
import struct
import subprocess

import pytest

import crt
import test_blobs_run as t
import world
from test_samples_pool import LABEL, LIBRARY, SERVICES, Track

pytestmark = pytest.mark.skipif(world.Pi is not crt.CPi, reason="run with EXPANDER_RUNTIME=c")
LABEL["wavetable"] = "WAVETABLE"
FOLDER = "/shared/WAVETABLES"


def wav(path, frames, size=2048):
    """A mono 32-bit float file: a frame is a list of its harmonics' levels."""
    x = [0.8 * sum(a * math.sin(2 * math.pi * (h + 1) * i / size) for h, a in enumerate(f)) for f in frames for i in range(size)]
    data = struct.pack(f"<{len(x)}f", *x)
    path.write_bytes(b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 3, 1, 48000, 192000, 4, 32) +
                     b"data" + struct.pack("<I", len(data)) + data)


class Tables(Track):
    """Tracks of one WAVETABLE voice each; the files ONE..FIVE (one frame: that harmonic alone, FIVE's too) in B001..B005."""

    def __init__(self, tmp_path, tracks=(0,), **kw):
        self.folder = tmp_path / "Expander" / "shared" / "WAVETABLES"
        self.folder.mkdir(parents=True)
        for k in range(5):
            wav(self.folder / f"h{k + 1}.wav", [[0] * k + [1]])
        os.environ["PLAT_HOST_MEMORY"] = "128"                    # the simulated expander's: four tables are 30 MB
        try:
            super().__init__(tmp_path, tracks=tracks, machines=("wavetable",), **kw)
        finally:
            del os.environ["PLAT_HOST_MEMORY"]

    def rows(self):
        self.control = self.mod.grants[LIBRARY].control
        self.w.run(100)
        for k in range(5):
            self.edit(f"set:B{k + 1:03}:{FOLDER}/h{k + 1}.wav")
        self.w.run(50)

    def edit(self, what):
        before = len(self.mod.msgs)
        self.w.box.send("MSG", inst=self.control, stamp=world.CODEC.const["NONE14"], data=b"PC" + f"pool=wt:{what}".encode())
        self.w.run(30)
        return [bytes(m[2:]).decode() for _, m in self.mod.msgs[before:] if bytes(m[:2]) == b"PA"][0]

    def table(self, row, b="-", mix=0, pos=0, track=0):
        """The knobs: TBL and TBL B by name, no filter, no unison, full sustain."""
        def tbl(name):
            return 0 if name == "-" else int(name[1:]) * 128 + "ABCDEFGH".index(name[0]) * 16
        p = [tbl(row), *[v * 128 for v in (pos, 0, 0, 0, 0, 64, 0, 0, 40, 127, 64)], tbl(b), 0, mix * 128, 0]
        t.param(self.w, self.voices[track]["wavetable"], 0, *p)

    def note(self, ms=200, note=57, track=0):
        """What a note plays, from its first frame heard; then it is let go."""
        start = self.mark()
        v = self.voices[track]["wavetable"]
        t.trig(self.w, v, note=note)
        self.w.run(ms)
        _, got = self.heard(start, None if len(self.voices) == 1 else track)
        t.trig(self.w, v, note=note, velocity=0)
        self.w.run(250)
        return got[0]


def harmonic(y, note=57):
    """The harmonic of the note that is strongest."""
    f = 440 * 2 ** ((note - 69) / 12) / 48000
    y = y[2400:8800]
    assert len(y) == 6400

    def level(h):
        return math.hypot(sum(v * math.cos(2 * math.pi * f * h * i) for i, v in enumerate(y)),
                          sum(v * math.sin(2 * math.pi * f * h * i) for i, v in enumerate(y)))
    levels = [level(h) for h in range(1, 7)]
    best = max(levels)
    assert best > 1e5 and sorted(levels)[-2] < best / 20, levels   # it alone
    return levels.index(best) + 1


@pytest.fixture
def x(tmp_path):
    return Tables(tmp_path)


def test_a_files_frames_sound_as_the_built_in_they_were_taken_from(tmp_path):
    heard = []
    for k, row in enumerate(("A001", "C001")):
        y = Tables(tmp_path / str(k))
        subprocess.run([SERVICES / "levels_check", "table", "0", y.folder / "basic.wav"], check=True)
        y.edit(f"set:C001:{FOLDER}/basic.wav")
        y.table(row, pos=50)
        y.w.run(15000 if k else 100)                              # 64 frames; the simulated control core passes every 10 ms
        heard.append(y.note(400))
    n = min(map(len, heard))
    assert n > 15000 and any(heard[0]) and max(abs(a - b) for a, b in zip(*heard)) <= 2


def test_a_card_table_plays_and_a_first_trig_waits_for_it(x):
    x.table("B002")
    assert harmonic(x.note(500)) == 2                             # the trig came before the table: heard once it is in
    x.table("B003")
    x.w.run(600)
    assert harmonic(x.note()) == 3
    x.table("A000")
    assert not any(x.note(100))                                   # OFF
    x.table("B009")
    assert not any(x.note(100))                                   # an empty row


def test_an_edited_row_is_heard_at_once(x):
    x.table("A001")
    assert harmonic(x.note()) == 1                                # the template's BASIC, a sine at POS 0
    x.edit("unload:A001:force"), x.edit("unload:B004:force"), x.edit("unload:B005:force")   # (a file is in the list once)
    assert not any(x.note(100))
    assert x.edit(f"set:A001:{FOLDER}/h4.wav").endswith("SET")
    x.w.run(600)
    assert harmonic(x.note()) == 4
    assert not x.edit(f"set:A001:{FOLDER}/h5.wav").endswith("SET")  # a voice has it: asked first
    x.edit(f"set:A001:{FOLDER}/h5.wav:force")
    x.w.run(600)
    assert harmonic(x.note()) == 5


def test_more_tables_than_slots(x):
    for h in (1, 2, 3, 4, 5, 1, 5, 2, 3, 4):
        x.table(f"B{h:03}")
        x.w.run(600)
        assert harmonic(x.note()) == h


def test_a_table_that_plays_stays_and_a_fifth_waits(tmp_path):
    x = Tables(tmp_path, tracks=range(5))
    for k in range(5):
        x.table(f"B{k + 1:03}", track=k)
        x.w.run(700)
    assert harmonic(x.note(track=0)) == 1 and harmonic(x.note(track=1)) == 2
    x.table("B005", track=0)                                      # one has another row now: its slot goes to the fifth
    x.w.run(700)
    assert harmonic(x.note(track=0)) == 5 and harmonic(x.note(track=1)) == 2


def test_table_b_from_the_card(x):
    x.table("B001", "B004", mix=127)
    x.w.run(1000)
    assert harmonic(x.note(400)) == 4
    x.table("B001", "B004", mix=0)
    x.w.run(100)
    assert harmonic(x.note()) == 1


def test_a_file_that_is_no_table(x):
    (x.folder / "bad.wav").write_bytes(b"not a table, but long enough to be looked at by the reader of files")
    x.edit(f"set:B006:{FOLDER}/bad.wav")
    x.table("B003")
    x.w.run(600)
    x.table("B006")
    x.w.run(300)
    assert harmonic(x.note()) == 3                                # upstream: the table before plays on
    wav(x.folder / "bad.wav", [[0, 1]])
    x.table("B003")
    x.w.run(100)
    x.table("B006")                                               # picked again: read again
    x.w.run(600)
    assert harmonic(x.note()) == 2


def test_the_library_comes_late_and_is_made_again(tmp_path):
    x = Tables(tmp_path, library=False)
    x.table("B005")
    x.w.run(500)
    assert not any(x.note(100))
    x.grant_library()
    x.w.run(700)
    assert harmonic(x.note()) == 5
    x.release(LIBRARY)
    x.w.run(300)
    x.grant_library()                                             # its tables went with it
    x.w.run(700)
    assert harmonic(x.note()) == 5


def test_a_trig_waits_a_quarter_of_a_second_at_most(x):
    subprocess.run([SERVICES / "levels_check", "table", "1", x.folder / "long.wav"], check=True)
    x.edit(f"set:B006:{FOLDER}/long.wav")
    x.table("B006")
    assert not any(x.note(3000))                                  # 64 frames take longer than that here
    x.w.run(12000)
    assert any(x.note(100))
