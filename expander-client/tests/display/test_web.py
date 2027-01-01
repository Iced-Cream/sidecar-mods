# SPDX-License-Identifier: GPL-3.0-or-later
"""DISPLAY's part of the web page (Settings > Display), over the page's own channel (../../web/README.md)."""
import base64
import json
import os
from pathlib import Path

import test_pages
from world import CODEC

DISPLAY = 15
BLOB = Path(os.environ["DISPLAY_EXB"])


def page_mod(bundle, owner=3):
    return test_pages.Mod(owner, items=[(CODEC.kind.WEB, "~T WEB", bundle, 1), (CODEC.kind.BLOB, "DISPLAY", BLOB.read_bytes(), 1)],
                          requests=[test_pages.ModReq(DISPLAY, [], control="DISPLAY")])


class Open(test_pages.Pages):
    def __init__(self, folder):
        self.dir, self.slot, self.asked = folder, 0, 0
        self.w = test_pages.t.running(page_mod(test_pages.bundle_bytes(folder)), card_dir=folder, pages_key=test_pages.KEY, services=(1, 2, 3, 4, 7, 8))
        self.pi, self.mod = self.w.pi, self.w.box.mods[0]
        self.h = self.mod.grants[DISPLAY].control
        assert self.h != CODEC.const["NONE14"]
        self.w.run(500)

    def open(self):
        _, self.token, self.secret = self.pair()
        self.client = test_pages.lines(test_pages.open_channel(self, self.token, self.secret, 6))[0]["client"]
        self.w.run(300)
        return self.heard()

    def heard(self):
        out, _ = self.pi.http_pump(6)
        return [base64.b64decode(m["data"]) for m in test_pages.lines(out) if "data" in m]

    def cmd(self, line):
        self.asked += 1
        data = bytes([DISPLAY, self.asked, 0]) + b"c" + line.encode()
        assert test_pages.send(self, self.token, self.secret, data, client=self.client).status == 200
        self.w.run(300)
        got = self.heard()
        answer, = [m for m in got if m[3:4] == b"r"]
        return int.from_bytes(answer[4:6], "little"), [status(m) for m in got if m[3:4] == b"p"]


def status(m):
    assert m[4:5 + m[4]] == b"\x06status"
    return json.loads(m[13 + m[4]:])


def test_the_page_reads_and_sets_it(tmp_path, monkeypatch):
    monkeypatch.setattr(test_pages, "page_mod", page_mod)
    x = Open(tmp_path)
    first = x.open()
    hello = [json.loads(m[4:]) for m in first if m[3:4] == b"h"][-1]
    assert hello["sections"] == ["/settings/display"] and hello["commands"] == ["screensaver", "brightness"]
    now = {"screensaver": 60, "brightness": 100, "display": True, "blank": False}
    assert [status(m) for m in first if m[3:4] == b"p"] == [now]
    assert x.cmd("brightness=40") == (200, [{**now, "brightness": 40}])
    assert x.cmd("brightness=3")[0] == x.cmd("screensaver=1441")[0] == 409
    assert x.cmd("uistyle=grid")[0] == 400                        # the touchscreen's own
    assert x.cmd("screensaver=1") == (200, [{**now, "brightness": 40, "screensaver": 1}])
    x.w.run(61_000)
    assert [status(m) for m in x.heard() if m[3:4] == b"p"][-1]["blank"] is True
