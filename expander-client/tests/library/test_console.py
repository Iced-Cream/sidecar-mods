# SPDX-License-Identifier: GPL-3.0-or-later
"""The web page's console at Play and Modulation, over the page's own channel (../../web/README.md): the lines reach the
service, the answer goes to the log and what did nothing is refused."""
import json

import pytest

from lib_world import MODULATION, NONE, PLAY, Lib, needs_c

pytestmark = needs_c


@pytest.fixture
def x(tmp_path):
    x = Lib(tmp_path, modulation=True, play=True)
    x.project("ONE")
    before = x.w.pi.inst()["calls_refused"]                       # (Library's, as it starts)
    yield x
    pi = x.w.pi.inst()
    assert pi["calls_refused"] == before and pi["steps_muted"] == 0


def ok(x, line, to):
    """The line is taken; what the log says of it."""
    (code, why), log = x.cmd(line, to)
    assert (code, why) == (200, ""), line
    return "\n".join(log)


def test_both_say_what_they_take_when_a_page_opens_or_asks(x):
    for to, name, some in ((PLAY, "Play", {"seq", "arp", "song"}), (MODULATION, "Modulation", {"xy", "scene", "learn"})):
        opened = [m for m in x.hello if m[0] == to]
        assert opened and opened[-1][3:4] == b"h"
        hello = json.loads(opened[-1][4:])
        assert hello["name"] == name and some <= set(hello["commands"])
        assert x.to("q", "", to=to)[0][4:] == opened[-1][4:]


def test_every_command_they_name_is_taken(x):
    for to in (PLAY, MODULATION):
        for word in json.loads([m for m in x.hello if m[0] == to][-1][4:])["commands"]:
            line = {"seq": "seq=quant:1", "seqed": "seqed=show:0"}.get(word, word if word in ("arp", "midim", "song", "xy", "scene", "learn", "lfo", "killfx") else f"{word}=nothing")
            (code, _), _ = x.cmd(line, to)
            assert code != 400, line


def test_play_takes_the_sequencer_s_and_the_arpeggiator_s_lines(x):
    assert "track 1 step 1: 1 notes" in ok(x, "seq=step:1:1:60:100", PLAY)
    assert "track 1 step 1: 2 notes" in ok(x, "seq=step:1:1:64:100", PLAY)   # the first one was kept
    said = ok(x, "arp=2:mode=1,spd=2", PLAY)
    assert said.startswith("arp 2: ")
    code = said.rpartition("code ")[2]
    assert ok(x, "arp", PLAY).rpartition("tracks")[2].split()[1] == code != "0"
    assert ok(x, "song", PLAY).startswith("song: ")


def test_modulation_takes_the_pad_s_and_the_scenes_lines(x):
    assert "scene: A 1 B 2 fader 8192" in ok(x, "scene=ab:1:2", MODULATION) + ok(x, "scene=fader:8192", MODULATION)
    ok(x, "scene=lock:1:V1:P1:50", MODULATION)
    assert "S1 1 lock" in ok(x, "scene", MODULATION)
    ok(x, "xy=set:x:1:V1:P1:50", MODULATION)
    assert ok(x, "xy=pos:8192:0", MODULATION) == ""             # it comes with every move of a finger: no answer
    said = ok(x, "xy", MODULATION)
    assert "touch 8192 0" in said and "X1 V1:P1 +50" in said
    ok(x, "xy=up", MODULATION)
    assert "touch" not in ok(x, "xy", MODULATION)


def test_the_box_has_what_the_page_set(x):
    ok(x, "scene=ab:3:4", MODULATION)
    x.w.box.send("MSG", inst=x.mod.grants[MODULATION].control, stamp=NONE, data=b"MG")
    x.w.run(100)
    assert [m[2:4] for _, m in x.mod.msgs if m[:2] == b"MG"][-1] == bytes([2, 3])


def test_what_they_cannot_do_is_refused(x):
    (code, why), log = x.cmd("scene=ab:1", MODULATION)
    assert code == 409 and why.startswith('scene: cannot "scene=ab:1"') and log
    (code, why), _ = x.cmd("scene=ab:1:2", MODULATION)          # and the next one is not
    assert (code, why) == (200, "")
    assert x.cmd("out=V8:lev:9999", MODULATION)[0][0] == 409
    for to, name in ((PLAY, "Play"), (MODULATION, "Modulation")):
        assert x.cmd("brightness=50", to)[0] == (400, f"not a command of {name}'s")
        assert x.to("q", "GET /nothing", to=to)[0][3:6] == b"r" + (404).to_bytes(2, "little")
    assert x.cmd("seq=" + "1" * 200, PLAY)[0][0] == 413


def test_a_long_answer_is_cut_in_the_middle(x):
    (code, _), log = x.cmd("seq=lock:0:0:0:0", PLAY)
    assert code == 200 and len(log) == 1 and len(log[0]) == 159 and "..." in log[0] and log[0].endswith("-1 off)")
