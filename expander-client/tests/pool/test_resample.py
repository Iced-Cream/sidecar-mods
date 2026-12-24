# SPDX-License-Identifier: GPL-3.0-or-later
"""CHOP's RESAMPLE end to end (port plan WP5.2, `make pooltest`): a slice played by its voice, taken by the sampler through
RECORDER at the voice gain, offered, and played as the slice's own sample after YES."""
import struct
from pathlib import Path

import pytest
import test_blobs_run as t
from test_samples_pool import NONE, pytestmark  # noqa: F401
from test_slices import Cut, file_name

VOICE = 12                                                        # RECORDER's input for upstream's voice 1
STEP = 1 / 32768


def wav(path):
    """(channels, the frames' left side)"""
    b = Path(path).read_bytes()
    ch, bits, n = struct.unpack_from("<H", b, 22)[0], struct.unpack_from("<H", b, 34)[0], struct.unpack_from("<I", b, 40)[0]
    assert bits == 24 and len(b) >= 44 + n
    return ch, [int.from_bytes(b[k:k + 3], "little", signed=True) / 8388608 for k in range(44, 44 + n, 3 * ch)]


class Re(Cut):
    def __init__(self, tmp_path, voice=VOICE, **kw):
        super().__init__(tmp_path, recorder=voice, **kw)
        self.w.run(300)

    def raw(self, ms=600):
        """What the first track gives for a trig, from the first frame that sounds."""
        start = self.mark()
        t.trig(self.w, self.voices[0]["chop"], note=60, velocity=127)
        self.w.run(ms)
        got = self.w.pi.heard(self.w.port, start)[0]
        first = next(i for i, v in enumerate(got) if v)
        return got[first:]

    def length(self, k):
        a, b = self.map()[k - 1]
        return b - a

    def take(self, name, ms=4000):
        """The take's file, once it is offered."""
        p = self.card / "Samples" / "ONE" / f"{name}.wav"
        for _ in range(ms // 50):
            self.w.run(50)
            if self.words("samp").startswith("samp: done"):
                self.w.run(20)
                return wav(p)
        raise AssertionError(self.words("samp"))


@pytest.fixture
def x(tmp_path):
    x = Re(tmp_path)
    x.choose(1, slice_=1)                                         # SLC: the second slice
    assert x.edit("grid:4") == ["ok"]
    x.w.run(100)
    return x


def same(take, played):
    """The take is what was played, from its first frame on, to the steps of the voice gain and its undoing."""
    lead = next(i for i, v in enumerate(take) if abs(v) > 4 * STEP)
    at = next(i for i, v in enumerate(played) if abs(v) > 4 * STEP)
    n = min(len(take) - lead, len(played) - at, 20000)
    assert n > 10000
    far = [(i, a, b) for i, (a, b) in enumerate(zip(take[lead:lead + n], played[at:at + n])) if abs(a - b) > 3 * STEP]
    assert not far, (lead, at, len(far), far[:4])
    return lead


def test_a_slice_is_taken_whole_and_becomes_its_own_sample(x):
    before = x.raw()
    assert x.edit("resample:2") == ["ok"]
    assert x.edit("resample:3") == ["refused"]                    # one at a time
    ch, take = x.take("steps-S2")
    assert ch == 1 and len(take) == x.length(2) + 60 * 48         # its length at its speed, and 60 ms
    assert same(take, before) < 200                               # nothing cut off, next to nothing before it
    assert x.edit("resample:3") == ["refused"]                    # an offer waits
    assert x.words("chop=replace:yes") == "chop: replace yes: done"
    text = x.saved()[file_name("steps")]
    assert text.count("sample=/Samples/ONE/steps-S2.wav") == 1
    assert len(x.map()) == 4
    x.w.run(500)
    after = x.raw(700)
    assert max(i for i, v in enumerate(after) if abs(v) > STEP) > 20000
    assert x.words("chop=replace:yes") == "chop: replace yes: nothing offered"
    assert x.edit("undo") == ["ok"]
    x.w.run(300)
    assert x.raw()[:20000] == before[:20000]
    x.sound()


def test_what_the_take_has_in_it_is_not_done_again(x):
    x.edit("set:2:pitch:12", "set:2:stut:3", "set:2:rev:1", "set:2:gain:-6")
    x.w.run(100)
    before = x.raw()
    assert x.edit("resample:2") == ["ok"]
    _, take = x.take("steps-S2")
    assert len(take) == int(x.length(2) * 1.5 / 2) + 60 * 48      # an octave up; two repeats of a quarter before the whole
    same(take, before)
    x.words("chop=replace:yes")
    line = next(ln for ln in x.saved()[file_name("steps")].splitlines() if "steps-S2.wav" in ln)
    assert "transpose" not in line and "sc_stut" not in line and "reverse" not in line and "volume=-6" in line


def test_no_keeps_the_take_and_the_slice(x):
    before = x.raw()
    x.edit("resample:2")
    x.take("steps-S2")
    assert x.words("chop=replace:no") == "chop: replace no: done"
    assert x.words("chop=replace:no") == "chop: replace no: nothing offered"
    assert x.raw()[:20000] == before[:20000] and "steps-S2" not in "".join(x.saved().values())
    assert (x.card / "Samples/ONE/steps-S2.wav").exists()


def test_a_slice_that_changed_meanwhile_keeps_what_it_has(x):
    x.edit("resample:2")
    x.take("steps-S2")
    assert x.edit("start:2:30000") == ["ok"]
    assert x.words("chop=replace:yes") == "chop: replace yes: nothing offered"
    assert "steps-S2" not in "".join(x.saved().values())


def test_a_second_take_of_a_slice_is_heard_not_the_first(x):
    x.edit("resample:2")
    x.take("steps-S2")
    x.words("chop=replace:yes")
    x.w.run(1500)
    x.edit("set:2:gain:-12", "resample:2")                        # of the take: as long, so the same name and size
    _, take = x.take("steps-S2")
    x.words("chop=replace:yes")
    x.edit("set:2:gain:0")
    x.w.run(1500)
    peak = max(map(abs, x.raw(700)))
    assert peak == pytest.approx(0.7 * max(map(abs, take)), rel=0.02)   # (a voice's headroom, as upstream's)


def test_a_hit_does_not_cut_it_and_with_fx_it_is_stereo_and_longer(x):
    before = x.raw()
    assert x.edit("resample:2:fx") == ["ok"]
    x.w.run(150)
    t.trig(x.w, x.voice["chop"], note=60)
    ch, take = x.take("steps-S2")
    assert ch == 2 and len(take) == x.length(2) + 1500 * 48
    lead = next(i for i, v in enumerate(take) if abs(v) > 4 * STEP) - next(i for i, v in enumerate(before) if abs(v) > 4 * STEP)
    rest = [v - w for v, w in zip(take[lead:], before)]           # the slice taken away, whole: the hit is left
    assert same(rest, before) > 4000


def test_what_cannot_be_taken(x, tmp_path):
    assert x.edit("resample:9", "resample:0") == ["refused"] * 2
    assert x.words("chop=replace:yes") == "chop: replace yes: nothing offered"
    x.words("samp=arm")
    assert x.edit("resample:2") == ["refused"]                    # the sampler is busy
    x.words("samp=cancel")
    x.w.run(200)
    assert x.edit("resample:2") == ["ok"]
    x.words("samp=cancel")                                        # the user's word wins
    x.w.run(1500)
    assert not (x.card / "Samples/ONE/steps-S2.wav").exists()
    assert x.edit("resample:2") == ["ok"]
    x.take("steps-S2")


def test_another_track_is_taken_from_its_own_voice(tmp_path):
    """Track 2 is SD, upstream's voice 3 among RECORDER's inputs."""
    x = Re(tmp_path, voice=VOICE + 2, tracks=(1,))
    x.choose(1, slice_=1)
    assert x.edit("grid:4", "resample:2", track=1) == ["ok", "ok"]
    _, take = x.take("steps-S2")
    assert max(map(abs, take)) > 0.05
