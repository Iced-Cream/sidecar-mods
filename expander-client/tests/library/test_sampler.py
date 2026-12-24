# SPDX-License-Identifier: GPL-3.0-or-later
"""The sampler: LIBRARY's part (services/library/sampler.h) with the RECORDER service, on the runtime's streams and files.
The box sends clicks on one channel, each of RECORDER's inputs has them at a gain of its own (test_recorder.py). What the
work on a take gives is compared with upstream's code in samp_check.cpp; here it is the take, its files and its rows."""
import shutil
import struct
from pathlib import Path

import pytest
import test_recorder as tr
from lib_world import NONE, PORT_GAIN, RECORDER, needs_c, world
from test_recorder import AMP, PERIOD, READY, clicks

pytestmark = needs_c
IDLE, ARMED, RECORDING, CAPTURED, WRITING, DONE, FAILED = range(7)
TOP = 0.891                                                       # normalised: -1 dBFS
FRAME = 48                                                        # a ms


def wav(path):
    """(channels, frames as tuples)"""
    b = Path(path).read_bytes()
    assert b[:4] == b"RIFF" and b[8:16] == b"WAVEfmt " and b[36:40] == b"data"
    _, ch, rate, _, _, bits = struct.unpack_from("<HHIIHH", b, 20)
    n = struct.unpack_from("<I", b, 40)[0]
    assert (rate, bits) == (48000, 24) and len(b) == 44 + n + n % 2 and struct.unpack_from("<I", b, 4)[0] == len(b) - 8
    v = [int.from_bytes(b[k:k + 3], "little", signed=True) / 8388608 for k in range(44, 44 + n, 3)]
    return ch, list(zip(*[v[c::ch] for c in range(ch)]))


def regions(path):
    return [dict(w.split("=") for w in ln.split()[1:]) for ln in Path(path).read_text().split("\n") if ln.startswith("<region>")]


class Samp(tr.Rec):
    def __init__(self, card, **kw):
        super().__init__(card, **kw)
        self.shared = Path(card) / "Expander" / "shared"
        self.steps = 0

    def set(self, *words):
        for w in words:
            self.said(f"samp={w}")

    def samp(self, n, ms=4000):
        return self.until(lambda s: s["samp"]["state"] == n, ms)["samp"]

    def sample(self, *words, ms=500):
        """A take ended by hand; its status and its file."""
        self.set(*words, "arm")
        self.w.run(ms)
        self.set("stop")
        return self.whole()

    def whole(self):
        s = self.samp(DONE)
        return s, wav(self.shared / s["wav"][1:])

    def mark(self, step, tempo=1200):
        """The box's clock: a step's mark."""
        self.w.box.send("CLOCK", stamp=NONE, step=step)
        self.w.run(10)

    def own(self):
        """What is in the mod's folder of the sampler's."""
        return [p.name for p in (Path(self.dir) / "Expander" / "boxes").glob("*/*/library/sampler/*")]


@pytest.fixture
def x(tmp_path):
    return Samp(tmp_path)


def level(p, voice=False):
    v = AMP * PORT_GAIN(p) / world.UNITY
    return min(1.0, v / 0.35) if voice else v


def test_a_take_of_audio_in_is_a_sample_with_its_slices_and_instruments(x):
    assert x.now()["samp"]["state"] == IDLE
    apart = 200 * FRAME                                           # (closer ones are one sound to upstream's transients)
    x.pi.input(x.w.port, 0, apart, AMP)
    x.set("start:thr:-30", "arm")
    x.w.run(1100)
    x.pi.input(x.w.port, 0, 0, 0)
    x.w.run(100)
    x.set("stop")
    s, (ch, f) = x.whole()
    assert (s["wav"], s["row"], s["error"]) == ("/Samples/ONE/SMP_001.wav", "A001", "")
    a, b = clicks(f), clicks(f, 1)
    assert ch == 2 and len(a) >= 5
    assert all(q[0] - p[0] == apart for p, q in zip(a, a[1:])) and [i for i, _ in a] == [i for i, _ in b]
    assert a[0][0] == 96 and len(f) == a[-1][0] + 1 + 480         # trimmed: 2 ms before, 10 after
    assert b[3][1] == pytest.approx(TOP, abs=1e-4) and a[3][1] / b[3][1] == pytest.approx(level(10) / level(11), abs=1e-3)
    assert s["nSlices"] == len(regions(x.shared / "Samples/ONE/SMP_001.sfz")) == len(a) and s["peak"] == int(level(11) * 1000)
    beside, there = regions(x.shared / "Samples/ONE/SMP_001.sfz"), regions(x.shared / "MULTISAMPLE/ONE/SMP_001-slices.sfz")
    assert [r["sample"] for r in beside[:2]] == ["SMP_001.wav"] * 2 and {r["sample"] for r in there} == {"/Samples/ONE/SMP_001.wav"}
    assert [int(r["key"]) for r in beside] == list(range(36, 36 + len(beside)))
    assert [int(r["offset"]) for r in beside[1:]] == [i for i, _ in a[1:]]
    assert int(beside[0]["offset"]) == 0 and int(beside[-1]["end"]) == len(f) - 1
    assert all(int(p["end"]) + 1 == int(q["offset"]) for p, q in zip(beside, beside[1:]))
    one = regions(x.shared / "MULTISAMPLE/ONE/SMP_001.sfz")
    assert one == [{"sample": "/Samples/ONE/SMP_001.wav", "lokey": "0", "hikey": "127", "pitch_keycenter": "60", "loop_mode": "no_loop", "ampeg_release": "0.05"}]
    x.w.run(3000)
    assert [r[4] for r in x.bank("smp", "A")["rows"]] == ["/shared/Samples/ONE/SMP_001.wav"]
    assert [r[4] for r in x.bank("inst", "A")["rows"]] == ["/shared/MULTISAMPLE/ONE/SMP_001-slices.sfz"]
    assert x.own() == []


@pytest.mark.parametrize("src, ports, voice", [("main", (0, 1), 0), ("track:3", (4,), 0), ("voice:1", (12,), 1), ("voice:8", (19, 35), 1)])
def test_each_source_at_its_own_level(x, src, ports, voice):
    """A voice's is what the machine made: the voice gain undone, at most full scale."""
    x.tell([ord("R"), ord("V"), 0, 1, 0])                         # voice 8's OUT is PRE
    _, (ch, f) = x.sample(f"src:{src}", "norm:off", "trim:off", "slices:off")
    assert ch == len(ports)
    for c, p in enumerate(ports):
        at = clicks(f, c)
        assert len(at) > 40 and at[9][1] == pytest.approx(level(p, voice), abs=2e-4)
    assert not (x.shared / "Samples/ONE/SMP_001.sfz").exists()
    assert (x.shared / "MULTISAMPLE/ONE/SMP_001.sfz").exists()


def test_what_came_before_the_start_is_kept(x):
    x.pi.input(x.w.port, 0, 0, 0)
    x.set("start:thr:-30", "pre:500", "trim:off", "slices:off", "arm")
    x.w.run(1000)
    assert x.now()["samp"]["state"] == ARMED and x.status["samp"]["level"] == 0
    x.pi.input(x.w.port, 0, PERIOD, AMP)
    x.w.run(300)
    x.set("stop")
    _, (_, f) = x.whole()
    assert clicks(f)[0][0] == 500 * FRAME                         # the frame that started it is the first after them


def test_play_starts_it_and_stop_ends_it(x):
    x.set("start:play", "pre:0", "trim:off", "arm")
    x.w.run(500)
    assert x.now()["samp"]["state"] == ARMED
    x.play(True)
    x.w.run(700)
    assert x.now()["samp"]["state"] == RECORDING
    x.play(False)
    _, (_, f) = x.whole()
    assert 690 * FRAME <= len(f) <= 760 * FRAME


def test_bars_from_the_next_bar_are_exactly_so_long(x):
    """2 bars at 120: 4 s, from the first step of a bar on, whenever it was armed; its slices a grid."""
    x.play(True)
    x.mark(0)
    x.w.run(300)
    x.set("start:bar", "len:2", "slices:grid:8", "pre:0", "arm")
    x.w.run(400)
    x.mark(5)
    assert x.now()["samp"]["state"] == ARMED
    x.mark(16)
    x.w.run(1990)
    assert x.now()["samp"]["state"] == RECORDING
    x.mark(32)
    x.w.run(2040)                                                 # (a clock a little late)
    assert x.now()["samp"]["state"] == RECORDING
    x.mark(48)
    s, (_, f) = x.whole()
    assert len(f) == 4 * 48000 and (s["nSlices"], s["bpm"]) == (8, 120)
    at = [int(r["offset"]) for r in regions(x.shared / "Samples/ONE/SMP_001.sfz")]
    assert at[0] == 0 and all(abs(a - 24000 * k) <= 48 for k, a in enumerate(at))


def test_bars_without_a_clock_follow_the_tempo_given(x):
    x.set("len:1", "bpm:240", "arm")
    _, (_, f) = x.whole()
    assert len(f) == 48000


def test_it_ends_by_itself(x):
    x.set("max:1", "trim:off", "arm")
    _, (_, f) = x.whole()
    assert len(f) == 48000


def test_names(x):
    folder = x.shared / "Samples" / "ONE"
    folder.mkdir(parents=True)
    (folder / "SMP_041.wav").write_bytes(b"x")
    x.set("slices:off")
    assert x.sample()[0]["wav"] == "/Samples/ONE/SMP_042.wav"
    first = x.sample("name:my kick!", ms=300)
    assert first[0]["wav"] == "/Samples/ONE/my_kick_.wav"
    again = x.sample(ms=800)                                      # written over, as upstream's; the row stays
    assert again[0]["wav"] == first[0]["wav"] and len(again[1][1]) > len(first[1][1])
    (folder / "theirs.wav").write_bytes(b"x")
    x.set("name:theirs", "arm")
    x.w.run(300)
    x.set("stop")
    assert x.samp(FAILED)["error"] == "a computer put a file of that name there"
    assert (folder / "theirs.wav").read_bytes() == b"x"
    x.w.run(500)
    assert x.own() == []


def test_silence_is_no_sample(x):
    x.pi.input(x.w.port, 0, 0, 0)
    x.set("arm")
    x.w.run(300)
    x.set("stop")
    assert x.samp(FAILED)["error"] == "no sound"
    assert not (x.shared / "Samples").exists()


def test_cancel_and_again_at_once(x):
    x.set("arm")
    x.w.run(300)
    x.set("cancel")
    x.set("arm")                                                  # its file waits until the first one's is gone
    x.w.run(700)
    x.set("stop")
    s, (_, f) = x.whole()
    assert s["wav"].endswith("SMP_001.wav") and len(f) > 300 * FRAME
    x.set("start:thr:-1", "src:track:1", "arm")                   # never that loud
    x.w.run(400)
    x.set("stop")
    assert x.samp(IDLE)["error"] == ""
    x.w.run(500)
    assert x.own() == [] and len(list((x.shared / "Samples/ONE").glob("*.wav"))) == 1


@pytest.mark.parametrize("ms", [None, 0, 10, 40, 100])
def test_another_project_does_not_cost_a_take(x, ms):
    """While it runs (None), and so long after its end: it belongs to the project it is finished in."""
    x.set("trim:off", "slices:grid:4", "arm")
    x.w.run(2000)
    if ms is None:
        x.w.box.set_project(0x22, "TWO")
        x.w.run(700)
        assert x.now()["samp"]["state"] == RECORDING
        x.set("stop")
    else:
        x.set("stop")
        x.w.run(ms)
        x.w.box.set_project(0x22, "TWO")
    s, (_, f) = x.whole()
    assert s["error"] == "" and s["row"] == "A001" and len(f) >= 2000 * FRAME and s["nSlices"] == 4
    assert all(q[0] - p[0] == PERIOD for p, q in zip(clicks(f), clicks(f)[1:]))
    x.w.run(1000)
    assert x.own() == []                                          # what the change was to tidy goes after it


def test_a_very_short_one_is_whole(x):
    s, (_, f) = x.sample("trim:off", ms=0)
    assert len(f) == s["ms"] * FRAME + len(f) % FRAME and s["row"] == "A001"


def test_beside_a_take_of_the_recorder(x):
    x.said("rec=ch:all")
    x.said("rec=start")
    x.w.run(300)
    _, (_, f) = x.sample("src:main", ms=700)
    assert len(clicks(f)) > 60 and all(q[0] - p[0] == PERIOD for p, q in zip(clicks(f), clicks(f)[1:]))
    x.said("rec=stop")
    r = x.state(0)
    assert r["drops"] == 0 and len(x.files(r["take"])) == 25


def test_the_words(x):
    assert x.said("samp") == "samp: idle, src IN L/R, start now, pre 50 ms, free <= 30 s, slices trans, clock 0 bpm, 0.0 s"
    x.set("src:voice:3", "start:thr:-20", "len:4", "slices:grid:200", "pre:5000", "bpm:9")
    s = x.now()["samp"]
    x.w.run(600)
    s = x.now()["samp"]
    assert (s["src"], s["sub"], s["start"], s["thr"], s["bars"], s["slices"], s["grid"], s["preMs"]) == (3, 2, 1, -20, 4, 2, 92, 1000)
    assert x.said("samp").startswith("samp: idle, src VOICE 3, start thr -20 dB, pre 1000 ms, 4 bars, slices grid,")
    (code, words), _ = x.cmd("samp=src:kazoo")
    assert code == 409 and words.startswith("samp: src:in|main|track:1..8|voice:1..8: idle,")
    x.set("arm")
    (code, words), _ = x.cmd("samp=arm")
    assert code == 409 and words.startswith("samp: busy: a take is armed: armed,")


def test_without_a_recorder_it_says_so(tmp_path):
    x = Samp(tmp_path, recorder=False)
    (code, words), _ = x.cmd("samp=arm")
    assert code == 409 and READY in words


def test_a_recorder_that_goes_fails_the_take(x):
    x.set("arm")
    x.w.run(500)
    x.mod.release(RECORDER)
    assert x.samp(FAILED, 5000)["error"] == "the recorder is not there any more"
    x.w.run(500)
    assert x.own() == []


def test_what_a_cut_left_goes_at_the_next_start(tmp_path):
    x = Samp(tmp_path / "a")
    x.set("arm")
    x.w.run(500)
    assert x.own() == ["take.wav"]
    shutil.copytree(tmp_path / "a", tmp_path / "b")
    y = Samp(tmp_path / "b")
    y.w.run(500)
    assert y.own() == [] and y.sample()[0]["row"] == "A001"
