# SPDX-License-Identifier: GPL-3.0-or-later
"""The MODULATION service on the expander runtime itself (its C runtime on the host, over its simulated wire): what a voice
hears. The voice is the runtime's own test blob t_heed, which says what its last trig started on, from the trig's first
frame. Run by `make test-modulation` in ../../services, with an expander-runtime checkout's tests/ on the path."""
import os
import struct
import subprocess
from pathlib import Path

import crt
from exbfile import HEADER, F
from test_blobs_run import NAME, NONE, item, param, running, trig
from world import CODEC, UNITY, Mod, ModReq

ONE = 16384
BLOB = Path(os.environ["MODULATION_EXB"])
SQR, SLOW, TRIG = 4, 0, 1                                  # 0.02 Hz: the first half of its cycle, 25 s, is up
SD = 1                                            # the Rytm track the voice is; upstream's voice 3 (index 2)


def tid(kind, index, par):
    return kind << 11 | index << 5 | par


P1 = tid(1, 2, 0)


def le(x):
    return x & 255, x >> 8


class World:
    def __init__(self, at=SD, **kw):                       # at: the request the voice is of
        def routes(grants):
            g = grants.get(at)
            return {c: ((1, g.handles(0)[0], c), (0, c, 0), UNITY) for c in range(2)} if g else {}
        mod = Mod(3, items=[item("t_heed"), (CODEC.kind.BLOB, "MODULATION", BLOB.read_bytes(), 1)],
                  requests=[ModReq(at, [[NAME["t_heed"], 1, 1]]), ModReq(13, [], control="MODULATION")], routes=routes)
        self.w = running(mod, services=(1, 2, 4, 6, 8, 10), **kw)
        self.mod = self.w.box.mods[0]
        self.v = self.mod.grants[at].handles(0)[0]
        self.m = self.mod.grants[13].control
        assert self.m != NONE

    def say(self, *data):
        self.w.box.send("MSG", inst=self.m, stamp=NONE, data=bytes(data))
        self.w.run(50)

    def lfo(self, depth, to=P1):
        self.say(ord("L"), ord("S"), 0, 0, SQR)
        self.say(ord("L"), ord("S"), 0, 1, SLOW)
        for sync in (1, 0):                                # it has run since the service started: this begins its cycle here
            self.say(ord("L"), ord("S"), 0, 2, sync)
        self.say(ord("L"), ord("S"), 0, 4, depth & 255)
        self.say(ord("L"), ord("T"), 0, *le(to))

    def heard(self, ms=60):
        """From here on, as it changes: [what the last trig started on, its value before modulation, what plays now]."""
        start = self.w.pi.heard_frames(self.w.port)
        self.w.run(ms)
        a, b = self.w.pi.heard(self.w.port, start)
        out = []
        for ch, odd in ((a, 0), (b, 0), (a, 1)):
            seen = []
            for x in ch[(start + odd + 1) & 1::2]:
                if not seen or seen[-1] != round(x * ONE):
                    seen.append(round(x * ONE))
            out.append(seen)
        return out


def test_a_note_starts_on_the_lfo_s_value():
    s = World()
    param(s.w, s.v, 0, 6400)
    s.lfo(32)
    trig(s.w, s.v)
    assert s.heard() == [[0, 6400 + 4096], [0, 6400], [0, 6400 + 4096]]    # from its first frame, never the bare value


def test_a_track_s_lev_is_moved_on_its_track_out():
    s = World(at=18 + SD)                                                  # (its first parameter is LEV's)
    param(s.w, s.v, 0, 6400)
    s.lfo(32, tid(7, 2, 0))
    trig(s.w, s.v)
    assert s.heard()[:2] == [[0, 6400 + 4096], [0, 6400]]
    s.say(ord("L"), ord("S"), 0, 4, 0)
    assert s.heard()[2] == [6400]


def test_the_effects_targets_are_the_parameters_of_their_names():
    """what check.py takes the effects' parameters to be, by the names in the services themselves"""
    def names(service):
        b = (BLOB.parent / f"{service}.exb").read_bytes()
        h = struct.unpack_from(HEADER, b)
        return [b[at:at + 16].split(b"\0")[0].decode() for at in range(h[F["param_off"]], h[F["param_off"]] + 28 * h[F["param_count"]], 28)]
    table = {**{r: names("sendfx") for r in (16, 17)}, **{r: names("insert") for r in range(34, 46)}, 46: names("insertbus"), 47: names("master"),
             **{r: names("trackout") for r in range(18, 30)}, 99: [None, None] + [f"FX{k} T{t}" for t in range(1, 13) for k in (1, 2)]}   # (BOX RETURN's, expander-core)
    assert names("sendfxins") == names("sendfx") and names("insertamp") == names("insert") and names("masteramp") == names("masterfx") == names("master")
    voice = (0, 2, 7, 7, 1, 3, 5, 5, 4, 4, 6, 6)
    knobs = [f"{s} P{k}" for s in "AB" for k in range(1, 5)] + ["HPF", "LPF", "LOW", "HIGH"] + [f"SC S{k}" for k in range(1, 7)]
    want = {(2, i, k, 16 + i, f"P{k + 2}") for i in (0, 1) for k in range(4)}
    want |= {(4, voice[t], p, 34 + t, x) for t in range(12) for p, x in enumerate(knobs)} | {(4, 10, p, 46, x) for p, x in enumerate(knobs)}
    want |= {(4, 8 + i, p, 16 + i, x) for i in (0, 1) for p, x in enumerate(knobs) if p not in (8, 9)}      # (HPF BY and LPF BY)
    want |= {(4, 11 + c, 4 * s + k, 47, f"{2 * c + s + 1} P{k + 1}") for c in (0, 1) for s in (0, 1) for k in range(4)}
    want |= {(4, 12, 8 + k, 47, x) for k, x in enumerate(knobs[8:12])} | {(4, 11 + c, 12 + k, 47, f"K{c + 1} S{k + 1}") for c in (0, 1) for k in range(6)}
    want |= {(6, 0, 0, 47, "LEV")} | {(6, 0, 1 + s, 47, f"{s + 1} MIX") for s in range(4)}
    want |= {(6, 0, 5 + 2 * b + s, 16 + b if b < 2 else 46, "AB"[s] + " MIX") for b in range(3) for s in (0, 1)}
    want |= {(3, t, k, 99, f"FX{k + 1} T{t + 1}") for t in range(12) for k in (0, 1)}
    want |= {(5, voice[t], b, 18 + t, f"BUS {b + 1}") for t in range(12) for b in range(3)}
    said = subprocess.run([BLOB.parent / "run_modulation", "map"], capture_output=True, text=True, check=True).stdout
    rows = [tuple(map(int, x.split())) for x in said.splitlines()]
    assert {(*r[:4], table[r[3]][r[4]]) for r in rows} == want and len(rows) == len(want)
    assert names("sendfx")[6:8] + names("sendfx")[31:] == ["BASE", "WIDTH", "HPF BY", "LPF BY"]


def test_a_send_fx_is_moved_and_a_note_of_the_rytm_starts_its_lfo_again():
    s = World(at=31)                                                       # FX1's plugin: its first parameter is P2, x 128
    param(s.w, s.v, 0, 6400)
    asked = lambda: [bytes(m) for _, m in s.mod.msgs if m[0] == ord("N")]   # noqa: E731
    s.lfo(32, tid(2, 0, 0))
    s.say(ord("L"), ord("S"), 0, 1, 48)
    trig(s.w, s.v)
    assert s.heard()[2][-1] == 6400 + 4096 and not asked()
    s.say(ord("L"), ord("S"), 0, 3, TRIG)
    assert [m[:2] for m in asked()] == [b"N\x01"]                          # the box is to send its trigs
    for _ in range(200):
        now = s.heard(10)[2]
        if now == [6400 + 4096, 6400 - 4096]:
            break
    assert now == [6400 + 4096, 6400 - 4096]
    s.say(ord("N"), 0, 100)
    assert s.heard()[2] == [6400 + 4096]
    s.say(ord("L"), ord("T"), 0, 0, 0)
    assert s.heard()[2] == [6400] and [m[:2] for m in asked()] == [b"N\x01", b"N\x00"]


def test_an_lfo_set_to_trig_starts_again_with_the_note():
    for retrig in (TRIG, 0):
        s = World()
        param(s.w, s.v, 0, 6400)
        s.lfo(32)
        s.say(ord("L"), ord("S"), 0, 1, 48)                                # a cycle of a second or so
        s.say(ord("L"), ord("S"), 0, 3, retrig)
        trig(s.w, s.v)
        for _ in range(200):                                               # to where it has just gone down
            now = s.heard(10)[2]
            if now == [6400 + 4096, 6400 - 4096]:
                break
        assert now == [6400 + 4096, 6400 - 4096]
        trig(s.w, s.v)
        assert s.heard()[2] == ([6400 - 4096, 6400 + 4096] if retrig else [6400 - 4096])


def test_a_step_lock_is_kept_under_the_lfo():
    s = World()
    param(s.w, s.v, 0, 6400)
    s.lfo(32)
    trig(s.w, s.v, p0=1000)
    assert s.heard()[:2] == [[0, 1000 + 4096], [0, 1000]]
    s.say(ord("L"), ord("S"), 0, 4, 16)                                    # the LFO goes on over the lock
    assert s.heard()[2] == [1000 + 2048]
    trig(s.w, s.v, p0=6400)                                                # the next step has none
    assert s.heard()[0][-1] == 6400 + 2048
    s.say(ord("L"), ord("T"), 0, 0, 0)
    assert s.heard()[2] == [6400]


def test_morph_goes_from_the_scene_to_a_note_s_own_value():
    s = World()
    s.say(ord("M"), ord("L"), 0, *le(P1), *le(8000))
    s.say(ord("M"), ord("A"), 0, 255)
    trig(s.w, s.v, p0=2000)
    assert s.heard()[0][-1] == 8000                                        # the fader at A
    s.say(ord("M"), ord("F"), *le(16383), 1)
    trig(s.w, s.v, p0=3000)
    assert s.heard()[0][-1] == 3000                                        # at the other end nothing is locked: the note's
    s.say(ord("M"), ord("F"), *le(8192), 1)
    trig(s.w, s.v, p0=2000)
    assert abs(s.heard()[0][-1] - 5000) <= 1                               # half way


def test_a_kit_s_lfos_come_back_with_it(tmp_path):
    s = World(card_dir=tmp_path)

    def kit(k):
        s.w.box.send("LIVE", kit=k, pattern=0, sounds=12, sound=list(range(12)))
        s.w.run(100)
    kit(3)
    param(s.w, s.v, 0, 6400)
    s.lfo(32)
    kit(4)
    trig(s.w, s.v)
    assert s.heard()[0][-1] == 6400
    kit(3)
    trig(s.w, s.v)
    assert s.heard()[0][-1] == 6400 + 4096
    assert crt.lib().rt_test_unresolved() == 0


def test_a_learned_controller_moves_a_parameter():
    s = World()
    s.w.box.send("NOTE_ROUTE", seq=s.w.box.seq(), owner=3, route=1, src=0x7D, chan=0x7F, inst=s.m)   # the client mod's two
    s.w.box.send("NOTE_ROUTE", seq=s.w.box.seq(), owner=3, route=2, src=0x7E, chan=0x7F, inst=s.m)
    param(s.w, s.v, 0, 6400)
    s.say(0x60, 1, *b"learn=V3:P1:-20")
    s.w.pi.midi(0x7D, 0xB3, 7, 0, box=0)                                   # the Rytm's own
    s.w.run(50)
    trig(s.w, s.v)
    assert s.heard()[0][-1] == 6400 + 20 * 128                             # from the note's first frame
    s.say(0x60, 1, *b"learn=V3:P1:10")
    s.w.pi.midi_plug(2, "FADERS")
    s.w.pi.midi(2, 0xB0, 1, 127, box=0)                                    # a USB-A device's, on top of it
    s.w.run(50)
    trig(s.w, s.v)
    assert s.heard()[0][-1] == 6400 + 30 * 128
    s.say(0x60, 1, *b"learn")
    said = [bytes(m[2:]).decode() for _, m in s.mod.msgs if m[0] == 0x60]
    assert said[-1] == "learn: 2 routes: 1: port 0 ch 4 CC 7 -> V3:P1 -20, 2: port 3 ch 1 CC 1 -> V3:P1 +10"


def test_the_rytm_s_all_sound_off_ends_a_send_fx_s_tail():
    """STOP pressed again sends CC 120 on channels 1 to 13. A long COMB rings on after its note until then."""
    def routes(g):
        if not (g.get(0) and g.get(16)):
            return {}
        return {0: ((1, g[0].handles(0)[0], 0), (1, g[16].handles(0)[0], 0), UNITY), 1: ((1, g[16].handles(0)[0], 0), (0, 0, 0), UNITY)}
    fx = (BLOB.parent / "sendfx.exb").read_bytes()
    mod = Mod(3, items=[item("sine"), (CODEC.kind.BLOB, "SEND FX", fx, 1), (CODEC.kind.BLOB, "MODULATION", BLOB.read_bytes(), 1)],
              requests=[ModReq(0, [[NAME["sine"], 1, 1]]), ModReq(16, [["SEND FX", 1, 1]]), ModReq(13, [], control="MODULATION")], routes=routes)
    w = running(mod, services=(1, 2, 4, 6, 8, 10))
    grants = w.box.mods[0].grants
    w.box.send("NOTE_ROUTE", seq=w.box.seq(), owner=3, route=1, src=0x7D, chan=0x7F, inst=grants[13].control)
    w.box.send("NOTE_ROUTE", seq=w.box.seq(), owner=3, route=2, src=0x7E, chan=0x7F, inst=grants[13].control)
    w.pi.midi_plug(2, "KEYS")
    param(w, grants[16].handles(0)[0], 0, 2, 0, 40, 127, 0, 64)            # COMB on PRE, its decay the longest
    w.run(200)

    def loud(ms=40):
        at = w.pi.heard_frames(w.port)
        w.run(ms)
        return max(map(abs, w.pi.heard(w.port, at)[0]))

    def ring():
        param(w, grants[0].handles(0)[0], 1, 0)                            # a 10 ms note
        trig(w, grants[0].handles(0)[0], 48)
        w.run(200)
        return loud()
    before = ring()
    assert before > 1e-3
    w.pi.midi(0x7D, 0xB0, 123, 0, box=0)                                   # All Notes Off, and a keyboard's own All Sound Off: nothing
    w.pi.midi(2, 0xB0, 120, 0, box=0)
    w.run(30)
    assert loud() > before / 4
    for ch in range(13):
        w.pi.midi(0x7D, 0xB0 | ch, 120, 0, box=0)
    w.run(30)
    assert loud() < 1e-6
    assert ring() > before / 2                                             # and it plays again


def test_the_xy_pad_moves_a_parameter_and_lets_it_go():
    s = World()
    param(s.w, s.v, 0, 6400)
    s.say(0x60, 1, *b"xy=set:x:1:V3:P1:50")
    s.say(0x60, 1, *b"xy=pos:8192:0")
    trig(s.w, s.v)
    assert abs(s.heard()[0][-1] - (6400 + 4096)) <= 1
    s.say(0x60, 1, *b"xy=up")
    assert s.heard()[2] == [6400]
