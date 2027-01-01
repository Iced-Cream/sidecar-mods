# SPDX-License-Identifier: GPL-3.0-or-later
"""The Sidecar client mod (box/sidecar.c) over expander-core's Rytm layer and stand-in core, against
expander-runtime's model runtime: its machines on the registry, a track's voice group from its own render service,
the TRK route, the TRIG and PARAM reports with upstream's P1..P8, flashed and on the +Drive."""
import ctypes
import hashlib
import io
import json
import os
import shutil
import sys
import zipfile
from pathlib import Path

import pytest

HERE = Path(__file__).resolve().parent
RUNTIME = Path(os.environ["XL_RUNTIME"])
CORE = Path(os.environ["EXPANDER_CORE"])
sys.path.insert(0, str(RUNTIME))

from sim.blob import make_blob, make_profile  # noqa: E402
from sim.codec import Codec  # noqa: E402
from sim.link import Link, Sim  # noqa: E402
from sim.pi import Pi  # noqa: E402

Pi._on_transport = Pi._on_clock = Pi._on_param = Pi._on_msg = Pi._on_trig = lambda self, port, s, m: None
Pi._on_rec_get = Pi._on_rec_put = lambda self, port, s, m: None

CODEC = Codec()
NONE14 = 0x3FFF
RS_UP, REQ_GRANTED = 8, 8
GAIN_UNITY = 8192
PLAY_REQ, MOD_REQ, LIB_REQ, REC_REQ, SPARE_REQ = 12, 13, 14, 30, 33
ALWAYS = {PLAY_REQ, MOD_REQ, LIB_REQ, REC_REQ}         # asked for from the start
REC_ROUTE = 132                              # the recorder's routes, from the start too: test_recorder.py
PAYLOAD_ID = 0x5C1D0001
SLOTS = [44, 41, 51, 40, 42, 46, 45, 43, 47, 48, 49, 52]     # 0.5.3's slots, in LABELS' order
LABELS = ["PLAITS", "JUNO", "DAISYSP", "6-OP FM", "MD", "WAVETABLE", "DSP SAMPLE", "SAMPLER",
          "GRANULAR", "LIVE IN", "CHOP", "MULTISAMP"]
USERS = ["U1", "U2", "U3", "U4", "U5", "UFX1", "UFX2", "UFX3", "UFX4"]
ITEMS = LABELS[:-1] + ["MULTISAMPLE", "SEND FX", "TRACK OUT", "PLAY", "LIBRARY", "RECORDER", "MODULATION", "DISPLAY", "INSERT", "SEND FX INS", "MASTER", "MASTER FX", "INSERT AMP", "MASTER AMP", "INSERT BUS"]   # the machines' services, the mod's other fourteen; then USERS, and the core's own
BLOBS = [make_blob("render", ins=1, outs=2, cost=2, size=2000 + 100 * i, salt=i if i < 6 else 20 + i) for i in range(8)]
BLOBS += [make_blob("render", ins=n, outs=2, cost=2, size=2400 + 50 * i, salt=40 + i) for i, n in enumerate((12, 2, 0, 0))]
BLOBS += [make_blob("render", ins=5, outs=4, cost=2, size=2700, salt=6),
          make_blob("render", ins=2, outs=9, cost=1, size=2600, salt=8),
          make_blob("control", cost=2, size=2900, salt=9),
          make_blob("control", cost=2, size=3000, salt=10),
          make_blob("render", ins=37, outs=2, cost=2, size=3100, salt=11),
          make_blob("control", cost=2, size=3200, salt=12),
          make_blob("control", cost=2, size=3300, salt=13),
          make_blob("render", ins=3, outs=2, cost=2, size=2500, salt=14),
          make_blob("render", ins=5, outs=4, cost=3, size=2750, salt=15),
          make_blob("render", ins=14, outs=4, cost=2, size=2520, salt=16),
          make_blob("render", ins=14, outs=4, cost=3, size=2770, salt=17),
          make_blob("render", ins=3, outs=2, cost=4, size=2530, salt=18),
          make_blob("render", ins=14, outs=4, cost=3, size=2540, salt=19),
          make_blob("render", ins=3, outs=2, cost=2, size=2550, salt=30)]


def zip_of(index):
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_STORED) as z:
        z.writestr(zipfile.ZipInfo("index.html", (2026, 1, 1, 0, 0, 0)), index)
    return out.getvalue()


PAGE = zip_of(b"<!doctype html>")                # the mod's web page, a stored zip
BOX_POOL = None                                 # the core's sample pool, in the live tests that use it
BOX_RETURN = make_blob("render", ins=12, outs=6, cost=2, size=2800, salt=7)
SEND = ctypes.CFUNCTYPE(None, ctypes.POINTER(ctypes.c_uint8), ctypes.c_int)
PROFILE = make_profile(CODEC.spec, "RYTM TEST",
                       ins=((0, 0, 0, 0xFF, "MAIN L"), (0, 0, 0, 0xFF, "MAIN R"),
                            *[(0, 0, 0, 0xFF, n) for n in ("BD", "SD", "RS/CP", "BT", "LT", "MT/HT", "CH/OH", "CY/CB", "INPUT L", "INPUT R")]),
                       outs=((0, 0, 0, "MAIN L"), (0, 0, 0, "MAIN R"), (0, 0, 0, "FX L"), (0, 0, 0, "FX R"),
                             *[(0, 0, 0, f"V{v} IN") for v in range(8)]))
# the Rytm's keys by name, in the order of the profile's: the codes the library has (make_keys.py)
KEYS = json.loads((HERE / "build/keys/keys.json").read_text())
Pi._on_page_top = Pi._on_page_input = Pi._on_note_route = lambda self, port, s, m: None   # not in the model runtime
_n = [0]


def sha(b):
    return hashlib.sha256(b).digest()


class Box:
    def __init__(self, sim, link, tmp, drive):
        _n[0] += 1
        copy = tmp / f"libxbsc_{_n[0]}.so"            # the box keeps its state in statics: a library a test
        shutil.copy(HERE / "build" / "libxbsc.so", copy)
        self.lib = lib = ctypes.CDLL(str(copy))
        lib.sc_name.restype = lib.sc_track_menu.restype = lib.sc_knob.restype = lib.sc_text.restype = ctypes.c_char_p
        lib.sc_page_name.restype = lib.sc_knob_text.restype = lib.sc_face_label.restype = ctypes.c_char_p
        self.sim, self.link, self.sent = sim, link, []
        self._cb = SEND(lambda p, n: self._out(bytes(p[:n])))
        lib.fc_on_send(self._cb)
        lib.fc_keys(bytes(KEYS.values()), len(KEYS))
        lib.fc_profile(PROFILE, len(PROFILE), sha(PROFILE))
        lib.fc_keys(bytes(KEYS.values()), len(KEYS))      # the box's own key table, by the profile's codes
        payload, at = b"", []
        for b in BLOBS + [BOX_RETURN] + [PAGE] + ([BOX_POOL] if BOX_POOL else []):
            at.append(len(payload))
            payload += b + bytes(-len(b) % 4)
        self.payload = payload
        lib.fc_payload(PAYLOAD_ID, payload, len(payload), int(drive))
        for i, b in enumerate(BLOBS):
            lib.sc_setup(i, sha(b), len(b), at[i], ITEMS[i].encode())
        for i, name in enumerate(USERS):
            lib.sc_setup(len(BLOBS) + i, bytes(32), 0, 0, name.encode())
        lib.sc_setup(-1, sha(BOX_RETURN), len(BOX_RETURN), at[len(BLOBS)], b"BOX RETURN")
        lib.sc_setup(len(BLOBS) + len(USERS), sha(PAGE), len(PAGE), at[len(BLOBS) + 1], b"SIDECAR PAGE")
        if BOX_POOL:
            lib.sc_setup(-2, sha(BOX_POOL), len(BOX_POOL), at[-1], b"BOX POOL")
        self.n = 0
        link.box = self
        sim.add(self)

    def _out(self, data):
        self.sent.append(CODEC.decode(data))
        self.link.send("box", data)

    def receive(self, link, data):
        assert self.lib.fc_sysex(data, len(data)) == 1

    voice = None
    words = True

    def tick(self):
        for _ in range(15):
            if self.words:
                self.lib.sc_param_block(1)            # ev_param_block, ahead of the core's
            else:
                self.lib.trk_block(1)                 # the same without params.c's part, whose blocks the test counts
                self.lib.sc_blocks_midi(1)
            if self.voice:
                self.voice()                          # a voice's code, as stock runs it after its first trig
            self.lib.fc_blocks(1)
            self.lib.sfx_block()                      # ev_render_out
        self.n += 1
        if self.n % 5 == 0:
            self.lib.usr_tick(None)                   # ev_tick: the client's, then the box layer's pass (its order is 76)
            self.lib.bw_tick(None)
            self.lib.rn_tick(None)
            self.lib.sfx_tick(None)
            self.lib.trk_tick(None)
            self.lib.pl_tick(None)
            self.lib.rec_tick(None)
            self.lib.md_tick(None)
            self.lib.dsp_tick(None)
            self.lib.sl_tick(None)
            self.lib.sv_tick(None)
            self.lib.jn_tick(None)
            self.lib.um_tick(None)
            self.lib.bl_tick(None)
            self.lib.fc_tick()

    def of(self, name, since=0):
        """the messages of that name, without the core's own requests and routes (owner 1)"""
        return [m for m in self.sent[since:] if m.name == name and getattr(m, "owner", 0) == 0]


@pytest.fixture(params=[False, True], ids=["flashed", "drive"])
def w(request, tmp_path):
    class W:
        pass
    w = W()
    w.sim = Sim()
    w.pi = Pi(w.sim, CODEC)
    w.link = Link(w.sim, CODEC)
    w.port = w.pi.attach(w.link)
    w.box = Box(w.sim, w.link, tmp_path, request.param)
    w.lib = w.box.lib
    w.lib.fc_port(1)
    assert w.sim.until(lambda: w.lib.sc_session_state() & 2, 30_000), [m.name for m in w.box.sent]   # XL_S_READY
    w.sim.run(500)
    return w


def on(w, track, machine):
    w.lib.fc_machine(track, SLOTS[machine])
    w.sim.run(1000)


def blk(*words):
    return (ctypes.c_uint16 * 16)(*(list(words) + [0] * (16 - len(words))))


def test_the_tables_name_upstreams_machines_on_every_track(w):
    names = [w.lib.sc_name(m).decode() for m in range(12)]
    assert names == LABELS
    for m in range(12):
        assert (w.lib.sc_entry(m, 0), w.lib.sc_entry(m, 1), w.lib.sc_entry(m, 2), w.lib.sc_entry(m, 3)) == \
            (SLOTS[m], -1, 0xFF, 1)                     # its slot, no home, every voice, names the core's
    # A..H as upstream's pages: knobs[0] is H (sound index 9)
    assert [w.lib.sc_knob(0, k).decode() for k in range(8)] == ["LEV", "ENG", "HRM", "TIM", "MOR", "DEC", "LPG", "TUN"]
    assert w.lib.sc_place() == 0 and w.lib.sc_item_of(0) == 1   # the core moved the items past the profile


def test_the_web_page_is_offered_and_taken(w):
    o = [m for m in w.box.of("OFFER") if m.label == "SIDECAR PAGE"]
    assert o and (o[-1].kind, o[-1].hash, o[-1].version) == (2, sha(PAGE), 1), o
    assert w.port.sess.item_by_label("SIDECAR PAGE")


def test_every_machine_asks_for_the_public_knob_order(w):
    # core-ar2 0.38's CORE_MACHINE_ORDER (0x0004): A..G show knobs[1..7] and H knobs[0] in the hidden slots 40, 41
    # and 42 too, as 0.5.3's pages show P1..P8 on A..H; without it those keep their stock machine's order
    for m in range(6):
        assert w.lib.sc_entry(m, 4) & 0x0004, LABELS[m]



# 0.5.3's looks on A..H (0021's copy_desc, 0026's cu_knob): N a name in place of the graphic (look 41), D a dial (103),
# T a centred Tune dial (100), L a level bar (101), B a centred dial (40)
LOOKS = {"N": 41, "D": 103, "T": 100, "L": 101, "B": 40}
PAGES = {0: "NDDDDDTL", 1: "NBBBBBBD", 2: "NDDDNDTL", 3: "NBBDDTLD", 4: "DDDDDDDD", 5: "NDNDDLBD"}


def test_every_knob_looks_as_on_053s_page(w):
    # core-ar2 0.15's CORE_MACHINE_LOOKS (0x0002) and 0.38's CORE_MACHINE_FNS (0x0008): without them a TEST slot's
    # records draw as the test machine's (WAVETABLE's CUT read ERR, SUB a number, PLAITS' LPG and TUN switches)
    for m in range(6):
        assert w.lib.sc_entry(m, 4) & 0x000e == 0x000e, LABELS[m]
        a_to_h = [w.lib.sc_look(m, k) for k in list(range(1, 8)) + [0]]   # knobs[1..7] on A..G, knobs[0] on H
        assert a_to_h == [LOOKS[c] for c in PAGES[m]], LABELS[m]
    assert [w.lib.sc_knob(5, k).decode() for k in range(8)] == ["RES", "TBL", "POS", "WARP", "AMT", "UNI", "SUB", "CUT"]


@pytest.mark.parametrize("machine,k,value,text", [
    (0, 1, 0, "VA VCF"), (0, 1, 15 << 8, "PHASDST"), (0, 1, 127 << 8 | 0xff, "MODAL"),        # PLAITS ENG, 17 zones
    (1, 1, 21 << 8, "A36"), (1, 1, 0, "A11"), (1, 1, 127 << 8, "B88"),                        # JUNO PAT, the 106's
    (2, 1, 0, "MODAL"), (2, 1, 64 << 8, "STRING"), (2, 1, 127 << 8, "RESON"),                 # DAISYSP ENG
    (2, 5, 0, "INT"), (2, 5, 64 << 8, "RS/CP"), (2, 5, 127 << 8, "CY/CB"),                    # DAISYSP INP, 11 zones
    (3, 1, 51 << 8, "51"), (3, 1, 0, "0"),                                                    # 6-OP FM PAT
    (5, 1, 1 << 8, "A001"), (5, 1, 127 << 8 | 2 << 5, "C127"),                               # WAVETABLE TBL, banked
    (5, 3, 14 << 8 | 0xff, "OFF"), (5, 3, 15 << 8, "SYNC"), (5, 3, 127 << 8, "RM"),           # WARP, 9 zones
])
def test_names_read_as_053s(w, machine, k, value, text):
    assert w.lib.sc_text(machine, k, value).decode() == text


@pytest.mark.parametrize("machine,k", [(0, 0), (0, 2), (1, 2), (2, 7), (3, 7), (5, 7), (5, 6)])
def test_other_knobs_keep_the_looks_text(w, machine, k):
    assert w.lib.sc_text(machine, k, 64 << 8) is None

def test_nothing_is_asked_until_a_track_plays_a_sidecar_machine(w):
    assert {m.req for m in w.box.of("REQUEST")} == ALWAYS   # Play knows the patterns, Library the slots
    assert all(w.lib.sc_req(t, 0) & 1 == 0 for t in range(12))   # XL_REQ_ON cleared by the core at boot


@pytest.mark.parametrize("track,machine", [(0, 0), (1, 1), (4, 3), (11, 5)])
def test_a_track_on_a_machine_gets_its_service_and_a_trk_route(w, track, machine):
    on(w, track, machine)
    req = [m for m in w.box.of("REQUEST") if m.req == track][-1]
    assert (req.plays, req.parts, req.least) == (1, 1, [1])
    assert req.rank == 16 + track                                 # Q33: the highest track shed first
    s = w.port.sess
    assert s.item_by_label(LABELS[machine]).loaded               # its render service, shipped from the payload
    assert w.lib.sc_req(track, 0) & REQ_GRANTED
    group = w.lib.sc_req(track, 1)
    assert group != NONE14
    unit = [0, 1, 2, 2, 3, 4, 5, 5, 6, 6, 7, 7][track]           # the voice the track plays through
    stage = w.lib.sc_trk(track, 0)                               # its TRACK OUT, between the group and the voice's input
    assert w.lib.sc_route(track, 0) & RS_UP
    assert (w.lib.sc_route(track, 1), w.lib.sc_route(track, 2)) == (group, stage)
    out = 30 + 7 * track
    assert w.lib.sc_route(out, 0) & RS_UP
    assert (w.lib.sc_route(out, 1), w.lib.sc_route(out, 2)) == (stage, 4 + unit)
    assert w.lib.sc_route(out, 5) == 0                           # TRK: no hold
    others = [m for m in w.box.of("REQUEST") if m.req not in {track, 18 + track} | ALWAYS]
    assert not others                                            # no other track asked


def test_a_trig_carries_upstreams_p1_to_p8_and_a_turn_sends_param(w):
    on(w, 0, 1)                                                   # JUNO: no second page
    member = w.lib.sc_req(0, 5)
    mark = len(w.box.sent)
    # the block's words are sound indices 9..16: index 9 is H (P8, LEV), 10..16 are A..G (P1..P7)
    words = blk(*[(k + 1) << 8 for k in range(8)])
    w.lib.fc_voice(0, 0, 1, 100, 0, words, 60)
    t = w.box.of("TRIG", mark)[-1]
    assert (t.inst, t.note, t.velocity) == (member, 60, 100)
    got = dict(zip(t.param, t.value))
    assert got == {7: (1 << 8) >> 1, **{k: ((k + 2) << 8) >> 1 for k in range(7)}}   # P8 from index 9, P1.. from 10..
    for _ in range(16):                                           # a turn of A (P1, index 10), after the report gap
        w.lib.fc_voice(0, 0, 0, 0, 0, blk(1 << 8, 40 << 8, *[(k + 3) << 8 for k in range(6)]), 60)
    p = w.box.of("PARAM", mark)
    assert p and p[-1].inst == member and p[-1].first == 0 and p[-1].value[0] == (40 << 8) >> 1
    w.lib.fc_voice(0, 0, 0, 0, 1, words, 60)
    assert w.box.of("TRIG", mark)[-1].velocity == 0               # the release


def test_a_machine_change_on_a_track_asks_for_the_new_service(w):
    on(w, 2, 0)
    on(w, 2, 4)
    asks = [m for m in w.box.of("REQUEST") if m.req == 2]
    assert (asks[-1].parts, asks[-1].least) == (2, [0, 0])        # MD first, refusable, PLAITS loaded beside it
    assert w.port.sess.item_by_label("MD").loaded


def test_a_kit_without_a_tracks_machine_leaves_it_loaded(w):
    on(w, 3, 2)
    member = w.lib.sc_req(3, 5)
    mark = len(w.box.sent)
    w.lib.fc_kit_machine(3, 1)                                    # a stock machine
    w.sim.run(1000)
    assert not w.box.of("RELEASE") and not w.box.of("REQUEST", mark)
    assert w.lib.sc_route(3, 0) & RS_UP
    w.lib.fc_kit_machine(3, SLOTS[2])                             # and back, with the first trig ahead of any pass
    mark = len(w.box.sent)
    w.lib.fc_voice(4, 3, 1, 100, 0, blk(1 << 8), 60)
    assert [(m.inst, m.note) for m in w.box.of("TRIG", mark)] == [(member, 60)]


def test_mute_ramps_the_tracks_route(w):
    on(w, 0, 0)
    mark = len(w.box.sent)
    w.lib.fc_mutes(1)
    w.sim.run(300)
    assert [m for m in w.box.of("GAIN", mark) if m.route == 30][-1].gain == 0
    w.lib.fc_mutes(0)
    w.sim.run(300)
    assert [m for m in w.box.of("GAIN", mark) if m.route == 30][-1].gain == GAIN_UNITY



@pytest.mark.parametrize("machine,layout_id,turned", [(0, 0, True), (5, 0, True), (6, 0, True), (8, 0, True), (11, 0, True), (None, 0, False), (0, 77, False)])
def test_a_sound_saved_by_053_is_turned_round_once_as_it_loads(w, machine, layout_id, turned):
    snd = (ctypes.c_uint8 * 152)()
    snd[104] = SLOTS[machine] if machine is not None else 3        # one of the six, or a stock machine
    word = lambda i: ctypes.c_uint16.from_buffer(snd, 0x14 + 2 * i)
    for k in range(8):
        word(9 + k).value = (k + 1) << 8                            # 0.5.3: P1..P8 at indices 9..16
    w.lib.sc_adopt(1, snd, None, layout_id)                         # STORE_SOUND
    got = [word(9 + k).value >> 8 for k in range(8)]
    assert got == ([8, 1, 2, 3, 4, 5, 6, 7] if turned else [1, 2, 3, 4, 5, 6, 7, 8])
    assert w.lib.sc_marked() == int(turned)
    w.lib.sc_adopt(2, snd, None, 0)                                 # a kit: nothing
    assert [word(9 + k).value >> 8 for k in range(8)] == got


@pytest.mark.parametrize("layout_id,turned", [(0, True), (77, False)])
def test_a_pattern_saved_by_053_has_its_sidecar_tracks_locks_turned_round(w, layout_id, turned):
    sounds = [(ctypes.c_uint8 * 152)() for _ in range(12)]
    for t, s in enumerate(sounds):
        s[104] = SLOTS[t % 6] if t in (0, 3, 11) else 3              # tracks 1, 4 and 12 play one of the six
        w.lib.sc_kit_sound(t, s)
    before = [w.lib.sc_map_calls(t) for t in range(13)]
    pat = (ctypes.c_uint8 * 16)()
    w.lib.sc_adopt(5, pat, None, layout_id)                         # STORE_PATTERN
    calls = [w.lib.sc_map_calls(t) - before[t] for t in range(13)]
    assert calls == [int(turned and t in (0, 3, 11)) for t in range(13)]
    if turned:
        got = [w.lib.sc_map_to(0, c) for c in range(42)]
        want = list(range(42))
        want[9:17] = [10, 11, 12, 13, 14, 15, 16, 9]                 # P1..P7 to 10..16, P8 to 9
        assert got == want
    for t in range(12):
        w.lib.sc_kit_sound(t, None)


def test_the_skips_are_on_again_with_each_project(w):
    wants = [ctypes.c_uint8.in_dll(w.lib, f"core_{k}_skip_want") for k in ("sample", "fx", "ui")]
    assert [x.value for x in wants] == [1, 1, 1]
    for x in wants:
        x.value = 0                                                 # turned off by hand in analoghealth's settings
    w.sim.run(1000)
    assert [x.value for x in wants] == [0, 0, 0]
    w.lib.usr_skip(0)                                               # another project, after analoghealth's own handler
    assert [x.value for x in wants] == [1, 1, 1]


def test_the_skips_come_after_the_other_mods_at_a_project():
    subs = json.loads((Path(__file__).parents[1] / "ar2/mod.src.json").read_text())["subscribe"]
    assert [s.get("order", 50) for s in subs if s["fn"] == "usr_skip" and s["event"] == "ev_project"] == [60]
