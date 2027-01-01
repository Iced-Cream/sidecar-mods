# SPDX-License-Identifier: GPL-3.0-or-later
"""The list that knob A opens on the Rytm's SRC page (services/library/bank_list.h), the test in the mod's place (its half:
../../box/test/test_bank_list.py): the keys and turns of golden/bank_list.script on every machine that has one, each picture compared
with the one 0.5.3's own code drew for them (golden/bank_list.txt, src_page_oracle.cpp); and what comes of them: the row that YES
sends, the files of the card put into rows, presets added, a row and a file heard."""
from pathlib import Path

import pytest

from lib_world import needs_c
from test_library_pages import SIDECAR_CODE
from test_rec_page import Page
from test_chop_page import off
import test_src_page as src
from test_src_page import BLOBS, FOLDERS, write

pytestmark = needs_c
HERE = Path(__file__).with_name("golden")
SCRIPT = [line.split() for line in open(HERE / "bank_list.script") if line[0] not in "#\n"]
GOLDEN = {n: bytes.fromhex(h) for n, h in map(str.split, open(HERE / "bank_list.txt"))} if (HERE / "bank_list.txt").exists() else {}
MACHINES = [int(a[0], 16) for what, *a in SCRIPT if what == "machine"]   # the first: GRANULAR, which comes again last
LEFT, RIGHT, UP, DOWN, YES, NO = range(0x40, 0x46)
GRAN, WT, DSPS, JUNO, FM = 0x38, 0x28, 0x20, 0x08, 0x48


class Listed(src.Src):
    def __init__(self, card, machine, **kw):
        self.shared, self.flag, self.vals = card / "Expander" / "shared", machine, [0] * 16
        write(self.shared)
        Page.__init__(self, card, machine=BLOBS[machine], **kw)
        self.open(SIDECAR_CODE)
        self.indexed()
        for what, *a in SCRIPT:
            if what == "row":
                said = self.pool(f"pool={a[0]}:replace:{a[1]}:/shared/{FOLDERS[a[0]]}/{a[2]}:force")
                assert "ERR" not in said, said
        self.w.run(500)
        self.rytm([machine] + [0x7F] * 7)
        self.press("NO")
        assert self.closed()

    def pb(self, *b, ms=60):
        """A message of the mod's half: what Library says meanwhile."""
        return [m for m in self.tell(bytes([*b"PB", *b]), ms=ms) if m[:2] in (b"PB", b"PW")]

    def loud(self, ms):
        start = self.pi.heard_frames(self.w.port)
        self.w.run(ms)
        return max(max(map(abs, ch), default=0) for ch in self.pi.heard(self.w.port, start)[:2])

    def key(self, code, down=1, ms=60):
        return super().key(code) if isinstance(code, str) else self.pb(3, code, down, ms=ms)

    def list(self, p=0, files=0):
        v, f = self.vals[p]
        return self.pb(0, 0, self.flag, p, v, f, files)

    def do(self, what, *a):
        if what == "list":
            return self.list(int(a[0]), int(a[1]))
        if what == "files":
            return self.key(YES, 2)
        if what == "key":
            return self.key(int(a[0], 16), int(a[1]))
        if what == "knob":
            return self.pb(2, 7 if a[0] == "7" else 0, 64 + int(a[1]), int(a[2]), ms=200)
        if what == "close":
            return self.pb(1, int(a[0]))
        super().do(what, *a)


def part(machine):
    at = None
    for what, *a in SCRIPT:
        at = int(a[0], 16) if what == "machine" else at
        if at == machine and what != "machine":
            yield what, a


@pytest.mark.parametrize("machine", MACHINES[1:], ids=[f"{m:02x}" for m in MACHINES[1:]])
def test_every_picture_is_0_5_3s(tmp_path, machine):
    x, bad = Listed(tmp_path, machine), {}
    for what, a in part(machine):
        if what != "show":
            x.do(what, *a)
            continue
        left = off(GOLDEN[a[0]], x.shot())
        if left:
            bad[a[0]] = (len(left), left[:6])
    assert not bad
    if machine == GRAN:                                           # closed: the voice has the box's row again, and shows it
        assert not {y for _, y in off(GOLDEN["gran_before"], x.shot()) if y < 9 or y in range(26, 56)}


def ready(tmp_path, machine, vals, **kw):
    x = Listed(tmp_path, machine, **kw)
    x.set(vals)
    x.w.run(1500)
    return x


def test_yes_sends_the_row_and_no_sends_nothing(tmp_path):
    x = ready(tmp_path, GRAN, ["1", *["64"] * 7, *["0"] * 8])
    x.list()
    x.key(DOWN)
    assert x.pb(1, 1) == [bytes([*b"PW", 0, 0, 0, 2, 1])], "A002 on BD's P1, on the steps held if any are"
    x.list()
    x.key(RIGHT, 2), x.key(DOWN)
    assert x.pb(1, 0) == [], "NO"
    x.list()
    x.key(RIGHT, 2), x.key(DOWN)
    assert x.pb(1, 1) == [bytes([*b"PW", 0, 0, 16, 2, 1])], "B002"
    x.list()
    x.key(UP, 2)
    assert x.pb(1, 1) == [bytes([*b"PW", 0, 0, 0, 0, 1])], "OFF"


@pytest.mark.parametrize("machine, p, at, want", [(WT, 12, "2.16", (12, 16, 3)), (DSPS, 10, "1", (10, 0, 2)), (JUNO, 0, "20", (0, 0, 21))])
def test_the_value_goes_to_the_knob_it_was_opened_on(tmp_path, machine, p, at, want):
    vals = ["1", *["64"] * 7, *["0"] * 8]
    vals[p] = at
    x = ready(tmp_path, machine, vals)
    x.list(p)
    x.key(DOWN)
    assert x.pb(1, 1) == [bytes([*b"PW", 0, *want, 1])]


def test_the_list_closes_as_its_page_goes(tmp_path):
    x = ready(tmp_path, GRAN, ["1", *["64"] * 7, *["0"] * 8])
    x.list()
    assert x.tell(b"PX\x7f\0", ms=100) == []
    assert x.pb(1, 1) == [], "nothing is open"


def test_a_file_of_the_card_goes_into_the_row(tmp_path):
    x = ready(tmp_path, GRAN, ["1", *["64"] * 7, *["0"] * 8])
    x.list()
    x.key(DOWN), x.key(DOWN)
    assert x.row("smp", "A003")[4] == ""
    assert x.key(YES, 2) == [b"PB\0\x01"], "the files: YES and NO are the list's"
    x.w.run(500)
    x.key(DOWN), x.key(DOWN), x.key(RIGHT)                        # MULTISAMPLE
    x.w.run(500)
    x.key(DOWN)
    assert x.key(YES) == [b"PB\0\0"]
    x.w.run(500)
    assert x.row("smp", "A003")[4] == "low"
    assert x.pb(1, 1) == [bytes([*b"PW", 0, 0, 0, 3, 1])]


def test_a_preset_goes_into_the_projects_list(tmp_path):
    x = ready(tmp_path, FM, ["30", *["64"] * 7, *["0"] * 8])
    x.list()
    x.key(YES, 2)
    x.w.run(300)
    x.key(YES), x.key(DOWN), x.key(YES)
    x.w.run(300)
    assert x.pb(1, 1) == [bytes([*b"PW", 0, 0, 0, 1, 1])], "the second of the list that it has made"


def test_a_row_the_cursor_rests_on_is_heard(tmp_path):
    x = ready(tmp_path, GRAN, ["1", *["64"] * 7, *["0"] * 8])
    x.w.run(1500)
    p1 = lambda: x.pi.param(x.w.port, x.voice, 0)
    was = p1()
    assert x.loud(300) == 0
    x.list()
    assert x.loud(1500) == 0, "not the one it opened on"
    x.key(DOWN)
    assert x.loud(1500) > 0.001
    x.w.run(1000)
    assert p1() == was and x.loud(300) == 0, "once, and the box's knob stands"


def test_a_file_is_heard_while_yes_is_held(tmp_path):
    x = ready(tmp_path, GRAN, ["0", *["64"] * 7, *["0"] * 8], recorder=True)
    x.list(0, 1)
    x.w.run(500)
    x.key(DOWN), x.key(DOWN), x.key(DOWN), x.key(RIGHT)
    x.w.run(3000)
    assert x.loud(200) == 0
    x.key(DOWN), x.key(YES, 2)                                    # long.wav, ten seconds
    at = x.loud(1000)
    assert at > 0.01
    assert x.loud(1000) > 0.01, "it goes on"
    for _ in range(4):
        x.pb(2, 7, 64 - 1, 0, ms=100)
    low = x.loud(1000)
    x.key(YES, 0)
    x.w.run(60)
    assert x.loud(300) == 0, "let go"
    assert 0 < low < at, "knob H: how loud"
    x.key(YES, 2)
    x.w.run(400)
    x.key(NO)                                                     # (on a file, its row would be heard next, by the voice)
    x.w.run(60)
    assert x.loud(300) == 0, "another key ends it"


def test_without_a_recorder_no_file_is_heard(tmp_path):
    x = ready(tmp_path, GRAN, ["0", *["64"] * 7, *["0"] * 8], recorder=False)
    x.list(0, 1)
    x.w.run(500)
    x.key(DOWN), x.key(DOWN), x.key(DOWN), x.key(RIGHT)
    x.w.run(3000)                                                 # (A001, which the voice plays)
    before = x.shot()
    x.key(YES, 2)
    assert off(before, x.shot()) and x.loud(1000) == 0, "NO PREVIEW"
    x.key(YES, 0), x.key(DOWN)
    assert x.key(YES) == [b"PB\0\0"], "and the list goes on"
