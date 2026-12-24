# SPDX-License-Identifier: GPL-3.0-or-later
"""DSP SAMPLE and SAMPLER playing long samples from the card (port plan WP5.2): the pool holds the start of the sample, or
as much as it takes, and the voice reads the rest while it plays. What is heard is compared, to the bit, with upstream's
own StreamVoice on a file that is always read in time (stream/stream_check.cpp), so a read that came late or a frame from the
wrong place would show. The tests' pool is 1 MB and cuts a sample at 150,000 frames."""
import random
import struct
import subprocess
import wave

import pytest

import crt
import test_blobs_run as t
import world
from test_samples_pool import SERVICES, SMP, Track

pytestmark = pytest.mark.skipif(world.Pi is not crt.CPi, reason="run with EXPANDER_RUNTIME=c")
MOD, STA, END, LOP = 11, 12, 13, 14
AT_ONCE = 14 * 4 + 12 + 96


def noise(frames, ch, seed=1):
    """Smooth enough to be a sound, and no two places alike."""
    r = random.Random(seed)
    out, y = [], [0.0] * ch
    for _ in range(frames):
        for c in range(ch):
            y[c] = 0.9 * y[c] + r.uniform(-2500, 2500)
            out.append(int(y[c]))
    out[0] = 5000                                                # (the first frame is heard)
    return struct.pack(f"<{len(out)}h", *out)


class Long(Track):
    def __init__(self, tmp_path, frames, ch=1, rate=48000, service="sampler"):
        super().__init__(tmp_path)
        self.ch, self.rate, self.service = ch, rate, service
        self.data = noise(frames, ch)
        self.raw = tmp_path / "long.raw"
        self.raw.write_bytes(self.data)
        self.file("long.wav", self.data, ch)
        self.row(3, "/shared/Samples/long.wav")
        self.select(service)

    def file(self, name, data, ch=1):
        with wave.open(str(self.dir / name), "wb") as w:
            w.setnchannels(ch), w.setsampwidth(2), w.setframerate(self.rate), w.writeframes(data)

    def set(self, pre=False, **k):
        p = [45, 64, 64, 64, 0, 64, 64, 100, 64, 64, 3, 0, 0, 120, 0, 100]
        for n, v in k.items():
            p[{"tun": 8, "smp": SMP, "mod": MOD, "sta": STA, "end": END, "lop": LOP}[n]] = v
        self.p, self.pre = p, pre
        self.knobs(self.service, p, pre)

    def upstream(self, frames, rev=False, loop=False, start=None, end=None, semis=None):
        p = self.p
        args = [self.raw, self.ch, self.rate, p[8] - 64 if semis is None else semis, p[STA] if start is None else start,
                p[END] if end is None else end, int(rev), int(loop), p[15] / 100, int(self.pre), frames // 12 + 1]
        out = subprocess.run([SERVICES / "stream_check", *map(str, args)], stdout=subprocess.PIPE, check=True).stdout
        v = struct.unpack(f"<{len(out) // 2}h", out)
        return [list(v[c::2]) for c in (0, 1)]

    def heard_rows(self, start):
        lr = [[round(v * 32768) for v in x] for x in self.w.pi.heard(self.w.port, start)[:2]]
        first = next((i for i, f in enumerate(zip(*lr)) if any(f)), len(lr[0]))
        return first, [x[first:] for x in lr]

    def same(self, mark, frames, **k):
        late, got = self.heard_rows(mark)
        want = self.upstream(frames, **k)
        lead = next(i for i, f in enumerate(zip(*want)) if any(f))
        for g, w in zip(got, want):
            w = w[lead:frames]
            assert len(g) >= len(w), (len(g), len(w))
            if g[:len(w)] != w:
                at = next(i for i, (a, b) in enumerate(zip(g, w)) if a != b)
                raise AssertionError((at, g[at:at + 6], w[at:at + 6]))
        return late


CASES = {
    "one": (1, {}, {}),
    "stereo_pair": (2, dict(pre=True), {}),
    "stereo_mono_out": (2, dict(sta=30.0, tun=69), {}),
    "octave_up": (2, dict(tun=76), {}),
    "loop": (1, dict(mod=32, sta=20, end=70, tun=76), dict(loop=True)),
    "reverse": (1, dict(mod=16, sta=10, end=110), dict(rev=True, start=110, end=10)),
    "reverse_loop": (2, dict(mod=48, sta=30, end=80, tun=76, pre=True), dict(rev=True, loop=True, start=80, end=30)),
}


@pytest.mark.parametrize("name", CASES)
def test_a_long_sample_plays_on_from_the_card(tmp_path, name):
    """The knobs and the trig in one go: the note starts once the start of the sample is in, and the whole of it loads
    behind the note."""
    ch, knobs, how = CASES[name]
    x = Long(tmp_path, 140000 // ch, ch)
    start = x.mark()
    x.set(**knobs)
    x.trig(x.service)
    x.w.run(1500)
    x.same(start, 60000 if how.get("loop") else 45000, **how)
    assert x.stats()["grows"] == 1                               # and the next note plays from the pool
    x.sound()


def test_dsp_sample_streams_too_and_its_loop_ends_with_the_gate(tmp_path):
    x = Long(tmp_path, 140000, service="dsps")
    start = x.mark()
    x.set(mod=20, sta=10, end=60)                                # LOOP, LOP 0: it loops all the same while it streams
    x.trig("dsps")
    x.w.run(1500)
    x.same(start, 60000, loop=True)
    t.trig(x.w, x.voice["dsps"], note=60, velocity=0)            # its gate closes
    x.w.run(100)
    start = x.mark()
    x.w.run(200)
    assert not any(any(c) for c in x.heard_rows(start)[1])
    x.sound()


def test_a_sample_longer_than_the_pool_holds_plays_whole(tmp_path):
    """Upstream cuts its copy in RAM at 2^22 frames and streams the file; the tests' pool cuts at 150,000."""
    x = Long(tmp_path, 180000)
    x.set()
    x.w.run(1500)
    assert x.stats()["grows"] == 1
    start = x.mark()
    x.trig("sampler")
    x.w.run(3950)
    assert x.same(start, 179900) < AT_ONCE
    x.set(sta=100)                                               # from beyond what the pool holds
    x.w.run(300)
    start = x.mark()
    x.trig("sampler")
    x.w.run(700)
    assert x.same(start, 29000) < AT_ONCE
    x.sound()


def test_a_sample_the_pool_has_no_room_for_streams(tmp_path):
    x = Long(tmp_path, 145000, 2)                                # 580 KB of 1 MB, most of which another mod holds
    x.file("big.wav", noise(146000, 2, 7), 2)
    x.fill("big.wav")
    big = next(m for m in x.pool(1, 2, 0, 0, *[0] * 10, *b"/shared/Samples/big.wav") if m[0] == 0x41)
    x.pool(2, big[5], big[6])                                    # pinned
    x.set(pre=True)
    x.w.run(500)
    for _ in range(2):                                           # each note asks for the whole again, in vain
        start = x.mark()
        x.trig("sampler")
        x.w.run(3200)
        assert x.same(start, 144900) < AT_ONCE
        assert x.stats()["grows"] == 0
    x.pool(3, big[5], big[6])
    x.trig("sampler")                                            # now there is
    x.w.run(1000)
    assert x.stats()["grows"] == 1
    x.sound()


def test_another_file_in_the_row_ends_the_stream(tmp_path):
    x = Long(tmp_path, 180000)
    x.file("other.wav", noise(5000, 1, 3))
    x.set()
    x.w.run(1500)
    x.trig("sampler")
    x.w.run(300)
    x.row(3, "/shared/Samples/other.wav")
    x.w.run(400)
    start = x.mark()
    x.w.run(100)
    assert not any(any(c) for c in x.heard_rows(start)[1])
    x.row(3, "/shared/Samples/long.wav")
    x.w.run(1500)
    start = x.mark()
    x.trig("sampler")
    x.w.run(900)
    assert x.same(start, 40000) < AT_ONCE
    x.sound()


def test_a_mode_that_needs_the_whole_sample_waits_for_it(tmp_path):
    """SLICE: silent while only the start is in, then from the pool."""
    x = Long(tmp_path, 140000)
    start = x.mark()
    x.set(mod=60)
    x.trig("sampler")
    x.w.run(900)
    late, got = x.heard_rows(start)
    assert AT_ONCE < late < 48000 and any(got[0])
    assert x.stats()["grows"] == 1
    x.sound()
