# SPDX-License-Identifier: GPL-3.0-or-later
"""The computer's and the Analog Four's sound as LIBRARY has it (services/library/outside.cpp): the commands, the record, what the
mod is told, and the page's status. The test is the mod; its routes: ../../box/test/test_outside.py."""
import json

import pytest

from lib_world import Lib, needs_c

pytestmark = needs_c
UNKNOWN, NONE, THERE = range(3)
OK = (200, "")
SIX_DOWN = 4106


@pytest.fixture
def x(tmp_path):
    x = Lib(tmp_path)
    x.project("ONE")
    return x


def port(x, p):
    """The mod says it: (computer, Analog Four, its channel, its gain) as it is answered"""
    return told(x.tell([*b"SR", p]))


def told(msgs):
    got = [m for m in msgs if m[:2] == b"SR"]
    assert got and all(len(m) == 6 and max(m[2:]) < 128 for m in got)
    m = got[-1]
    return m[2] & 1, m[2] >> 1, m[3], m[4] | m[5] << 7


def cmd(x, line):
    """(the page's answer, the words, what the mod is told)"""
    before = len(x.mod.msgs)
    got, log = x.cmd(line)
    x.w.run(50)
    new = [bytes(m) for _, m in x.mod.msgs[before:] if bytes(m[:2]) == b"SR"]
    return got, log, told(new) if new else None


def status(x):
    """The members of the page's status that are these"""
    x.w.run(1500), x.heard()
    text, out = b"", {}
    for m in x.pushed:
        n = m[4]
        assert m[5:5 + n] == b"status"
        at, total = (int.from_bytes(m[k:k + 4], "little") for k in (5 + n, 9 + n))
        text = (text if at else b"") + m[13 + n:]
        if len(text) == total:
            out = json.loads(text)
    return {k: out[k] for k in ("gadget", "mac", "a4") if k in out}


def test_the_mod_is_answered_as_053_starts(x):
    assert port(x, NONE) == port(x, THERE) == (1, 0, 0, SIX_DOWN)


def test_the_computer_is_switched_and_the_status_says_it(x):
    port(x, THERE)
    a4 = {"on": False, "ch": 0, "att": 6}
    assert status(x) == {"gadget": "sidecar", "mac": True, "a4": a4}
    assert cmd(x, "mac=off") == (OK, ["mac: off, the computer only records"], (0, 0, 0, SIX_DOWN))
    assert status(x)["mac"] is False
    assert cmd(x, "mac=on")[2] == (1, 0, 0, SIX_DOWN)
    assert cmd(x, "mac") == (OK, ["mac: on, the computer's OUT plays into the Rytm"], None)


def test_without_a_device_there_is_nothing_to_switch(x):
    port(x, NONE)
    assert status(x) == {"mac": None, "a4": {"on": False, "ch": 0, "att": 6}}
    got, _, sent = cmd(x, "mac=off")
    assert got == (409, "mac: no audio device on USB-C") and sent is None
    assert port(x, THERE)[0] == 1


def test_the_analog_four_is_set_and_kept_for_the_box(x, tmp_path):
    assert cmd(x, "a4=on") == (OK, ["a4: on, channels 0/1 into PRE, 6 dB down"], (1, 1, 0, SIX_DOWN))
    assert cmd(x, "a4ch=2")[2] == (1, 1, 2, SIX_DOWN)
    assert cmd(x, "a4att=0")[2] == (1, 1, 2, 8192)
    assert cmd(x, "a4att=20")[2] == (1, 1, 2, 819)
    port(x, THERE), cmd(x, "mac=off")
    x.project("TWO")
    assert status(x)["a4"] == {"on": True, "ch": 2, "att": 20}
    x.w.run(6000)                                                 # the card has it
    x = Lib(tmp_path)
    assert port(x, THERE) == (1, 1, 2, 819)                       # the computer's switch is not kept, as in 0.5.3


@pytest.mark.parametrize("line", ["a4=2", "a4=", "a4ch=7", "a4ch=-1", "a4ch=", "a4att=61", "a4att=6dB", "mac=", "mac=maybe"])
def test_what_is_not_a_setting_is_refused_and_changes_nothing(x, line):
    before = port(x, THERE)
    (code, words), _, sent = cmd(x, line)
    assert code == 409 and words.startswith(line.partition("=")[0] + "=") and sent is None
    assert port(x, THERE) == before


def test_a_message_that_is_not_the_mods_is_not_taken(x):
    assert cmd(x, "a4x=1")[0][0] == cmd(x, "macro=on")[0][0] == 400
    assert not [m for m in x.tell(b"SR") if m[:2] == b"SR"]

