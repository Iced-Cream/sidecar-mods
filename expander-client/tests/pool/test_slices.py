# SPDX-License-Identifier: GPL-3.0-or-later
"""CHOP's slice maps end to end (port plan WP5.2, `make pooltest`): a sample in a row of the project's SAMPLES list, its map
found among the INSTRUMENTS rows, the edits by upstream's console words, the file LIBRARY writes and what the CHOP voice
then plays. The files are compared with what upstream 0.5.3's own functions make of the same edits (../library/
slices_check.cpp, "edits")."""
import hashlib
import shutil
import subprocess

import pytest

import crt
import test_blobs_run as t
import world
from test_samples_pool import LABEL, LIBRARY, NONE, REFS, SERVICES, Track

pytestmark = pytest.mark.skipif(world.Pi is not crt.CPi, reason="run with EXPANDER_RUNTIME=c")
LABEL["chop"] = "CHOP"
INPUTS = REFS / "inputs"


class Cut(Track):
    """Tracks of one CHOP voice each. The rows A001 steps.wav, A002 steps_st.wav, and what a test adds; the project ONE."""

    def __init__(self, tmp_path, tracks=(0,), files=(), instruments=(), **kw):
        self.card, self.instruments = tmp_path / "Expander" / "shared", instruments
        (self.card / "Samples").mkdir(parents=True)
        for name in ("steps", "steps_st"):
            shutil.copy(INPUTS / f"{name}.wav", self.card / "Samples")
        for name, data in dict(files).items():
            (self.card / name).parent.mkdir(parents=True, exist_ok=True)
            (self.card / name).write_bytes(data if isinstance(data, bytes) else data.encode())
        super().__init__(tmp_path, tracks=tracks, machines=("chop",), **kw)

    def rows(self):
        self.control = self.mod.grants[LIBRARY].control
        self.w.box.set_project(0x11, "ONE")
        self.w.run(1500)                                          # the lists, and the card's index
        for k, name in enumerate(("steps", "steps_st")):
            self.words(f"pool=smp:replace:A{k + 1:03}:/shared/Samples/{name}.wav:force")
        for k, name in enumerate(self.instruments):
            self.words(f"pool=inst:replace:A{k + 1:03}:/shared/{name}:force")
        self.w.run(300)

    def words(self, line, ms=30):
        before = len(self.mod.msgs)
        self.w.box.send("MSG", inst=self.control, stamp=NONE, data=b"PC" + line.encode())
        got = []
        for _ in range(100):
            self.w.run(ms)
            got = [bytes(m[2:]).decode() for _, m in self.mod.msgs[before:] if bytes(m[:2]) == b"PA"]
            if got:
                break
        assert len(got) == 1, (line, got)
        return got[0]

    def edit(self, *what, track=0):
        """Each "grid:8" .. as upstream's word for the track's voice; what they were answered."""
        out = []
        for w in what:
            word, _, rest = w.partition(":")
            out.append(self.words(f"chop={word}:{track}" + (f":{rest}" if rest else "")).removeprefix("chop: "))
        return out

    def map(self, track=0):
        """[(start, end)] of the voice's slices."""
        s = self.words(f"chop=map:{track}")
        assert "slices" in s, s
        return [tuple(map(int, x.split(":")[1].split("-"))) for x in s.split(": ", 2)[2].split()[:20] if x.count("-") == 1 and x[-1].isdigit()]

    def choose(self, row, slice_=0, track=0, ms=1500, **knobs):
        p = [row, 2 * slice_ + 1, 64, 0, 0, 0, 0, 127] + [0] * 8
        for k, v in knobs.items():
            p[int(k[1:]) - 1] = v
        t.param(self.w, self.voices[track]["chop"], 0, *[v * 128 for v in p])
        self.w.run(ms)

    def hit(self, ms=600, note=60, track=0):
        """(frames of silence first, the frames it sounds)"""
        start = self.mark()
        t.trig(self.w, self.voices[track]["chop"], note=note, velocity=127)
        self.w.run(ms)
        late, got = self.heard(start, None if len(self.voices) == 1 else track)
        return late, max((i for i, v in enumerate(got[0]) if v), default=0)

    def saved(self):
        self.w.run(1600)
        return {str(p.relative_to(self.card)): p.read_text() for p in self.card.glob("CHOP/**/*.sfz")}

    def instruments_now(self):
        self.w.run(1500)
        self.w.box.send("MSG", inst=self.control, stamp=NONE, data=b"PN" + bytes([2, 0, 0]))
        before = len(self.mod.msgs)
        self.w.run(50)
        return next(bytes(m) for _, m in self.mod.msgs[before - 1:] if bytes(m[:3]) == b"PN\2")


def sha(data):
    return hashlib.sha256(data).hexdigest()


def upstream(name, *edits, sample=None):
    """(the file, the answers) of upstream's functions for the edits of a sample that had no map."""
    wav = INPUTS / f"{name}.wav"
    r = subprocess.run([SERVICES / "slices_check", "edits", wav, sample or f"/Samples/{name}.wav", name, sha(wav.read_bytes()), *edits],
                       capture_output=True, text=True, check=True)
    return r.stdout, r.stderr.split()


def file_name(name, project="ONE"):
    return f"CHOP/{project}/{name}-{sha((INPUTS / f'{name}.wav').read_bytes())[:8]}.chop.sfz"


@pytest.fixture
def x(tmp_path):
    return Cut(tmp_path)


def test_a_sample_without_a_map_plays_grid_16_and_nothing_is_written(x):
    x.choose(1)
    late, n = x.hit()
    assert late < 14 * 4 + 12 + 96 and 5900 < n < 6000
    x.w.run(1500)
    assert not x.saved() and len(x.map()) == 16


EDITS = [
    ("steps", ["grid:8"]),
    ("steps_st", ["grid:5", "set:2:pitch:-7", "set:2:rev:1", "set:0:gain:-3", "set:0:choke:2"]),
    ("steps", ["trans:100"]),
    ("steps_st", ["trans:127", "undo", "undo"]),
    ("steps", ["add:4000", "add:17001", "add:4001", "del:3", "merge:2", "split:1", "split:4:12345", "start:2:3000", "end:5:20000"]),
    ("steps_st", ["grid:2", "del:1", "del:1", "undo", "end:1:9999", "start:2:1", "set:1:nudge:-9999", "set:2:loop:2", "set:2:stut:7"]),
    ("steps", ["grid:1", "grid:65", "del:99", "merge:16", "split:40", "end:0:5", "set:1:dec:300", "set:1:tape:1", "set:1:poly:1", "set:3:gate:1"]),
    ("steps", ["grid:64", "add:100", "split:1"]),
]


@pytest.mark.parametrize("name,edits", EDITS, ids=[" ".join(e[1])[:30] for e in EDITS])
def test_edits_give_upstreams_file(x, name, edits):
    x.choose(1 if name == "steps" else 2)
    want, answers = upstream(name, *[e for e in edits if e not in ("grid:1", "grid:65")])
    got = x.edit(*edits)
    if "grid:65" in edits:                                        # (refused by chop.cpp, not by the function)
        assert got[:2] == ["refused"] * 2
        got = got[2:]
    assert got == answers
    x.w.run(3000 if "trans:100" in edits else 300)               # (answered when it begins; a step takes 512 frames)
    assert x.saved() == {file_name(name): want}
    x.sound()


def test_an_edit_is_heard_and_its_map_comes_back(tmp_path):
    x = Cut(tmp_path)
    x.choose(1)
    assert x.edit("grid:4") == ["ok"]
    assert 23000 < x.hit()[1] < 24000
    assert file_name("steps").split("/")[-1].removesuffix(".sfz").encode() in x.instruments_now()
    x.edit("set:1:gate:1")                                        # written again: the row takes the new content
    text = x.saved()
    assert "sc_gate=1" in text[file_name("steps")]
    x.w.run(1000)
    assert "CHANGED" not in x.words("pool=inst:accept:A001")
    x.edit("undo")
    x.saved()
    x.release(LIBRARY)
    x.w.run(300)
    x.grant_library()                                             # a new one knows of it from the list and the card alone
    x.w.run(1500)
    assert len(x.map()) == 4 and 23000 < x.hit()[1] < 24000
    x.choose(2)
    assert x.hit()[1] < 6100
    x.choose(1)
    assert 23000 < x.hit()[1] < 24000


def test_two_tracks_share_a_sample(tmp_path):
    x = Cut(tmp_path, tracks=(0, 1))
    x.choose(1), x.choose(1, track=1)
    assert x.edit("grid:3", track=1) == ["ok"]
    x.w.run(100)
    assert 31000 < x.hit(900)[1] < 32000 and 31000 < x.hit(900, track=1)[1] < 32000
    assert x.edit("del:1", track=2) == ["refused"]


def test_the_samplers_map_is_read_and_becomes_chops(tmp_path):
    v1 = "".join(f"<region> sample=steps.wav key={36 + k} offset={k * 6000} end={k * 6000 + 5999}\n" for k in range(5))
    x = Cut(tmp_path, files={"Samples/steps-slices.sfz": v1}, instruments=["Samples/steps-slices.sfz"])
    x.choose(1)
    assert x.map() == [(k * 6000, k * 6000 + 6000) for k in range(5)]
    assert 5500 < x.hit()[1] < 6100
    text = x.saved()[file_name("steps")]
    assert text.startswith("// sidecar slicemap 2\n") and text.count("<region>") == 5
    assert (x.card / "Samples" / "steps-slices.sfz").read_text() == v1


def test_a_map_that_is_not_ours_is_found_by_the_samples_content_and_saved_beside(tmp_path):
    """Put on the card by a computer, its sample under another name since: it may be read, not written over."""
    text, _ = upstream("steps", "grid:3", sample="/Samples/before/other.wav")
    late = {"Mine/my map.chop.sfz": text, "Mine/bad.chop.sfz": "// sidecar slicemap 9\n<region> offset=1", "Mine/other.chop.sfz": upstream("steps_st", "grid:2")[0]}
    x = Cut(tmp_path, files=late, instruments=["Mine/bad.chop.sfz", "Mine/other.chop.sfz", "Mine/my map.chop.sfz"])
    x.choose(1)
    assert len(x.map()) == 3
    assert x.edit("grid:6") == ["ok"]
    text_now = x.saved()
    assert (x.card / "Mine" / "my map.chop.sfz").read_text() == text and [t.count("<region>") for t in text_now.values()] == [6]
    names = x.instruments_now()
    assert b"my map" not in names and next(iter(text_now)).split("/")[-1].removesuffix(".sfz").encode() in names
    x.choose(2)
    assert len(x.map()) == 2


def test_a_slices_own_sample_plays(tmp_path):
    """RESAMPLE's, from a 0.5.3 card: the first slice, which 0.5.3 itself does not read again."""
    text, _ = upstream("steps", "grid:4")
    lines = text.splitlines(keepends=True)
    at = next(i for i, ln in enumerate(lines) if ln.startswith("<region>"))
    lines[at] = "<region> key=36 offset=0 sc_from=0 sc_to=24000 loop_mode=one_shot sample=/Samples/steps_st.wav\n"
    x = Cut(tmp_path, files={"Mine/a.chop.sfz": "".join(lines)}, instruments=["Mine/a.chop.sfz"])
    x.choose(1)
    assert x.hit(2300)[1] > 40000                                 # the other file, whole
    assert x.edit("set:2:pitch:1", "del:1") == ["ok", "ok"]
    x.w.run(100)
    assert 21000 < x.hit()[1] < 24000
    x.sound()


def test_lazy_taps_become_slices(x):
    x.choose(1)
    x.words("chop=lat:0")
    assert x.edit("lazy:arm") == ["ok"]
    for _ in range(3):
        x.w.run(200)
        t.trig(x.w, x.voice["chop"], note=60)
    x.w.run(60)
    assert x.edit("lazy:tap", "lazy:undo", "lazy:stop", "lazy:stop") == ["ok", "ok", "ok", "refused"]
    x.w.run(700)
    cuts = x.map()
    assert len(cuts) == 3 and cuts[-1][1] == 96000
    assert all(9000 < b[0] - a[0] < 12500 for a, b in zip(cuts, cuts[1:]))
    assert x.edit("undo") == ["ok"] and len(x.map()) == 16


def test_another_project_has_its_own_maps(x):
    x.choose(1)
    x.edit("grid:4")
    x.w.box.set_project(0x12, "TWO")                              # before it was written
    x.w.run(2500)
    x.words("pool=smp:replace:A001:/shared/Samples/steps.wav:force")
    x.w.run(1500)
    assert len(x.map()) == 16
    x.edit("grid:7")
    text = x.saved()
    assert {k: v.count("<region>") for k, v in text.items()} == {file_name("steps"): 4, file_name("steps", "TWO"): 7}


def test_the_words_that_are_no_edit(x):
    assert x.words("chop=map:0") == "chop: voice 0 has no map yet"
    assert x.words("chop=lat:100") == "chop: LAZY latency 100 frames"
    assert "estimate" in x.words("chop=lat:auto")
    assert x.words("chop=what").startswith("chop: chop=grid:V:N")
    assert x.edit("grid:4", "set:1:nothing:1", "lazy:never") == ["refused"] * 3
    x.choose(1)
    assert x.edit("play:3", "play:40") == ["ok", "refused"]
    assert "V1 steps 16 slices" in x.words("chop")
