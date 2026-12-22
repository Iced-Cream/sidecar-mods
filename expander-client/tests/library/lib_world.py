# SPDX-License-Identifier: GPL-3.0-or-later
"""LIBRARY on the expander runtime's C build and its simulated wire, beside BOX POOL and one track with a GRANULAR, with
a page of the mod's open: what the tests here share. The box's messages and the page's are the real ones."""
import base64
import json
import os
from pathlib import Path

import crt
import pytest
import test_blobs_run as t
import test_pages
import world
from sim.box import Mod, ModReq
from world import CODEC

needs_c = pytest.mark.skipif(world.Pi is not crt.CPi, reason="run with EXPANDER_RUNTIME=c")
SERVICES, CORE = Path(os.environ["SERVICES_BUILD"]), Path(os.environ["CORE_SERVICES_BUILD"])
NONE, K = CODEC.const["NONE14"], CODEC.kind
READ, BYTES = CODEC.const["INV_READ"], CODEC.const["INV_BYTES"]
LIBRARY = 14                                                      # services/common/requests.h
SIDECAR = 0x1D382AA0                                              # the mod's stable id: a 0.5.3 card's folders are its
LISTS = ("smp", "wt", "inst")
PROJECTS = {"ONE": 0x11, "TWO": 0x22}


def u14(v):
    return bytes([v & 127, v >> 7 & 127])


def code(row):
    return "ABCDEFGH".index(row[0]) * 128 + int(row[1:])


class Lib(test_pages.Pages):
    def __init__(self, card, extra=()):
        def blob(label, path):
            return (K.BLOB, label, path.read_bytes(), 1)
        core = Mod(3, items=[blob("BOX POOL", CORE / "boxpool_small.exb")], requests=[ModReq(0, [], control="BOX POOL")],
                   invites=lambda g: {0: [(READ | BYTES, NONE)]} if 0 in g else {})
        bundle = test_pages.bundle_bytes(card)
        mod = Mod(4, items=[blob("GRANULAR", SERVICES / "granular.exb"), blob("LIBRARY", SERVICES / "library.exb"),
                            (K.WEB, "~T WEB", bundle, 1)],
                  requests=[ModReq(0, [["GRANULAR", 1, 1]], plays=1), ModReq(LIBRARY, [], control="LIBRARY")],
                  routes=lambda g: {p: ((1, g[0].group, p), (0, p, 0), world.UNITY) for p in (0, 1)
                                    if g.get(0) and g[0].group != NONE},
                  invites=lambda g: {LIBRARY: [(BYTES, NONE)]} if LIBRARY in g else {})
        mod.ident = SIDECAR
        self.w = t.running(core, mod, card_dir=card, services=(1, 2, 3, 4, 5, 8), pages_key=test_pages.KEY)
        self.dir, self.pi, self.mod, self.slot = card, self.w.pi, self.w.box.mods[1], 0
        self.library = self.mod.grants[LIBRARY].control
        self.voice = self.mod.grants[0].handles(0)[0]
        assert self.library != NONE
        self.w.run(800)
        _, self.token, self.secret = self.pair()
        self.client = test_pages.lines(test_pages.open_channel(self, self.token, self.secret, 6))[0]["client"]
        self.w.run(50)
        self.heard()
        self.select("H011")                                       # the mod tells a new voice its knobs: SRC as it starts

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
        return [json.loads(base64.b64decode(m["data"])) for m in test_pages.lines(out) if "data" in m]

    def page(self, method, target, token, secret, **kw):          # its port: the only page there is
        return self.raw(method, target, port=test_pages.PORT, k=token, key=secret, **kw)

    def ask(self, text):
        self.heard()
        a = test_pages.send(self, self.token, self.secret, text.encode(), client=self.client)
        assert a.status == 200, a
        self.w.run(50)
        return self.heard()

    def bank(self, lst, bank):
        """The bank's rows, asked for until there are no more."""
        rows, at = [], 0
        while True:
            got = [m for m in self.ask(f"pool?l={lst}&b={bank}&r={at}") if "rows" in m]
            assert len(got) == 1 and got[0]["list"] == lst and got[0]["bank"] == "ABCDEFGH".index(bank)
            rows += got[0]["rows"]
            at = got[0]["next"]
            if not at:
                return {**got[0], "rows": rows}

    def record(self, name, project="ONE"):
        """A record's file on the card."""
        f = self.dir / "Expander" / "boxes" / f"{self.w.box.box_id:08x}" / f"{SIDECAR:08x}" / "rec"
        return f / f"p{PROJECTS[project]:08x}" / f"{name:04x}.rec"
