# SPDX-License-Identifier: GPL-3.0-or-later
"""AMP's captures (services/modulation/captures.h): from files on the card to the sound of the INSERT AMP and MASTER AMP
services on the expander runtime's C build. The captures are made up here, small random weights as upstream's own tests have
them (core/tests/test_amp.cpp). Run by `make test-modulation`."""
import ctypes
import json
import math
import os
import random
import struct
import subprocess
import zlib
from pathlib import Path

import pytest
from test_blobs_run import NAME, NONE, item, running, trig
from world import CODEC, UNITY, Mod, ModReq

from nam_files import WEIGHTS, model, namb, slim, weights

BUILT = Path(os.environ["MODULATION_EXB"]).parent
HERE = Path(__file__).resolve().parent
SD, VOICE, MASTER = 1, 2, 11                                       # the Rytm track of the INSERT, its chain, the master's first
AMP, TONE, P1, PAIR = 9, 3, 1, 4
OK, FORMAT, TRUNCATED, CRC, NOTLITE, RATE, NOTFINITE = range(7)


# ---- the files

@pytest.fixture(scope="module")
def reader(tmp_path_factory):
    d = tmp_path_factory.mktemp("nam")
    (d / "x.cpp").write_text('#include "nam_file.h"\nstatic nam_file::Json j;\nextern "C" int namb(const uint8_t* d, uint32_t n, float* w) { return nam_file::namb(d, n, w); }\n'
                             'extern "C" int nam(const char* d, uint32_t n, uint32_t piece, float* w) {\n  j.begin(w);\n'
                             '  for (uint32_t i = 0; i < n && j.more(d + i, n - i < piece ? n - i : piece); i += piece) {}\n  return j.end();\n}\n')
    (d / "core_port.h").write_text("#pragma once\n#include <stdio.h>\n#define sniprintf snprintf\n")
    s = HERE.parents[1]
    lib = d / "x.so"
    subprocess.run(["g++", "-std=c++17", "-O2", "-shared", "-fPIC", f"-I{d}", f"-I{s}/services/modulation", str(d / "x.cpp"), str(s / "services/modulation/nam_file.cpp"),
                    "-x", "c", str(s / "upstream/third_party/nam/embedded/namb/namb_reader.c"), "-o", str(lib)], check=True)
    c = ctypes.CDLL(str(lib))

    def read(data, piece=0):
        w = (ctypes.c_float * WEIGHTS)()
        if piece:
            return c.nam(data, len(data), piece, w), list(w)
        room = (ctypes.c_uint64 * (len(data) // 8 + 1))()
        ctypes.memmove(room, data, len(data))
        return c.namb(room, len(data), w), list(w)
    return read


def test_a_namb_is_read_bit_for_bit_and_a_damaged_one_refused(reader):
    w = weights(1)
    good = namb(w)
    assert reader(good) == (OK, w)
    for cut in range(0, len(good), 97):
        assert reader(good[:cut])[0] != OK
    flipped = bytearray(good)
    flipped[3000] ^= 4
    assert reader(bytes(flipped))[0] == CRC
    assert reader(b"NAMB garbage " * 20)[0] == FORMAT
    assert reader(namb(weights(1, 12146), channels=8))[0] == NOTLITE
    assert reader(namb(w, rate=44100.0))[0] == RATE
    assert reader(namb(w[:7] + [math.nan] + w[8:]))[0] == NOTFINITE


def test_a_nam_is_read_bit_for_bit_in_pieces_of_any_size(reader):
    w = weights(2)
    lite, full = model(w), model(weights(3, 12146), channels=8)
    for text in (json.dumps(lite), json.dumps(lite, indent=2), json.dumps(slim(lite, full)), json.dumps(slim(full, lite))):
        for piece in (1, 7, 2048, 10 ** 6):
            assert reader(text.encode(), piece) == (OK, w)


def test_a_nam_that_is_no_a2_lite_says_what_it_is(reader):
    w = weights(4)

    def why(x, piece=2048):
        return reader(x if isinstance(x, bytes) else json.dumps(x).encode(), piece)[0]
    assert why(model(w, arch="LSTM")) == why(model(w, channels=8)) == why(model(w[:-1])) == why(model(w, condition_dsp={"a": 1})) == NOTLITE
    assert why(slim(model(weights(3, 12146), channels=8))) == NOTLITE
    assert why(model(w, rate=44100)) == RATE and why(model(w[:9] + [math.nan] + w[10:])) == NOTFINITE
    text = json.dumps(model(w)).encode()
    assert why(text[:-200]) == TRUNCATED and why(b"[1, 2]") == why(b'{"a": 1}') == why(text + b"{}") == why(b"hello") == FORMAT


# ---- the sound

class World:
    """Notes of a sine through track SD's INSERT AMP, or the master's POST pair, to the box; or one with no AMP in its place."""
    def __init__(self, card, files=(), at=34 + SD, name="insertamp", label="INSERT AMP"):
        for n, b in files:
            self.put(card, n, b)
        self.at, self.card = at, card

        def routes(g):
            if not (g.get(0) and g.get(at) and sum(g[at].counts)):
                return {}
            v, x = g[0].handles(0)[0], g[at].handles(0)[0]
            return {**{p: ((1, v, 0), (1, x, p), UNITY) for p in (0, 1)}, **{2 + p: ((1, x, p), (0, p, 0), UNITY) for p in (0, 1)}}

        def blob(n, path):
            return CODEC.kind.BLOB, n, (BUILT / path).read_bytes(), 1
        mod = Mod(3, items=[item("sine"), blob("MODULATION", "modulation.exb"), blob(label, f"{name}.exb")],
                  requests=[ModReq(0, [[NAME["sine"], 1, 1]]), ModReq(13, [], control="MODULATION"), ModReq(at, [[label, 1, 1]])], routes=routes)
        self.w = running(mod, services=(1, 2, 4, 6, 8, 10), card_dir=card)
        self.mod = self.w.box.mods[0]
        self.m, self.x = self.mod.grants[13].control, self.mod.grants[at].handles(0)[0]
        assert self.m != NONE and self.x != NONE
        self.sine = self.mod.grants[0].handles(0)[0]

    @staticmethod
    def put(card, n, b):
        f = Path(card) / "Expander/shared/NAM" / n
        f.parent.mkdir(parents=True, exist_ok=True)
        f.write_bytes(b if isinstance(b, bytes) else json.dumps(b).encode())

    def msg(self, inst, data):
        self.w.box.send("MSG", inst=inst, stamp=NONE, data=bytes(data))

    def set(self, *knobs, ms=900):
        self.msg(self.m, b"IS" + bytes(x for k in knobs for x in k))
        self.w.run(ms)

    def level(self):
        """how loud a note is from its start until it is over, a side each"""
        start = self.w.pi.heard_frames(self.w.port)
        trig(self.w, self.sine)
        self.w.run(400)
        return [math.sqrt(sum(v * v for v in x)) for x in self.w.pi.heard(self.w.port, start)[:2]]

    def kit(self, k):
        self.w.box.send("LIVE", kit=k, pattern=0, sounds=12, sound=list(range(12)))
        self.w.run(1200)


def by_hand(card, w, slot=0):
    """the level with a capture's weights sent to the service from here"""
    s = World(card)
    s.set((VOICE, 6 * slot, AMP))
    for at in range(0, WEIGHTS, 100):
        s.msg(s.x, struct.pack(f"<BBH{len(w[at:at + 100])}f", 2, 0, at, *w[at:at + 100]))
    s.msg(s.x, [3, slot])
    s.w.run(600)
    return s.level()


def near(a, b):
    return all(abs(x - y) <= 1e-3 * abs(y) for x, y in zip(a, b))


def test_the_knob_picks_the_file_by_name_and_it_is_that_capture_that_plays(tmp_path):
    a, b = weights(1), weights(2)
    files = [("Plexi Crunch.nam", model(b)), ("a clean.namb", namb(a)), (".hidden.namb", namb(b)), ("notes.txt", b"x")]
    want = by_hand(tmp_path / "a", a), by_hand(tmp_path / "b", b), by_hand(tmp_path / "c", a, slot=1)   # (one world at a time)
    s = World(tmp_path / "x", files)
    dry = s.level()
    s.set((VOICE, 0, AMP))
    first = s.level()
    s.set((VOICE, P1, 64))
    second = s.level()
    assert near(first, want[0]) and near(second, want[1])
    assert not near(first, second) and not near(first, dry) and first[0] == first[1]
    s.set((VOICE, 0, 0))
    assert near(s.level(), dry)
    s.set((VOICE, 6, AMP))                                          # slot B now
    assert near(s.level(), want[2])


def test_a_knob_run_over_many_files_ends_on_the_last_one(tmp_path):
    s = World(tmp_path / "x", [(f"{k:02}.namb", namb(weights(k))) for k in range(20)])
    s.set((VOICE, 0, AMP), ms=0)
    for v in range(0, 128, 9):
        s.set((VOICE, P1, v), ms=20)
    s.set((VOICE, P1, 127))
    assert near(s.level(), by_hand(tmp_path / "a", weights(19)))


def test_a_broken_file_is_dry_and_the_next_one_plays(tmp_path):
    s = World(tmp_path / "x", [("a.nam", b"{" * 200), ("b.namb", namb(weights(5)))])
    s.set((VOICE, 0, AMP), (VOICE, TONE, 64))
    dry = s.level()
    s.set((VOICE, 0, 0))
    plain = s.level()
    assert abs(dry[0] - plain[0]) < 0.05 * plain[0]                 # (LEV is there; the capture is not)
    s.set((VOICE, 0, AMP), (VOICE, P1, 127))
    assert near(s.level(), by_hand(tmp_path / "a", weights(5)))


def test_a_kit_keeps_its_capture_by_name(tmp_path):
    card = tmp_path / "x"
    s = World(card, [("m.namb", namb(weights(6))), ("n.namb", namb(weights(7)))])
    s.kit(3)
    s.set((VOICE, 0, AMP), (VOICE, P1, 127))
    want = s.level()
    s.kit(4)
    assert not near(s.level(), want)
    for k in range(3):
        World.put(card, f"z{k}.namb", namb(weights(20 + k)))        # MODL at 127 would be the last of these
    s.kit(3)
    assert near(s.level(), want)


def test_an_lfo_on_modl_changes_the_capture(tmp_path):
    want = by_hand(tmp_path / "a", weights(2))
    s = World(tmp_path / "x", [("a.namb", namb(weights(1))), ("b.namb", namb(weights(2)))])
    s.set((VOICE, 0, AMP), (VOICE, P1, 30))
    modl = 4 << 11 | VOICE << 5
    for m in ([ord("L"), ord("S"), 0, 0, 4], [ord("L"), ord("S"), 0, 1, 0], [ord("L"), ord("S"), 0, 2, 1], [ord("L"), ord("S"), 0, 2, 0],
              [ord("L"), ord("S"), 0, 4, 63], [ord("L"), ord("T"), 0, modl & 255, modl >> 8]):
        s.msg(s.m, m)
    s.w.run(900)
    assert near(s.level(), want)                                    # a slow square, begun by turning SYNC on and off: its upper half, 25 s long


def test_the_master_plays_a_pair_and_refuses_a_third(tmp_path):
    s = World(tmp_path / "x", [("a.namb", namb(weights(1)))], at=47, name="masteramp", label="MASTER AMP")
    s.set((13, 0, 0), (MASTER, 0, AMP))
    one = s.level()
    s.set((13, PAIR, 1))
    assert near(s.level(), one)                                     # both sides have the same here
    s.set((MASTER, 6, AMP))                                         # two play already: this one is dry
    assert abs(s.level()[0] - one[0]) < 0.05 * one[0]
    s.set((13, PAIR, 0), ms=1500)
    s.set((MASTER, 6, 0)), s.set((MASTER, 6, AMP))
    assert not abs(s.level()[0] - one[0]) < 0.05 * one[0]


def test_an_insert_without_amp_stays_dry(tmp_path):
    s = World(tmp_path / "x", [("a.namb", namb(weights(1)))], name="insert", label="INSERT")
    dry = s.level()
    s.set((VOICE, 0, AMP))
    assert near(s.level(), dry)
