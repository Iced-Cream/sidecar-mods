# SPDX-License-Identifier: GPL-3.0-or-later
"""The REC page on the box's screen: upstream's page (upstream/core/ui/page_rec.cpp) in the Library service
(services/library/rec_page.cpp) with the recorder behind it. The box is the model of expander-core's screen stack; keys and
turns go in as the box sends them, and a take they make is on the card."""
import pytest

from lib_world import KEYS, LIBRARY, NONE, RECORDER, needs_c
from test_recorder import Rec, check
from test_screen import RYTM, Glass

pytestmark = needs_c
A, B, C, D = range(4)
BLUE, ORANGE = 47, 52                                             # the Rytm's palette: recorded, not recorded
HEAD, MARK, METERS, FOOT = (0, 8), (12, 26), (31, 42), (56, 64)   # rows


class Page(Rec):
    def __init__(self, card, **kw):
        super().__init__(card, screen=RYTM, **kw)
        self.glass = Glass(self.w)
        self.seen = len(self.w.box.page_msgs)
        self.tell(b"PO\x07")
        assert self.wants() == [1]
        self.glass.top(self.library)
        self.w.run(300)

    def wants(self):
        """What the service asked of the box's stack since the last call: 1 open, 0 close."""
        new, self.seen = self.w.box.page_msgs[self.seen:], len(self.w.box.page_msgs)
        return [m.open for _, m in new if m.name == "PAGE_WANT" and m.inst == self.library]

    def key(self, name, ms=200):
        k = KEYS.index(name)
        self.w.box.send("PAGE_INPUT", kind=1, code=k, value=0)
        self.w.box.send("PAGE_INPUT", kind=0, code=k, value=0)
        self.w.run(ms)

    def turn(self, e, counts, ms=200):
        self.w.box.send("PAGE_INPUT", kind=2, code=e, value=64 + counts)
        self.w.run(ms)

    def rows(self, y0, y1):
        self.glass.take()
        return bytes(self.glass.px[16 * y0:16 * y1])

    def leds(self):
        """The colours the mod has now, None: its own."""
        got = [bytes(m) for _, m in self.mod.msgs if m[0] == 0x34]
        return list(got[-1][3:]) if got and got[-1][2] else None

    def mask(self):
        bits = self.glass.keys[0] + bytes(16)
        return {n for k, n in enumerate(KEYS) if bits[k >> 3] >> (k & 7) & 1}


@pytest.fixture
def x(tmp_path):
    return Page(tmp_path)


def test_the_page_is_drawn_takes_its_keys_and_lights_the_trig_keys(x):
    for part in (HEAD, MARK, METERS, FOOT):
        assert any(x.rows(*part)), part
    assert x.mask() == {n for n in KEYS if n not in ("PLAY", "PUSH E", "PUSH F", "PUSH G", "PUSH H")}
    assert x.leds() == [ORANGE] * 8 + [BLUE] + [ORANGE] * 2 + [0] * 5          # MASTER alone, as the recorder starts


def test_no_closes_it_and_the_box_can(x):
    x.key("NO")
    assert x.wants() == [0]
    x.glass.top(NONE)
    x.w.run(200)
    assert x.leds() is None
    n = len(x.w.box.page_msgs)
    x.w.run(500)
    assert len(x.w.box.page_msgs) == n                            # closed, it draws nothing
    x.tell(b"PO\x07")
    x.glass.top(x.library)
    x.w.run(300)
    assert x.leds()[8] == BLUE and any(x.rows(*HEAD))
    x.tell(b"PO\x07")                                             # its key again: out
    assert x.wants()[-1] == 0


def test_yes_makes_a_take_of_the_channels_the_trig_keys_chose(x):
    for k in ("T1", "T9", "T11"):                                 # BD and IN R, no MASTER
        x.key(k)
    assert x.leds() == [BLUE] + [ORANGE] * 9 + [BLUE] + [0] * 5
    idle = x.rows(*FOOT)
    x.key("YES", 1200)
    assert x.now()["rec"]["state"] == 2 and x.rows(*FOOT) != idle
    x.key("T2")                                                   # not while it records
    assert x.leds()[1] == ORANGE
    x.key("YES")
    take = x.state(0)["take"]
    assert x.files(take) == ["03_BD.wav", "12_IN_R.wav"]
    check(x.takes / take / "03_BD.wav", (2,)), check(x.takes / take / "12_IN_R.wav", (11,))


def test_a_arms_and_disarms(x):
    x.key("PUSH A", 400)
    assert x.now()["rec"]["state"] == 1
    x.key("PUSH A", 400)
    assert x.now()["rec"]["state"] == 0
    x.turn(A, 8, 600)
    assert x.now()["rec"]["state"] == 1
    x.play(True)
    x.w.run(500)
    x.play(False)
    assert x.state(1)["take"] == "one_take-001"
    x.turn(A, -8, 600)
    assert x.now()["rec"]["state"] == 0


def test_b_c_and_d_play_a_take_choose_it_and_its_level(x):
    for _ in range(2):
        x.take(1500)
    x.w.run(600)
    level = x.now()["play"]["level"]
    x.turn(D, 3, 600)
    assert x.now()["play"]["level"] == level + 3
    x.key("PUSH B", 600)
    s = x.until(lambda s: s["play"]["state"] == 2)["play"]
    assert s["take"] == "one_take-002"
    assert any(x.rows(25, 30))                                    # the bar with the playhead
    x.key("PUSH B", 400)
    assert x.until(lambda s: s["play"]["state"] == 1)
    second = x.rows(12, 19)
    x.turn(C, 8, 600)                                             # to the right: the one before
    assert x.now()["play"]["take"] == "one_take-001"
    assert x.rows(12, 19) != second                               # its number is in the name the page has room for


def test_the_meters_move_with_the_box_and_only_while_the_page_shows(x):
    loud = x.rows(*METERS)
    x.pi.input(x.w.port, 0, 1, 0.0)
    x.w.run(4000)
    assert sum(b.bit_count() for b in loud) > sum(b.bit_count() for b in x.rows(*METERS))
    x.pi.input(x.w.port, 0, 397, 0.8)
    x.w.run(500)
    assert x.rows(*METERS) != bytes(16 * (METERS[1] - METERS[0]))


def test_without_a_recorder_the_page_says_so(tmp_path):
    x = Page(tmp_path, recorder=False)
    x.key("YES", 400)
    assert any(x.rows(*FOOT)) and x.mod.grants.get(RECORDER) is None and x.mod.grants[LIBRARY]
    x.key("NO")
    assert x.wants() == [0]


def test_no_call_is_refused_and_no_step_muted(x):
    before = x.w.pi.inst()["calls_refused"]                       # (services try calls from their loading: not these)
    x.key("YES", 500), x.key("YES", 500), x.turn(D, 1)
    assert x.w.pi.inst()["calls_refused"] == before and x.w.pi.inst()["steps_muted"] == 0
