# SPDX-License-Identifier: GPL-3.0-or-later
"""LIBRARY on the expander runtime's C build and its simulated wire, beside BOX POOL and one track with a GRANULAR, with
a page of the mod's open: what the tests here share. The box's messages and the page's are the real ones."""
import base64
import json
import os
import struct
import tempfile
from pathlib import Path

import crt
import pytest
import test_blobs_run as t
import test_pages
import world
from sim.box import Mod, ModReq
from world import CODEC

os.environ.setdefault("PLAT_HOST_MEMORY", "256")                  # MB, the simulated expander's: LIBRARY asks for more than a test's usual 16
needs_c = pytest.mark.skipif(world.Pi is not crt.CPi, reason="run with EXPANDER_RUNTIME=c")
SERVICES, CORE = Path(os.environ["SERVICES_BUILD"]), Path(os.environ["CORE_SERVICES_BUILD"])
NONE, K = CODEC.const["NONE14"], CODEC.kind
READ, BYTES = CODEC.const["INV_READ"], CODEC.const["INV_BYTES"]
PLAY, LIBRARY, RECORDER, SPARE, MODULATION = 12, 14, 30, 33, 13             # services/common/requests.h
SIDECAR = 0x1D382AA0                                              # the mod's stable id: a 0.5.3 card's folders are its
BLOB = {"GRANULAR": "granular", "MULTISAMPLE": "msamp", "CHOP": "chop", "JUNO": "juno", "6-OP FM": "fm",
        "DSP SAMPLE": "dsps", "SAMPLER": "sampler", "WAVETABLE": "wavetable"}
EFFECTS = {18: ("TRACK OUT", "trackout", 3), 16: ("SEND FX", "sendfx", 1), 46: ("INSERT BUS", "insertbus", 2), 47: ("MASTER", "master", 1)}
LISTS = ("smp", "wt", "inst")
PROJECTS = {"ONE": 0x11, "TWO": 0x22}
# the keys a page may take, by the names the Rytm's profile gives them; here a key's code is its place in the list
KEYS = [f"T{n}" for n in range(1, 17)] + "FUNC NO YES UP DOWN LEFT RIGHT PAGE TRIG PLAY".split() + [f"PUSH {c}" for c in "ABCDEFGH"]


def PORT_GAIN(p):
    return world.UNITY * (p + 8) // 64


KIT = bytes([0, 100, 64, 64] * 8 + [0, 127] * 2)                 # OUT LEV PAN WID of V1..V8, BASE WID of bus 1 and 2: a new kit


def u14(v):
    return bytes([v & 127, v >> 7 & 127])


def code(row):
    return "ABCDEFGH".index(row[0]) * 128 + int(row[1:])


class Heard(list):
    """The mod's messages, as they come in: the box's side of a project bundle (box/names.c) answers 'I' 'G' at once with
    `lib.items`, {(0 a pattern or 1 a kit, its number): its item}; one that is to have an item gets the next one, and the
    runtime hears of it first. 'I' 'K' it answers with `lib.kits`, {a kit's number: the 36 values its own data has}, which a
    longer one sets."""
    def __init__(self, lib):
        self.lib = lib

    def append(self, m):
        super().append(m)
        d, x = m[1], self.lib
        if d[:2] == b"IK" and x.names_kits:
            if len(d) > 3:
                x.kits[d[2]] = bytes(d[3:])
            x.w.box.send("MSG", inst=x.library, stamp=NONE, data=b"IK" + d[2:3] + x.kits.get(d[2], KIT))
        if d[:2] != b"IG" or not x.names_items:
            return
        for k in range(8):
            at = (d[2], d[3] + k)
            if (d[4] | d[5] << 4) >> k & 1 and at not in x.items and len(x.items) < x.most_items:
                x.items[at] = 300 + len(x.items)
                x.w.box.send("REC_ITEM", scope=4 - d[2], **{"from": x.items[at], "to": NONE})
        x.w.box.send("MSG", inst=x.library, stamp=NONE, data=b"IN" + d[2:4] + b"".join(u14(x.items.get((d[2], d[3] + k), NONE)) for k in range(8)))


class Lib(test_pages.Pages):
    def __init__(self, card, machine="GRANULAR", recorder=False, screen=None, spares=(), modulation=False, play=False, effects=False):
        """`screen`: the box has one (width, height, bits a pixel) and KEYS. `recorder`: RECORDER too, each of its inputs from the box's channel 0 at a gain of its own (PORT_GAIN).
        `spares`: machines the auto sampler may ask for, which play into RECORDER's last input. `modulation`, `play`: MODULATION, PLAY too.
        `effects`: the first track plays through its TRACK OUT and MASTER, and send FX 1 and bus 3 are there."""
        def blob(label, path):
            data = path.read_bytes()
            return (K.BLOB, label, data, int.from_bytes(data[10:12], "little"))
        core = Mod(3, items=[blob("BOX POOL", CORE / "boxpool_small.exb")], requests=[ModReq(0, [], control="BOX POOL")],
                   invites=lambda g: {0: [(READ | BYTES, NONE)]} if 0 in g else {})
        def routes(g):
            out = {p: ((1, g[0].group, p), (0, p, 0), world.UNITY) for p in (0, 1) if g.get(0) and g[0].group != NONE}
            if g.get(RECORDER) and sum(g[RECORDER].counts):
                h = g[RECORDER].handles(0)[0]
                out.update({10 + p: ((0, 0, 0), (1, h, p), PORT_GAIN(p)) for p in range(36)})
                out.update({50 + p: ((1, h, p), (0, p, 0), world.UNITY) for p in (0, 1)})
                if g.get(SPARE) and sum(g[SPARE].counts):
                    out[52] = ((1, g[SPARE].handles(0)[0], 0), (1, h, 36), world.UNITY)
            if g.get(18) and sum(g[18].counts):
                o, m = g[18].handles(0)[0], g[47].handles(0)[0]
                out.update({70: ((1, g[0].group, 0), (1, o, 0), world.UNITY), 71: ((1, g[0].group, 1), (1, o, 1), world.UNITY)})
                out.update({72 + p: ((1, o, 1 + p), (1, m, 2 + p), world.UNITY) for p in (0, 1)})
            return out
        bundle = test_pages.bundle_bytes(card)
        mod = Mod(4, items=[blob(machine, SERVICES / f"{BLOB[machine]}.exb"), blob("LIBRARY", SERVICES / "library.exb"),
                            (K.WEB, "~T WEB", bundle, 1)] + [blob("RECORDER", SERVICES / "recorder.exb")] * recorder
                  + [blob(m, SERVICES / f"{BLOB[m]}.exb") for m in spares if m != machine]
                  + [blob("MODULATION", SERVICES / "modulation.exb")] * modulation + [blob("PLAY", SERVICES / "play.exb")] * play
                  + [(*blob(n, SERVICES / f"{f}.exb")[:3], v) for n, f, v in EFFECTS.values()] * effects,
                  requests=[ModReq(0, [[machine, 1, 1]], plays=1), ModReq(LIBRARY, [], control="LIBRARY")]
                  + [ModReq(RECORDER, [["RECORDER", 1, 1]])] * recorder + [ModReq(SPARE, [[m, 1, 1]]) for m in spares[:1]]
                  + [ModReq(MODULATION, [], control="MODULATION")] * modulation + [ModReq(PLAY, [], control="PLAY")] * play
                  + [ModReq(r, [[n, 1, 1]]) for r, (n, _, _) in EFFECTS.items()] * effects, routes=routes,
                  invites=lambda g: {LIBRARY: [(BYTES, NONE)]} if LIBRARY in g else {})
        mod.ident = SIDECAR
        for r in mod.requests:
            r.on = r.req != SPARE                                 # (asked for when Library says so)
        plain = world.make_profile
        keys = b"".join(struct.pack("<BHB", 7, 1 + len(n), k) + n.encode() for k, n in enumerate(KEYS)) if screen else b""
        def profile(*a, ins, **k):                                # in 0 and 1 have what is sent to 0 and 1, as the Rytm's MAIN
            ins = [(f, r, u, c if c < 2 else fed, n) for c, (f, r, u, fed, n) in enumerate(ins)]
            return plain(*a, ins=ins, **k, **({"screen": screen} if screen else {})) + keys
        if recorder or screen:
            world.make_profile = profile
        try:
            self.w = t.running(core, mod, card_dir=card, services=(1, 2, 3, 4, 5, 6, 8, 10), pages_key=test_pages.KEY)
        finally:
            world.make_profile = plain
        self.w.screen = screen
        self.dir, self.pi, self.mod, self.slot = card, self.w.pi, self.w.box.mods[1], 0
        self.library = self.mod.grants[LIBRARY].control
        self.items, self.names_items, self.most_items = {}, True, 256
        self.kits, self.names_kits = {}, True
        self.mod.msgs = Heard(self)
        self.voice = self.mod.grants[0].handles(0)[0]
        assert self.library != NONE
        self.w.run(800)
        _, self.token, self.secret = self.pair()
        self.client = test_pages.lines(test_pages.open_channel(self, self.token, self.secret, 6))[0]["client"]
        self.w.run(50)
        self.asked, self.pushed, self.parts = 0, [], {}
        self.hello = self.heard()
        self.select("H011" if machine == "GRANULAR" else "-")   # the mod tells a new voice its knobs: SRC as it starts

    # ---- the box's side
    def tell(self, data, ms=30):
        """Bytes to LIBRARY: what the mod is told meanwhile."""
        before = len(self.mod.msgs)
        self.w.box.send("MSG", inst=self.library, stamp=NONE, data=bytes(data))
        self.w.run(ms)
        return [bytes(m) for _, m in self.mod.msgs[before:]]

    def pool(self, line):
        got = [m[2:].decode() for m in self.tell(b"PC" + line.encode()) if m[:2] == b"PA"]
        assert len(got) == 1, (line, got)
        return got[0]

    def indexed(self):
        """Until the card's index has everything."""
        for _ in range(200):
            said = self.pool("lib")
            if said.startswith("lib: READY"):
                self.w.run(300)                                   # and the rows after it, some a step
                return said
            self.w.run(50)
        raise AssertionError(said)

    def rescan(self):
        assert self.pool("lib=rescan") == "lib: reading the card again"
        self.w.run(1100)                                          # files come in groups: a second later
        return self.indexed()

    def row(self, lst, row):
        """(type, state, voices, seen, name)"""
        got = [m for m in self.tell(bytes([*b"PG", LISTS.index(lst), *u14(code(row))])) if m[:2] == b"PG"]
        assert len(got) == 1 and got[0][3:5] == u14(code(row))
        return (*got[0][5:9], got[0][9:].decode())

    def select(self, row):
        """The voice's SRC knob: "-" no row."""
        c = 0 if row == "-" else code(row)
        t.param(self.w, self.voice, 0, (c & 127) << 7 | (c >> 7) << 4)
        self.w.run(40)

    def play(self, on):
        self.w.box.send("TRANSPORT", stamp=NONE, state=int(on), starts=1, tempo=1200)
        self.w.run(20)

    def project(self, name, count=0, why=0):
        self.w.run(1500)                                          # the used set waits a second
        self.w.box.set_project(PROJECTS[name], name, count=count, why=why)
        self.w.run(1000)

    # ---- the page's side
    def heard(self):
        out, waiting = self.pi.http_pump(6)
        assert waiting
        got = [base64.b64decode(m["data"]) for m in test_pages.lines(out) if "data" in m]
        self.pushed += [m for m in got if m[3:4] == b"p"]         # topics' news, the status unasked
        return [m for m in got if m[3:4] != b"p"]

    def topics(self, to):
        """What service `to` has pushed since the last call, whole: [(topic, its JSON)]."""
        self.heard()
        out, text = [], b""
        for m in [m for m in self.pushed if m[0] == to]:
            k = 5 + m[4]
            text = (text if int.from_bytes(m[k:k + 4], "little") else b"") + m[k + 8:]
            if len(text) == int.from_bytes(m[k + 4:k + 8], "little"):
                out.append((m[5:k].decode(), json.loads(text)))
        self.pushed = [m for m in self.pushed if m[0] != to]
        return out

    def status(self, to):
        """The page's part of the status from `to`, as host.ts puts it together."""
        for topic, v in self.topics(to):
            if topic == "status":
                self.parts.setdefault(to, {}).update(v)
        return self.parts.get(to, {})

    def page(self, method, target, token, secret, **kw):          # its port: the only page there is
        return self.raw(method, target, port=test_pages.PORT, k=token, key=secret, **kw)

    def to(self, kind, text, wait=600, to=LIBRARY):
        """A message as the page's channel.ts sends it (../../web/README.md): the pieces that come back, whole."""
        self.heard()
        self.asked = self.asked % 65535 + 1
        data = bytes([to, *self.asked.to_bytes(2, "little"), ord(kind)]) + text.encode()
        assert test_pages.send(self, self.token, self.secret, data, client=self.client).status == 200
        got, mine = [], bytes([to, *(b"\0\0" if not text else data[1:3])])
        for _ in range(wait // 10):                               # (the simulated control core passes every 10 ms)
            self.w.run(10)
            got += [m for m in self.heard() if m[:3] == mine]
            if got and (got[-1][3:4] != b"d" or int.from_bytes(got[-1][4:8], "little") + len(got[-1]) - 12 == int.from_bytes(got[-1][8:12], "little")):
                break
        return got

    def get(self, target, wait=600):
        """A GET's answer: (200, its JSON), or the code and the words it is refused with."""
        got = self.to("q", f"GET {target}", wait)
        if [m[3:4] for m in got] == [b"r"]:
            return int.from_bytes(got[0][4:6], "little"), got[0][6:].decode()
        text = b""
        for m in got:
            assert m[3:4] == b"d" and int.from_bytes(m[4:8], "little") == len(text), got
            text += m[12:]
        assert got and int.from_bytes(got[0][8:12], "little") == len(text)
        return 200, json.loads(text)

    def cmd(self, line, to=LIBRARY):
        """A command: (its code and words, what the runtime's log says of it)."""
        os.environ["PLAT_HOST_LOG"], err = "1", os.dup(2)         # the host build's log is its stderr
        with tempfile.TemporaryFile() as f:
            os.dup2(f.fileno(), 2)
            try:
                got = self.to("c", line, to=to)
            finally:
                os.dup2(err, 2), os.close(err), os.environ.pop("PLAT_HOST_LOG")
            f.seek(0)
            log = [ln.partition("] ")[2] for ln in f.read().decode().split("\n")]
        assert len(got) == 1 and got[0][3:4] == b"r"
        return (int.from_bytes(got[0][4:6], "little"), got[0][6:].decode()), [ln for ln in log if ln.startswith(("pool", "juno", "fm", "preset", "JUNO", "FM", "voice ", "um", "U", "rec", "play", "samp", "asamp", "mac", "a4", "fxin", "sdtest", "seq", "arp", "song", "midim", "xy", "scene", "learn", "ins", "mfx", "out", "lfo", "send FX"))]

    def bank(self, lst, bank):
        """The bank as the page gets it, its paths as they are on the card."""
        code, got = self.get(f"/pool?l={lst}&b={'ABCDEFGH'.index(bank)}")
        b = got["bank"]
        assert code == 200 and b["list"] == lst and b["bank"] == "ABCDEFGH".index(bank)
        for r in b["rows"]:
            r[4] = r[4] and ("/shared" if r[4][0] == "/" else "/shared/Samples/") + r[4]
        return {**b, "why": got["st"][lst]["why"], "ready": got["st"]["ready"]}

    def record(self, name, project="ONE"):
        """A record's file on the card."""
        f = self.dir / "Expander" / "boxes" / f"{self.w.box.box_id:08x}" / f"{SIDECAR:08x}" / "rec"
        return f / f"p{PROJECTS[project]:08x}" / f"{name:04x}.rec"
