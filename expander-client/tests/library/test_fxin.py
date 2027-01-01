# SPDX-License-Identifier: GPL-3.0-or-later
"""What AUDIO IN carries to the Pi, as LIBRARY has it (services/library/fxin.cpp): the command, the record, what the mod is told and
the page's status. The test is the mod; its side: ../../box/test/test_sendfx.py, and both: ../../box/test/test_outside_live.py."""
import json

import pytest

from lib_world import Lib, needs_c

pytestmark = needs_c
INPUTS, FX, WHICH = range(3)


class Rytm:
    """the mod: off at each start, answers each 26 with a 27"""
    def __init__(self, x):
        self.x, self.on, self.seen = x, 0, len(x.mod.msgs)

    def asked(self, ms=50):
        """what LIBRARY said to it meanwhile, answered"""
        self.x.w.run(ms)
        got = [bytes(m)[1] for _, m in self.x.mod.msgs[self.seen:] if len(m) == 2 and m[0] == 0x26]
        self.seen = len(self.x.mod.msgs)
        for v in got:
            self.on = v if v < 2 else self.on
            self.x.tell([0x27, self.on])
        return got

    def says(self):
        """the recorder's message, at a start and when the mod's side changes"""
        self.x.tell([*b"RV", 0, 0, self.on])
        return self.asked()


@pytest.fixture
def x(tmp_path):
    x = Lib(tmp_path)
    x.project("ONE")
    return x


def status(x):
    x.w.run(1500), x.heard()
    text, out = b"", {}
    for m in x.pushed:
        n = m[4]
        at, total = (int.from_bytes(m[k:k + 4], "little") for k in (5 + n, 9 + n))
        text = (text if at else b"") + m[13 + n:]
        if len(text) == total:
            out = json.loads(text)
    return out["fxin"]


def test_it_is_off_until_it_is_asked_for(x):
    assert status(x) == {"want": 0, "state": "unknown", "rytm": -1}
    r = Rytm(x)
    assert FX not in r.says()
    assert status(x) == {"want": 0, "state": "off", "rytm": 0}
    assert r.says() == []                                         # nothing differs: nothing is said


def test_it_is_switched_and_the_status_has_what_the_rytm_says(x):
    r = Rytm(x)
    r.says()
    assert x.cmd("fxin=1") == ((200, ""), ["fxin: IN L/R source FX return, the Rytm off"])
    assert status(x) == {"want": 1, "state": "off", "rytm": 0}    # the Rytm has not answered
    assert r.asked() == [FX]
    assert status(x) == {"want": 1, "state": "on", "rytm": 1}
    assert x.cmd("fxin")[1] == ["fxin: IN L/R source FX return, the Rytm on"] and r.asked() == []
    x.cmd("fxin=?")
    assert r.asked() == [WHICH] and r.on == 1
    x.cmd("fxin=0")
    assert r.asked() == [INPUTS] and status(x) == {"want": 0, "state": "off", "rytm": 0}


def test_a_quick_change_of_mind_is_said_too(x):
    r = Rytm(x)
    r.says()
    x.cmd("fxin=1"), x.cmd("fxin=0")                              # before the first has its answer
    assert r.asked() == [FX, INPUTS] and r.on == 0


def test_it_is_kept_for_the_box_and_said_again_after_a_start(x, tmp_path):
    r = Rytm(x)
    r.says(), x.cmd("fxin=1"), r.asked()
    x.project("TWO")
    assert status(x)["want"] == 1
    r.on = 0                                                      # the session closed: the mod forgot
    assert r.says() == [FX] and r.says() == []
    x.w.run(6000)                                                 # the card has it
    x = Lib(tmp_path)
    r = Rytm(x)
    assert FX in r.says() and r.on == 1
    assert status(x) == {"want": 1, "state": "on", "rytm": 1}


@pytest.mark.parametrize("line", ["fxin=", "fxin=2", "fxin=on", "fxin=11"])
def test_what_is_not_a_setting_is_refused_and_changes_nothing(x, line):
    r = Rytm(x)
    r.says()
    (code, words), _ = x.cmd(line)
    assert code == 409 and words.startswith("fxin=1|0|?") and r.asked() == []
    assert x.cmd("fxinx=1")[0][0] == 400 and status(x)["want"] == 0

