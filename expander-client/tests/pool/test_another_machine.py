# SPDX-License-Identifier: GPL-3.0-or-later
"""The track's machine is another and back (`make pooltest`). The Rytm asks for the track's machines with the one that was picked
first, so those it had before have other places in the request. LIBRARY still knows them: what the project changes meanwhile is heard
when they play again, as on a track that had no other machine."""
import math
import random
import struct

import numpy as np
import pytest

import test_blobs_run as t
from test_instruments import LABEL
from test_samples_pool import LIBRARY, NONE, Track, pytestmark  # noqa: F401

LABEL.update(wavetable="WAVETABLE", chop="CHOP", granular="GRANULAR", daisy="DAISYSP")
FILES = "/shared/Samples"
KNOBS = {"dsps": [64, 64, 64, 64, 0, 64, 64, 100, 64, 64, 1, 0, 0, 120, 0, 100],
         "granular": [1, 20, 0, 64, 64, 0, 0, 0, 64, 0, 0, 127, 0, 127, 0, 127],
         "msamp": [1, 127, 100, 0, 0, 64, 127, 64, 64, 64] + [0] * 6,
         "chop": [1, 1, 64, 0, 0, 0, 0, 127] + [0] * 8,
         "juno": [9], "fm": [9]}
KNOBS["sampler"] = KNOBS["dsps"]
TABLE = [1 * 128 + 16, 0, 0, 0, 0, 0, 64 * 128, 0, 0, 40 * 128, 127 * 128, 64 * 128, 0, 0, 0, 0]     # B001
CHANGE = {"dsps": [f"pool=smp:replace:A001:{FILES}/b.wav:force"],
          "msamp": [f"pool=inst:replace:A001:{FILES}/b.sfz:force"],
          "wavetable": [f"pool=wt:replace:B001:{FILES}/tb.wav:force"],
          "chop": ["chop=grid:0:4", "chop=set:0:0:rev:1"],
          "juno": ["juno=swap:9:40"], "fm": ["fm=swap:9:40"]}
FREE = ("granular", "juno", "fm")                                 # what runs on between notes: no two of them are alike to the bit
CHANGE["sampler"] = CHANGE["granular"] = CHANGE["dsps"]


def wav(path, x):
    data = struct.pack(f"<{len(x)}h", *(round(20000 * v) for v in x))
    path.write_bytes(b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, 48000, 96000, 2, 16) +
                     b"data" + struct.pack("<I", len(data)) + data)


class One(Track):
    """A track of one machine; its row 1 is a.wav, a.sfz or ta.wav (a table of one frame), row 9 of the presets a built-in."""

    def __init__(self, tmp_path, machine):
        self.machine = machine
        folder = tmp_path / "Expander" / "shared" / "Samples"
        folder.mkdir(parents=True)
        for k, name in enumerate("ab"):
            r = random.Random(k)
            tone = 0.05 if k else 1.0                             # a.wav is noise, b.wav a tone with a little of it
            wav(folder / f"{name}.wav", [tone * r.uniform(-1, 1) + (1 - tone) * math.sin(2 * math.pi * 1000 * i / 48000) for i in range(48000)])
            wav(folder / f"t{name}.wav", [math.sin(2 * math.pi * (1 + 3 * k) * i / 2048) for i in range(2048)])
            (folder / f"{name}.sfz").write_text(f"<region> sample={name}.wav\n")
        super().__init__(tmp_path, machines=(machine, "daisy"))
        self.parts([machine])

    def rows(self):
        self.control = self.mod.grants[LIBRARY].control
        assert self.control != NONE
        self.w.box.set_project(0x11, "ONE")
        self.w.run(2000)
        for line in (f"pool=smp:replace:A001:{FILES}/a.wav:force", f"pool=inst:replace:A001:{FILES}/a.sfz:force",
                     f"pool=wt:replace:B001:{FILES}/ta.wav:force"):
            self.words(line)
        for kind, rom in (("juno", 2), ("fm", 3)):                # the built-ins' rows, in the project's own lists
            for gen in range(1, 4):
                self.words(f"preset={kind}:add:{gen}:{rom}:0")
        self.w.run(300)

    def words(self, line):
        before = len(self.mod.msgs)
        self.w.box.send("MSG", inst=self.control, stamp=NONE, data=b"PC" + line.encode())
        for _ in range(100):
            self.w.run(30)
            for _, m in self.mod.msgs[before:]:
                if bytes(m[:2]) == b"PA":
                    return bytes(m[2:]).decode()
        raise AssertionError(line)

    def parts(self, machines):
        self.mod.set_parts(0, [[LABEL[m], 1, 1] for m in machines])
        assert self.w.sim.until(lambda: self.mod.grants[0].counts == [1] * len(machines), 1000) and self.w.settle(1000)
        assert self.mod.grants[0].handles(len(machines) - 1)[0] == self.voice[self.machine]   # it keeps its instance

    def note(self):
        start = self.mark()
        self.trig(self.machine)
        self.w.run(250)
        got = self.heard(start)[1][0][:6000]
        t.trig(self.w, self.voice[self.machine], note=60, velocity=0)
        self.w.run(1200)
        assert len(got) == 6000 and any(got)
        return got


def heard(tmp_path, machine, other):
    """A note before the project's change and one after it, with another machine on the track in between or not."""
    x = One(tmp_path, machine)
    t.param(x.w, x.voice[machine], 0, *(TABLE if machine == "wavetable" else [v * 128 for v in KNOBS[machine]]))
    x.w.run(1500)
    got = [x.note()]
    if other:
        x.parts(["daisy", machine])
    x.w.run(2500)                                                 # LIBRARY looks once a second whether its voices are there
    for line in CHANGE[machine]:
        x.words(line)
    x.w.run(1500)
    return [*got, x.note()]


def far(a, b):
    """How much two sounds' spectra differ, 0 not at all, 1 nothing is alike."""
    a, b = (np.abs(np.fft.rfft(np.array(x) * np.hanning(len(x))))[:1200].reshape(-1, 4).sum(axis=1) for x in (a, b))
    return np.linalg.norm(a / np.linalg.norm(a) - b / np.linalg.norm(b)) / 2 ** .5


@pytest.mark.parametrize("machine", list(CHANGE))
def test_a_change_reaches_a_machine_that_another_was_picked_over(tmp_path, machine):
    before, after = heard(tmp_path / "alone", machine, False)
    got = heard(tmp_path / "other", machine, True)
    if machine in FREE:
        assert got[0] == before and far(before, after) > 0.2      # the change is one that is heard
        assert far(got[1], after) < far(before, after) / 4, (far(got[1], after), far(before, after))
    else:
        assert before != after and got == [before, after]
