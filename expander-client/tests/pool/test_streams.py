# SPDX-License-Identifier: GPL-3.0-or-later
"""DSP SAMPLE and SAMPLER playing long samples from the card (port plan WP5.2): the pool holds the start of the sample, or
as much as it takes, and the voice reads the rest while it plays. What is heard is compared, to the bit, with upstream's
own StreamVoice on a file that is always read in time (stream/stream_check.cpp), so a read that came late or a frame from the
wrong place would show. The tests' pool is 1 MB and cuts a sample at 150,000 frames."""
import random
import re
import struct
import subprocess
import wave

import pytest

import crt
import test_blobs_run as t
import world
from test_instruments import Band
from test_samples_pool import SERVICES, SMP, Track
from test_shared_service import crowd

pytestmark = pytest.mark.skipif(world.Pi is not crt.CPi, reason="run with EXPANDER_RUNTIME=c")
MOD, STA, END, LOP = 11, 12, 13, 14
AT_ONCE = 14 * 4 + 12 + 96
COUNT, LEAD = 48, 4800                                            # MULTISAMPLE's box stamps: frames a count, and what they wait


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


def test_library_counts_the_silence_a_late_card_makes(tmp_path):
    """Four octaves up a voice needs more than the simulated card brings: it is silent for a while, again and again."""
    x = Long(tmp_path, 400000, 2)
    x.set(sta=50)                                                # from beyond what the pool holds
    x.w.run(3000)

    def lib():
        before = len(x.mod.msgs)
        x.w.box.send("MSG", inst=x.control, stamp=0x3FFF, data=b"PClib")
        x.w.run(100)
        return [bytes(m[2:]).decode() for _, m in x.mod.msgs[before:] if bytes(m[:2]) == b"PA"][0]
    x.trig("sampler")
    x.w.run(5500)                                                # to its end
    assert lib().endswith("; samples: 0 ms of silence from a late card")
    x.set(sta=50, tun=112)
    x.w.run(500)
    start = x.mark()
    x.trig("sampler")
    x.w.run(3000)
    got = x.heard_rows(start)[1][0]
    got = got[:max(i for i, v in enumerate(got) if v) + 1]
    silent = sum(not any(got[k:k + 4]) for k in range(0, len(got), 4)) * 4   # (a zero by itself is sound)
    said = re.search(r"; samples: (\d+) ms of silence from a late card$", lib())
    assert silent > 4800 and abs(int(said[1]) - silent / 48) < 5, (said, silent / 48)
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


@pytest.fixture(autouse=True)
def stamps(monkeypatch):
    """The box's profile says how it stamps, as expander-runtime's test_stamps.py has it; what has no stamp goes at once."""
    plain = world.profile
    monkeypatch.setattr(world, "profile", lambda label="MODEL BOX": plain(label) + struct.pack("<BHHH", 0x0A, 4, COUNT, LEAD))


class Set(Band):
    """MULTISAMPLE with one instrument in two rows: A006 held whole, A007 only its samples' starts."""

    def __init__(self, tmp_path, files, regions, pre=False, rate=48000):
        super().__init__(tmp_path, only=[])
        self.pre = pre
        for name, (data, ch) in files.items():
            with wave.open(str(self.set / name), "wb") as w:
                w.setnchannels(ch), w.setsampwidth(2), w.setframerate(rate), w.writeframes(data)
        for row, load in ((6, "ram"), (7, "stream")):
            (self.set / f"{load}.sfz").write_text(f"<control> sidecar_load={load}\n{regions}\n")
            self.instrument(row, f"{load}.sfz")

    def choose(self, row, **k):
        p = [row, 127, 100, 0, 64, 64, 64, 64, 64, 64, 0, 0, 0, 0, 0, 0]
        for n, v in k.items():
            p[{"strt": 10, "loop": 11, "chd": 12, "rel": 7}[n]] = v
        t.param(self.w, self.voice["msamp"], 0, *[x * 128 for x in p])
        t.param(self.w, self.voice["msamp"], 16, 16383 if self.pre else 0)
        self.w.run(700)

    def play(self, ms, gate=None, note=60):
        start = self.mark()
        at = (start // COUNT // 8 + 1) * 8                       # stamped, and at the same place in a render block each time
        self.stamped(at, note, 100)
        if gate:
            self.w.run(gate)
            self.stamped(at + gate * 48 // COUNT, note, 0)
        self.w.run(ms - (gate or 0) + (LEAD + 8 * COUNT) // 48)
        late, got = self.heard(start)
        assert late < LEAD + 8 * COUNT + AT_ONCE and any(got[0][-2000:]) == any(got[1][-2000:])
        return got

    def stamped(self, count, note, velocity):
        self.w.box.send("TRIG", inst=self.voice["msamp"], stamp=count & 0x3FFF, note=note, velocity=velocity, n=0, param=[], value=[])

    def quiet(self):
        self.off(60)
        self.w.run(1800)


def both(x, ms, **k):
    """The row held whole, then the one from the card; frames compared: all that were heard of both."""
    note = k.pop("note", 60)
    gate = k.pop("gate", None)
    out = []
    for row in (6, 7):
        x.choose(row, **k)
        out.append(x.play(ms, gate, note))
        x.quiet()
    n = min(len(g[0]) for g in out)
    assert n > 40 * ms and any(out[0][0][n - 3000:n])
    for a, b in zip(*out):
        assert a[:n] == b[:n], next((i, a[i:i + 4], b[i:i + 4]) for i in range(n) if a[i] != b[i])


FOREVER = "ampeg_release=0.05"
SETS = {   # channels, frames, region, a pair, what is done
    "one": (1, 100000, "", False, {}),
    "pair": (2, 60000, "pan=30 width=50 position=-20", True, {}),
    "stereo_on_a_mono_track": (2, 60000, "", False, {}),
    "two_octaves_up": (2, 60000, "", True, dict(note=84, ms=200)),
    "a_sustain_loop_in_the_start": (1, 100000, "loop_mode=loop_sustain loop_start=3000 loop_end=9000 ampeg_release=1", False, dict(gate=400)),
    "a_loop_further_on": (1, 100000, "loop_mode=loop_continuous loop_start=50000 loop_end=60000", False, dict(ms=2000)),
    "a_chord": (2, 60000, "", True, dict(chd=16)),
    "an_offset": (1, 100000, "offset=40000", False, dict(ms=900)),
    "an_end": (1, 100000, "end=50000", False, dict(ms=1000)),
    "a_part_of_the_start": (1, 100000, "", False, dict(strt=20, ms=1200)),
}


@pytest.mark.parametrize("name", SETS)
def test_an_instrument_sounds_the_same_from_the_card(tmp_path, name):
    ch, frames, region, pre, how = SETS[name]
    x = Set(tmp_path, {"long.wav": (noise(frames, ch), ch)}, f"<region> sample=long.wav pitch_keycenter=60 {FOREVER} {region}", pre)
    how = dict(how)
    both(x, how.pop("ms", 1100), **how)
    x.sound()


def test_an_instruments_very_long_sample_plays_to_its_end(tmp_path):
    """Past what the pool holds of one sample, against a file with that part of it alone."""
    data = noise(180000, 1)
    x = Set(tmp_path, {"long.wav": (data, 1), "part.wav": (data[2 * 139990:], 1)}, "")
    for row, name, at in ((8, "long", 140000), (9, "part", 10)):
        (x.set / f"{name}.sfz").write_text(f"<region> sample={name}.wav pitch_keycenter=60 offset={at}\n")
        x.instrument(row, f"{name}.sfz")
    out = []
    for row in (8, 9):
        x.choose(row)
        start = x.mark()
        x.w.run(20)
        t.trig(x.w, x.voice["msamp"], note=60, velocity=100)
        x.w.run(1100)
        out.append(x.heard(start)[1][0])
        x.quiet()
    assert len(out[0]) > 39900 and out[0][:39900] == out[1][:39900]
    x.sound()


def test_many_notes_stream_at_once(tmp_path):
    """Ten stereo ones: the simulated card brings 32 KB every 10 ms, enough for sixteen at 48 kHz and no more."""
    x = Set(tmp_path, {"long.wav": (noise(60000, 2), 2)}, "<region> sample=long.wav pitch_keycenter=60 ampeg_release=4", True)
    out = []
    for row in (6, 7):
        x.choose(row)
        start = x.mark()
        for k in range(10):
            t.trig(x.w, x.voice["msamp"], note=48 + k, velocity=100)
        x.w.run(900)
        out.append(x.heard(start)[1])
        x.quiet()
        x.w.run(4000)
    n = 48 * 850
    for a, b in zip(*out):
        assert len(a) >= n and a[:n] == b[:n], next((i, a[i:i + 4], b[i:i + 4]) for i in range(n) if a[i] != b[i])
    x.sound()


def test_a_loop_there_is_no_room_for_does_not_play(tmp_path):
    """The start of the sample is all the pool takes: the note plays on past the loop, as upstream's does."""
    x = Set(tmp_path, {"long.wav": (noise(140000, 2), 2)}, "")
    crowd(x)
    (x.set / "loop.sfz").write_text("<region> sample=long.wav pitch_keycenter=60 loop_mode=loop_continuous loop_start=50000 loop_end=60000\n")
    x.instrument(8, "loop.sfz")
    out = []
    for loop in (0, 64):                                         # AUTO, then OFF
        x.choose(8, loop=loop)
        x.w.run(1000)
        out.append(x.play(3500)[0])
        x.quiet()
    assert len(out[0]) > 139000 and any(out[0][136000:139000]) and out[0][:139000] == out[1][:139000]
    x.sound()
