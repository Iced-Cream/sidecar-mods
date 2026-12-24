# SPDX-License-Identifier: GPL-3.0-or-later
"""GRANULAR, CHOP, MULTISAMPLE and LIVE IN under expander-runtime's C runtime and its simulated wire (`make pooltest`):
they load, are granted, and play from expander-core's BOX POOL with LIBRARY in a request of its own. The
reference check (../refs) proves the sound with a stand-in for the pool; here the pool and the messages are the real
ones. CHOP's map is a file on the card, which LIBRARY finds (more of that: test_slices.py); an instrument the mod
sends to the voice itself.

The host build plays here, so a render may differ from the AArch64 reference by a few steps (no contracted
multiply-adds); `make test` has the bit exact check."""
import hashlib
import os
import shutil
from pathlib import Path

import pytest

import crt
import test_blobs_run as t
import world
from sim.box import Mod, ModReq
from test_samples_pool import BYTES, CORE, K, LIBRARY, NONE, READ, REFS, SERVICES, UNITY, check_refs, matches, say, u14

import sampled_cases  # noqa: E402  (tests/refs, on the path by test_samples_pool)

pytestmark = pytest.mark.skipif(world.Pi is not crt.CPi, reason="run with EXPANDER_RUNTIME=c")
INPUTS = REFS / "inputs"
LABEL = {"granular": "GRANULAR", "chop": "CHOP", "msamp": "MULTISAMPLE", "livein": "LIVE IN"}
LATE = 14 * 4 + 12 + 96                                           # the next block and the ring: it waited for nothing


class One:
    """One voice of one machine, LIBRARY beside it, the project's rows A001..A005 in the card's shared folder."""

    def __init__(self, tmp_path, service, inputs=(), control="LIBRARY", maps=None):
        def blob(label, path):
            return (K.BLOB, label, path.read_bytes(), 1)
        core = Mod(3, items=[blob("BOX POOL", CORE / "boxpool_small.exb")], requests=[ModReq(0, [], control="BOX POOL")],
                   invites=lambda g: {0: [(READ | BYTES, NONE)]} if 0 in g else {})

        def routes(g):
            if not g.get(0) or g[0].group == NONE:
                return {}
            v = g[0].group                                        # a route names the group, not its member
            return {**{p: ((1, v, p), (0, p, 0), UNITY) for p in (0, 1)},
                    **{2 + n: ((0, ch, 0), (1, v, port), UNITY) for n, (ch, port) in enumerate(inputs)}}
        # ~T PUSER is expander-core's test user: it passes the mod's bytes to the pool, and the answers back
        controls = {"LIBRARY": SERVICES / "library.exb", "~T PUSER": CORE / "t_puser.exb"}
        voice = Mod(4, items=[blob(LABEL[service], SERVICES / f"{service}.exb"), blob(control, controls[control])],
                    requests=[ModReq(0, [[LABEL[service], 1, 1]], plays=1), ModReq(LIBRARY, [], control=control)],
                    routes=routes, invites=lambda g: {LIBRARY: [(BYTES, NONE)]} if LIBRARY in g else {})
        folder = tmp_path / "Expander" / "shared" / "Samples"
        folder.mkdir(parents=True)
        for name in sampled_cases.SAMPLES:
            shutil.copy(INPUTS / f"{name}.wav", folder)
        self.w = t.running(core, voice, card_dir=tmp_path, services=(1, 2, 3, 4, 5, 6, 8, 10))
        self.mod = self.w.box.mods[1]
        g = self.mod.grants[0]
        self.voice, self.control = g.handles(0)[0], self.mod.grants[LIBRARY].control
        assert self.control != NONE
        self.w.run(100)                                           # its lists are read, a record a step
        for k, name in enumerate(sampled_cases.SAMPLES if control == "LIBRARY" else ()):
            say(self.w, self.control, f"set:A{k + 1:03}:/shared/Samples/{name}.wav")
        if maps:
            (folder / "case.chop.sfz").write_text(slice_file(maps))
            self.tell(self.control, b"PCpool=inst:replace:A001:/shared/Samples/case.chop.sfz:force")
        self.w.run(300 if maps else 20)
        self.dropped = self.w.pi.inst()["dropped"]                # before: what was asked ahead of LIBRARY's grant

    def tell(self, inst, data):
        self.w.box.send("MSG", inst=inst, stamp=NONE, data=data)

    def slot(self, name):
        """The pool slot a sample is loaded into, asked for as a control service will."""
        before = len(self.mod.msgs)
        self.tell(self.control, bytes([0x10, 1, *u14(1), 0, *[0] * 10, *f"/shared/Samples/{name}.wav".encode()]))
        self.w.run(400)
        ready = [m for _, m in self.mod.msgs[before:] if m[0] == 0x41 and m[7] == 2]
        return ready[-1][5] | ready[-1][6] << 7

    def heard(self, start):
        lr = [[check_refs.voice_gain(round(v * 32768)) for v in x] for x in self.w.pi.heard(self.w.port, start)]
        first = next((i for i, f in enumerate(zip(*lr)) if any(f)), len(lr[0]))
        return first, [x[first:] for x in lr]

    def play(self, lines, ms):
        """A reference case's lines at frame 0, in the box's own words: what comes before the trig first, then the trig."""
        lines = [ln.split() for ln in lines if ln.split()[0] in ("param", "msg", "trig")]
        for ln in lines:                                          # rows are LIBRARY's to answer, not the case's
            if ln[0] == "param" and ln[1] == "0":
                t.param(self.w, self.voice, int(ln[2]), int(ln[3]))
            elif ln[0] == "msg" and bytes.fromhex(ln[2])[:2] not in (b"SS", b"CB", b"CS", b"CE", b"CK"):
                self.tell(self.voice, bytes.fromhex(ln[2]))
        self.w.run(400)                                           # the row is selected: loaded, pinned, the voice told
        start = self.w.pi.heard_frames(self.w.port)
        trig = next(ln for ln in lines if ln[0] == "trig")
        t.trig(self.w, self.voice, note=int(trig[2]), velocity=int(trig[3]))
        self.w.run(ms)
        return self.heard(start)

    def sound(self):
        n = self.w.pi.inst()
        assert t.clean(self.w.pi.stat(self.w.port)) and n["dropped"] == self.dropped, (self.w.pi.stat(self.w.port), n)


def slice_file(name):
    """A reference's slice map as CHOP's file (upstream's core/chop/slicemap.h)."""
    wav = "steps_st" if "_pre" in name else "steps"
    words = ("transpose", "tune", "volume", None, None, None, None, "group", "sc_nudge", "sc_stut", "sc_stutlen", "sc_stutdec", None,
             "sc_tapems", "sc_nbr", None, "sc_poly", "sc_gate")
    out = [f"// sidecar slicemap 2\n<global> sc_sha={hashlib.sha256((INPUTS / f'{wav}.wav').read_bytes()).hexdigest()} sample=/Samples/{wav}.wav\n"]
    for start, end, *v in sampled_cases.read_map(INPUTS / f"chop_{name}.map.txt"):
        rev, atk, dec, loop, tape = v[3], v[4], v[5], v[6], v[12]
        more = [f"{w}={n}" for w, n in zip(words, v) if w]
        more += ["direction=reverse"] * rev + [f"ampeg_attack={atk / 1000}", f"ampeg_decay={dec / 1000}"]
        more += [["loop_mode=one_shot", "loop_mode=loop_continuous", "loop_mode=loop_continuous loop_type=alternate"][loop]]
        out.append(f"<region> offset={start} end={end - 1} {' '.join(more)} {['', 'sc_tape=stop', 'sc_tape=spin'][tape]}\n")
    return "".join(out)


def case(service, name):
    _, _, lines, _ = next(c for c in sampled_cases.cases(service, REFS) if c[0] == f"machines/{service}_{name}")
    data, ch = check_refs.read_wav(REFS / "machines" / f"{service}_{name}.wav")
    lr = [data[0::ch], data[ch - 1::ch]]
    first = next(i for i, f in enumerate(zip(*lr)) if any(f))
    return lines, [x[first:] for x in lr]


@pytest.mark.parametrize("service,name,frames", [
    ("granular", "card_perc", 23000), ("granular", "pad_pre", 23000), ("chop", "stutter", 24000),
    ("chop", "stereo_pre", 24000)])
def test_a_first_trig_is_upstreams_render(tmp_path, service, name, frames):
    """Up to before the case's note-off."""
    x = One(tmp_path, service, maps=name if service == "chop" else None)
    lines, want = case(service, name)
    late, got = x.play(lines, 700)
    assert late < LATE
    matches(got, want, 4, frames)
    x.sound()


def test_a_slice_map_from_the_card_plays(tmp_path):
    """The first slice, up to the next trig of the case."""
    x = One(tmp_path, "chop", maps="map")
    lines, want = case("chop", "map")
    late, got = x.play(lines, 60)
    assert late < LATE
    matches(got, want, 4, 2300)
    x.sound()


def test_an_instrument_plays_from_the_pool(tmp_path, monkeypatch):
    """'M' 'B' .. 'M' 'E' with the slots the pool gave, over the real wire; its first note, up to its release. The
    control instance is the one that lets the voice read the pool, as MULTISAMPLE's own must."""
    x = One(tmp_path, "msamp", control="~T PUSER")
    x.tell(x.control, bytes([0x11, *u14(x.voice)]))
    slots = {k + 1: x.slot(name) for k, name in enumerate(sampled_cases.SAMPLES)}
    instrument = sampled_cases.instrument
    monkeypatch.setattr(sampled_cases, "instrument", lambda row, samples, regions, at=0: instrument(
        row, [(slots[s[0]], *s[1:]) for s in samples], regions, at))
    lines, want = case("msamp", "env")
    late, got = x.play(lines, 600)
    assert late < LATE
    matches(got, want, 4, 23000)
    assert [bytes(m) for _, m in x.mod.msgs if m[0] == ord("M")][-1] == bytes([*b"MW", 2, 0, 1])   # row 2, here
    x.sound()


def test_the_boxs_audio_is_heard_through_live_in(tmp_path):
    """Two of the box's channels by route (the simulated box has four): every click in its place, at LIVE IN's level
    (0.7 of full scale)."""
    x = One(tmp_path, "livein", inputs=((0, 0), (1, 1)))
    t.param(x.w, x.voice, 0, *[v * 128 for v in (0, 64, 0, 0, 0, 0, 64, 127, 40)])
    x.w.pi.input(x.w.port, 0, 480, 0.25)
    x.w.pi.input(x.w.port, 1, 480, 0.1)                          # INPT is L: not heard
    x.w.run(200)
    left = x.heard(x.w.pi.heard_frames(x.w.port) - 9600)[1][0]
    clicks = [i for i, v in enumerate(left) if v]
    assert len(clicks) >= 18 and all(b - a == 480 for a, b in zip(clicks, clicks[1:]))
    assert all(abs(left[i] - check_refs.voice_gain(round(8192 * 0.7))) <= 1 for i in clicks)
    x.sound()


def test_granular_plays_a_live_source_from_its_wanted_ring(tmp_path):
    x = One(tmp_path, "granular", inputs=((0, 10), (1, 11)))     # its AUDIO IN ports
    lines, _ = case("granular", "live_in")
    start = x.w.pi.heard_frames(x.w.port)
    x.w.run(50)
    assert not any(x.heard(start)[1][0])
    for ch in (0, 1):
        x.w.pi.input(x.w.port, ch, 96, 0.5)
    late, got = x.play(lines, 500)
    assert late < 4800 and sum(1 for v in got[0] if v) > 200
    x.sound()
