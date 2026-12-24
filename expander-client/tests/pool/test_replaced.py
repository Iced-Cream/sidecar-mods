# SPDX-License-Identifier: GPL-3.0-or-later
"""A file written over while voices have it (`make pooltest`): the sampler takes a track's sound under a name that is on the card
already. The next note has the new sound, whether the voice plays the sample, an instrument with it or a table made from it."""
import pytest
import test_blobs_run as t
from test_instruments import Band  # noqa: F401 (the LABEL of MULTISAMPLE)
from test_resample import VOICE, wav
from test_samples_pool import LIBRARY, NONE, Track, pytestmark  # noqa: F401
from test_slices import Cut  # noqa: F401 (CHOP's)
from test_tables import Tables  # noqa: F401 (WAVETABLE's)

TAKE = "/shared/Samples/ONE/loop.wav"
P = [45, 64, 64, 64, 0, 64, 64, 100, 64, 64, 3, 0, 0, 120, 0, 100]   # knobs that change nothing but the row, SMP

MACHINES = ("sampler", "msamp", "chop", "wavetable")


class Over(Track):
    def __init__(self, tmp_path):
        self.card = tmp_path / "Expander" / "shared"
        super().__init__(tmp_path, tracks=(0, 1), machines=MACHINES, recorder=VOICE)

    def rows(self):
        self.control = self.mod.grants[LIBRARY].control
        assert self.control != NONE
        self.w.box.set_project(0x11, "ONE")
        self.w.run(2000)
        self.row(1, "/shared/Samples/mono.wav")
        self.row(2, "/shared/Samples/stereo.wav")

    def words(self, line):
        before = len(self.mod.msgs)
        self.w.box.send("MSG", inst=self.control, stamp=NONE, data=b"PC" + line.encode())
        for _ in range(100):
            self.w.run(30)
            for _, m in self.mod.msgs[before:]:
                if bytes(m[:2]) == b"PA":
                    return bytes(m[2:]).decode()
        raise AssertionError(line)

    def smp(self, row, track=0):
        t.param(self.w, self.voices[track]["sampler"], 0, *[v * 128 for v in P[:10] + [row] + P[11:]])
        self.w.run(300)

    def take(self, row, ms=400):
        """The first track's sample `row`, taken as "loop"; its frames."""
        self.smp(row)
        for w in ("name:loop", "src:voice:1", "start:thr:-40", "pre:0", "slices:off", "norm:off", "trim:off", "arm"):
            assert "samp: samp" not in self.words(f"samp={w}")
        self.w.run(300)
        t.trig(self.w, self.voice["sampler"], note=60)
        self.w.run(ms)
        self.words("samp=stop")
        for _ in range(100):
            self.w.run(50)
            if self.words("samp").startswith("samp: done"):
                break
        self.w.run(500)
        return wav(self.card / "Samples" / "ONE" / "loop.wav")[1]

    def second(self, service, ms=500):
        start = self.mark()
        t.trig(self.w, self.voices[1][service], note=60)
        self.w.run(ms)
        got = self.w.pi.heard(self.w.port, start)[1]
        t.trig(self.w, self.voices[1][service], note=60, velocity=0)
        self.w.run(500)
        return got


def alike(a, b, n=8000):
    """How much b's first frames are a's, 1 the same whatever the level."""
    def cut(x):
        first = next((i for i, v in enumerate(x) if abs(v) > 1e-3), len(x))
        return x[first:first + n]
    a, b = cut(a), cut(b)
    assert len(a) == len(b) == n
    return max(abs(sum(p * q for p, q in zip(a[k:], b))) / (sum(p * p for p in a[k:]) * sum(q * q for q in b[:n - k])) ** .5 for k in range(3))


@pytest.mark.parametrize("service", ["sampler", "msamp"])
def test_a_take_over_one_that_is_held_is_heard(tmp_path, service):
    x = Over(tmp_path)
    old = x.take(1)
    if service == "sampler":
        x.row(3, TAKE)
        x.w.box.send("SELECT", inst=x.voices[1]["sampler"], stamp=NONE)
        x.smp(3, track=1)
    else:
        assert x.words("pool=inst:replace:A001:/shared/MULTISAMPLE/ONE/loop.sfz:force").endswith("READING")
        x.w.box.send("SELECT", inst=x.voices[1]["msamp"], stamp=NONE)
        t.param(x.w, x.voices[1]["msamp"], 0, *[v * 128 for v in (1, 127, 100, 0, 64, 64, 64, 64, 64, 64, 0, 0, 0, 0, 0, 0)])
    x.w.run(500)
    assert alike(old, x.second(service)) > 0.99
    new = x.take(2)
    assert alike(old, new) < 0.9
    assert alike(new, x.second(service)) > 0.99
    x.sound()


def test_a_wavetable_made_from_it_is_made_again(tmp_path):
    x = Over(tmp_path)
    x.take(1)
    assert x.words(f"pool=wt:set:B001:{TAKE}").endswith("SET")
    x.w.box.send("SELECT", inst=x.voices[1]["wavetable"], stamp=NONE)
    t.param(x.w, x.voices[1]["wavetable"], 0, 128 + 16, *[v * 128 for v in (0, 0, 0, 0, 0, 64, 0, 0, 40, 127, 64)], 0, 0, 0, 0)
    x.w.run(2000)
    old = x.second("wavetable")
    assert alike(old, x.second("wavetable")) > 0.99
    x.take(2)
    x.w.run(12000)                                                # (some steps a frame, which the simulator takes 10 ms each for)
    assert alike(old, x.second("wavetable")) < 0.9


@pytest.mark.parametrize("edited", [False, True])
def test_chop_cuts_the_new_one(tmp_path, edited):
    """The slices of a sample nobody edited go over the whole of the new one; an edited map stays, inside it."""
    x = Over(tmp_path)
    first = len(x.take(1, 900))
    x.row(3, TAKE)
    x.w.box.send("SELECT", inst=x.voices[1]["chop"], stamp=NONE)
    t.param(x.w, x.voices[1]["chop"], 0, *[v * 128 for v in [3, 1, 64, 0, 0, 0, 0, 127] + [0] * 8])
    x.w.run(1500)

    def end():
        return max(int(w.split(":")[1].split("-")[1]) for w in x.words("chop=map:1").split() if w.count(":") == 1 and w.split(":")[1].count("-") == 1)
    if edited:
        assert x.words("chop=grid:1:3") == "chop: ok"
    assert abs(end() - first) <= 1
    second = len(x.take(2, 300))
    x.w.run(1500)
    assert second < first - 10000 and second - 32 < end() <= second
    x.sound()
