# SPDX-License-Identifier: GPL-3.0-or-later
"""Sidecar's sample machines on the box sample pool, end to end (port plan WP5.1), under expander-runtime's C runtime and
its simulated wire: `make pooltest` in services/. Mod 3 is expander-core with BOX POOL (expander-core services/boxpool)
as its control instance, opened READ | BYTES to the box; mod 4 is Sidecar: one track's voice group, DSP SAMPLE and
SAMPLER, and LIBRARY as the control instance of a request of its own, opened for bytes so the pool can answer. The
samples are files in the card's shared folder; the mod only says which row is which file, turns knobs and trigs.

What is heard is compared with upstream 0.5.3's sample RAM renders (tests/refs, REFS), from the first frame that
sounds. SAMPLER is equal to the bit; DSP SAMPLE within one step, as its host build is outside the runtime too (its
resonator is built without AArch64's contracted multiply-adds here; `make test` shows the AArch64 build bit exact).
The runtime's figures are the real ones (96-frame output ring), its clock is simulated: no underrun here says the parts
wait for each other rightly, not that a Pi keeps up."""
import os
import shutil
import sys
from pathlib import Path

import pytest

import crt
import test_blobs_run as t
import world
from sim.box import Mod, ModReq
from world import CODEC, UNITY

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "refs"))
import check_refs  # noqa: E402

pytestmark = pytest.mark.skipif(world.Pi is not crt.CPi, reason="run with EXPANDER_RUNTIME=c")

SERVICES = Path(os.environ["SERVICES_BUILD"])
CORE = Path(os.environ["CORE_SERVICES_BUILD"])
REFS = Path(os.environ["REFS"])
NONE = CODEC.const["NONE14"]
READ, BYTES = CODEC.const["INV_READ"], CODEC.const["INV_BYTES"]
K = CODEC.kind
os.environ.setdefault("PLAT_HOST_MEMORY", "128")                  # MB, the simulated expander's: LIBRARY asks for more than a test's usual 16
LIBRARY, RECORDER = 14, 30                                        # services/common/requests.h
SMP = 10                                                         # P11
TOLERANCE = {"dsps": 1, "sampler": 0}
CASES = [(s, *c) for s in ("dsps", "sampler") for c in check_refs.SCASES]


def u14(v):
    return [v & 127, v >> 7 & 127]


def r5(b):
    return sum(x << (7 * i) for i, x in enumerate(b[:5]))


def row_name(row):                                               # 1.. as the machines count, A001.. as the pool names it
    return f"{'ABCDEFGH'[(row - 1) // 127]}{(row - 1) % 127 + 1:03}"


def say(w, library, what):
    """An edit of the project's SAMPLES list, in upstream's console words."""
    w.box.send("MSG", inst=library, stamp=NONE, data=b"PC" + f"pool=smp:{what}".encode())


LABEL = {"dsps": "DSP SAMPLE", "sampler": "SAMPLER", "juno": "JUNO", "fm": "6-OP FM"}


class Track:
    """`tracks`: the requests with a voice group of `machines`; one track is heard on both outs, of two or more the
    first two, the left side of each on one. The methods below are about the first. `library`: whether LIBRARY's request is there from the start.
    `recorder`: RECORDER too, with the first track at its input for that track's voice, at the voice gain."""

    def __init__(self, tmp_path, tracks=(0,), machines=("dsps", "sampler"), library=True, recorder=None):
        pool = (K.BLOB, "BOX POOL", (CORE / "boxpool_small.exb").read_bytes(), 1)
        user = (K.BLOB, "~T PUSER", (CORE / "t_puser.exb").read_bytes(), 1)

        def blob(label, name):
            return (K.BLOB, label, (SERVICES / f"{name}.exb").read_bytes(), 1)
        core = Mod(3, items=[pool], requests=[ModReq(0, [], control="BOX POOL")],
                   invites=lambda g: {0: [(READ | BYTES, NONE)]} if 0 in g else {})

        def routes(g):
            ends = [(tracks[0], 0), (tracks[0], 1)] if len(tracks) == 1 else [(tracks[0], 0), (tracks[1], 0)]
            out = {out: ((1, g[r].group, p), (0, out, 0), UNITY) for out, (r, p) in enumerate(ends)
                   if g.get(r) and g[r].group != NONE}
            if recorder is not None and g.get(RECORDER) and sum(g[RECORDER].counts) and 0 in out:
                out.update({10 + p: ((1, g[tracks[0]].group, p), (1, g[RECORDER].handles(0)[0], recorder + 16 * p), round(UNITY * 0.35))
                            for p in (0, 1)})
            return out
        sidecar = Mod(4, items=[blob(LABEL[m], m) for m in machines] + [blob("LIBRARY", "library")] + [blob("RECORDER", "recorder")] * (recorder is not None),
                      requests=[ModReq(r, [[LABEL[m], 1, 1] for m in machines], plays=1) for r in tracks] +
                               [ModReq(LIBRARY, [], control="LIBRARY")] * library +
                               [ModReq(RECORDER, [["RECORDER", 1, 1]])] * (recorder is not None),
                      routes=routes, invites=lambda g: {LIBRARY: [(BYTES, NONE)]} if LIBRARY in g else {})
        # a third mod's control blob that reads the pool's figures and fills it (expander-core's test user)
        other = Mod(5, items=[user], requests=[ModReq(0, [], control="~T PUSER")],
                    invites=lambda g: {0: [(BYTES, NONE)]} if 0 in g else {})
        self.dir = tmp_path / "Expander" / "shared" / "Samples"
        self.dir.mkdir(parents=True, exist_ok=True)
        mono, stereo = check_refs.fixtures()
        for n in ("mono", "mono2", "mono3"):
            shutil.copy(mono, self.dir / f"{n}.wav")
        shutil.copy(stereo, self.dir / "stereo.wav")
        self.w = t.running(core, sidecar, other, card_dir=tmp_path, services=(1, 2, 3, 4, 5, 6, 8, 10))
        self.mod, self.other = self.w.box.mods[1], self.w.box.mods[2]
        self.voices = [{m: self.mod.grants[r].handles(k)[0] for k, m in enumerate(machines)} for r in tracks]
        self.voice = self.voices[0]
        if library:
            self.rows()
        self.w.run(20)
        self.dropped = self.w.pi.inst()["dropped"]                # before: what was asked ahead of LIBRARY's grant

    def rows(self):
        self.control = self.mod.grants[LIBRARY].control
        assert self.control != NONE
        self.w.run(100)                                           # its lists are read, a record a step
        self.row(1, "/shared/Samples/mono.wav")
        self.row(2, "/shared/Samples/stereo.wav")

    def grant_library(self):
        self.mod.requests.append(ModReq(LIBRARY, [], control="LIBRARY"))
        self.w.box.ask(self.mod, self.mod.requests[-1])
        self.w.run(200)                                           # (it looks for a 0.5.3 project's lists first)
        self.rows()

    def release(self, req):
        self.mod.release(req)
        self.mod.requests = [r for r in self.mod.requests if r.req != req]

    def row(self, row, path):
        """The row's file, "" none; the test does not ask first when the row is in use."""
        say(self.w, self.control, f"replace:{row_name(row)}:{path}:force" if path else f"unload:{row_name(row)}:force")

    def select(self, service):
        self.w.box.send("SELECT", inst=self.voice[service], stamp=NONE)

    def knobs(self, service, p, pre=False):
        t.param(self.w, self.voice[service], 0, *[check_refs.value14(x) for x in p])
        t.param(self.w, self.voice[service], 16, 16383 if pre else 0)

    def mark(self):
        return self.w.pi.heard_frames(self.w.port)

    def trig(self, service, note=60, **locks):
        t.trig(self.w, self.voice[service], note=note, **locks)

    def heard(self, start, track=None):
        """(frames of silence first, then L and R as reference steps: after upstream's voice gain)"""
        outs = self.w.pi.heard(self.w.port, start)[:2]
        outs = outs if track is None else [outs[track]]
        lr = [[check_refs.voice_gain(round(v * 32768)) for v in x] for x in outs]
        first = next((i for i, f in enumerate(zip(*lr)) if any(f)), len(lr[0]))
        return first, [x[first:] for x in lr]

    def pool(self, *msg):
        before = len(self.other.msgs)
        self.w.box.send("MSG", inst=self.other.grants[0].control, stamp=NONE, data=bytes([0x10, *msg]))
        self.w.run(50)
        return [bytes(m) for _, m in self.other.msgs[before:]]

    def stats(self):
        m = next(m for m in self.pool(6) if m[0] == 0x46)
        names = ["budget_kb", "used_kb", "entries", "ready", "loads", "fails", "evictions", "grows", "shared_hits"]
        return {n: r5(m[1 + 5 * i:]) for i, n in enumerate(names)}

    def fill(self, name, frames=None):
        """The other mod wants a file of its own in the pool, so that something must go."""
        self.pool(1, *u14(1), 0, *[0] * 5, *[0] * 5, *f"/shared/Samples/{name}".encode())
        self.w.run(400)

    def sound(self):
        n = self.w.pi.inst()
        assert t.clean(self.w.pi.stat(self.w.port)) and n["dropped"] == self.dropped, (self.w.pi.stat(self.w.port), n)


def reference(service, name):
    data, ch = check_refs.read_wav(REFS / "machines" / f"{service}_ram_{name}.wav")
    lr = [data[0::ch], data[ch - 1::ch]]
    first = next(i for i, f in enumerate(zip(*lr)) if any(f))
    return [x[first:] for x in lr]


def matches(got, want, step, n=None):
    for g, w in zip(got, want):
        w = w[:n]
        assert len(g) >= len(w)
        far = [(i, a, b) for i, (a, b) in enumerate(zip(g, w)) if abs(a - b) > step]
        assert not far, (len(far), far[:3])


@pytest.mark.parametrize("service,name,note,pre,p", CASES, ids=[f"{c[0]}-{c[1]}" for c in CASES])
def test_the_first_trig_of_a_selected_sample_is_upstreams_ram_render(tmp_path, service, name, note, pre, p):
    x = Track(tmp_path)
    x.select(service)
    x.knobs(service, p, pre)
    x.w.run(300)                                                 # selected: loaded, pinned, the voice told
    start = x.mark()
    x.trig(service, note)
    x.w.run(560)
    late, got = x.heard(start)
    assert late < 14 * 4 + 12 + 96                               # the next block and the ring: it waited for nothing
    matches(got, reference(service, name), TOLERANCE[service])
    x.sound()


def dry(name):
    return next(c for c in check_refs.SCASES if c[0] == name)


@pytest.mark.parametrize("service", ["dsps", "sampler"])
def test_a_trig_before_its_sample_is_in_waits_and_plays_it_whole(tmp_path, service):
    """The knobs and the trig in one go, nothing loaded: the note is late, not lost, and the same from its start."""
    _, note, pre, p = dry("st_pre_mix0")
    x = Track(tmp_path)
    x.select(service)
    assert x.stats()["loads"] == 0                               # nothing loads up front
    start = x.mark()
    x.knobs(service, p, pre)
    x.trig(service, note)
    x.w.run(900)
    late, got = x.heard(start)
    assert 14 * 4 + 12 + 96 < late < 48000                       # it did wait: the 188 KB came in pieces
    matches(got, reference(service, "st_pre_mix0"), TOLERANCE[service])
    assert x.stats()["loads"] == 1
    x.sound()


def test_a_machine_that_rested_in_its_group_plays_on_time(tmp_path):
    """The track changes machine and back: the one that was not called meanwhile is not late by that time."""
    _, note, pre, p = dry("one_mix0")
    x = Track(tmp_path)
    for service in ("sampler", "dsps"):
        x.select(service)
        x.knobs(service, p, pre)
        x.w.run(300)
        x.trig(service, note)
        x.w.run(1300)                                             # the note ends: a rest does not cut one (README)
    for service in ("sampler", "dsps"):
        x.select(service)
        x.w.run(100)
        start = x.mark()
        x.trig(service, note)
        x.w.run(560)
        late, got = x.heard(start)
        assert late < 14 * 4 + 12 + 96
        matches(got, reference(service, "one_mix0"), TOLERANCE[service])
        x.w.run(800)
    x.sound()


def test_a_locked_sample_loads_on_its_first_step_and_plays_at_once_after(tmp_path):
    """SMP as a trig's own value, which the runtime does not hold: only the voice hears of it."""
    _, note, pre, p = dry("one_mix0")
    x = Track(tmp_path)
    x.select("sampler")
    x.knobs("sampler", p, pre)
    x.w.run(300)
    lock = {f"p{SMP}": check_refs.value14(2)}
    x.trig("sampler", note, **lock)
    x.w.run(700)
    assert x.stats()["loads"] == 2
    x.trig("sampler", note, **{f"p{SMP}": check_refs.value14(1)})
    x.w.run(1200)
    for smp, name in ((2, None), (1, "one_mix0")):
        start = x.mark()
        x.trig("sampler", note, **{f"p{SMP}": check_refs.value14(smp)})
        x.w.run(1300)
        late, got = x.heard(start)
        assert late < 14 * 4 + 12 + 96
        if name:
            matches(got, reference("sampler", name), 0)
    assert x.stats()["loads"] == 2
    x.sound()


def test_a_note_plays_on_bit_exact_while_another_sample_loads(tmp_path):
    _, note, pre, p = dry("one_mix0")
    x = Track(tmp_path)
    x.select("sampler")
    x.knobs("sampler", p, pre)
    x.w.run(300)
    start = x.mark()
    x.trig("sampler", note)
    x.w.run(50)
    t.param(x.w, x.voice["sampler"], SMP, check_refs.value14(2))  # the knob turned mid-note
    x.w.run(510)
    matches(x.heard(start)[1], reference("sampler", "one_mix0"), 0)
    assert x.stats()["loads"] == 2
    x.sound()


def test_the_selected_sample_stays_in_a_full_pool_and_one_left_behind_goes(tmp_path):
    _, note, pre, p = dry("st_pre_mix0")
    x = Track(tmp_path)                                           # 1 MB of pool
    big = check_refs.fixtures()[1].read_bytes()
    x.select("sampler")
    x.knobs("sampler", p, pre)
    x.w.run(400)
    for n in range(7):                                            # 188 KB each: more than fit
        (x.dir / f"fill{n}.wav").write_bytes(big)
        x.fill(f"fill{n}.wav")
    st = x.stats()
    assert st["evictions"] >= 2 and st["loads"] == 8
    start = x.mark()
    x.trig("sampler", note)
    x.w.run(560)
    late, got = x.heard(start)
    assert late < 14 * 4 + 12 + 96
    matches(got, reference("sampler", "st_pre_mix0"), 0)
    # the voice plays another row and has it selected: the first is let go and evicted in turn
    t.param(x.w, x.voice["sampler"], SMP, check_refs.value14(1))
    x.w.run(400)
    x.trig("sampler", note)
    x.w.run(400)
    for n in range(7):
        x.fill(f"fill{n}.wav")
    loads = x.stats()["loads"]
    x.w.run(1500)
    t.param(x.w, x.voice["sampler"], SMP, check_refs.value14(2))
    start = x.mark()
    x.trig("sampler", note)                                       # gone: asked for again, late, and right
    x.w.run(1000)
    late, got = x.heard(start)
    assert late > 14 * 4 + 12 + 96
    matches(got, reference("sampler", "st_pre_mix0"), 0)
    assert x.stats()["loads"] == loads + 1
    x.sound()


def test_a_row_given_another_file_and_an_emptied_one(tmp_path):
    _, note, pre, p = dry("one_mix0")
    x = Track(tmp_path)
    x.select("sampler")
    x.knobs("sampler", [*p[:SMP], 2, *p[SMP + 1:]], pre)
    x.w.run(300)
    x.row(2, "/shared/Samples/mono2.wav")                         # the selected row: loaded at once
    x.w.run(300)
    start = x.mark()
    x.trig("sampler", note)
    x.w.run(560)
    late, got = x.heard(start)
    assert late < 14 * 4 + 12 + 96
    matches(got, reference("sampler", "one_mix0"), 0)
    x.row(2, "")
    x.w.run(1000)
    start = x.mark()
    x.trig("sampler", note)
    x.w.run(1300)
    assert not any(any(c) for c in x.heard(start)[1])
    x.sound()


def test_a_missing_file_leaves_the_voice_silent(tmp_path):
    _, note, pre, p = dry("one_mix0")
    x = Track(tmp_path)
    x.row(3, "/shared/Samples/none.wav")
    x.select("dsps")
    x.knobs("dsps", [*p[:SMP], 3, *p[SMP + 1:]], pre)
    start = x.mark()
    x.trig("dsps", note)
    x.w.run(1300)
    assert not any(any(c) for c in x.heard(start)[1])
    assert x.stats()["fails"] == 1
    x.sound()
