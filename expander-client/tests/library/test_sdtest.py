# SPDX-License-Identifier: GPL-3.0-or-later
"""The card's speed test (services/library/sdtest.h): LIBRARY writes and RECORDER reads, as the recorder and the voices do."""
import pytest

from lib_world import LIBRARY, needs_c
from test_recorder import Rec

pytestmark = needs_c
KEYS = {"state", "progress", "phase", "have", "level", "voices", "voicesRec", "writeMBps", "readMBps", "rand32Iops", "rand32P99Ms",
        "rand32MaxMs", "mixedMaxMs", "verdict"}


class Card(Rec):
    def __init__(self, card, free=1000):
        super().__init__(card)
        self.pi.board(0, card_free_mb=free, card_mb=30000)


@pytest.fixture
def x(tmp_path):
    return Card(tmp_path)


def files(x):
    return {p.name: p.stat().st_size for p in x.takes.parent.glob("mods/*/sdtest*")}


def over(x, state="done"):
    return x.until(lambda s: s["sdtest"]["state"] == state, 90000)["sdtest"]


def test_it_runs_is_judged_and_is_known_after_a_restart(x, tmp_path):
    assert x.said("sdtest") == "sdtest: not run yet (sdtest=start)"
    assert x.said("sdtest=start:1") == "sdtest: running (sdtest=cancel stops it)"
    s = x.until(lambda s: s["sdtest"]["phase"] == "random reads", 20000)["sdtest"]
    assert set(s) == KEYS and s["state"] == "running" and 65 <= s["progress"] < 80 and not s["have"]
    assert files(x) == {"sdtest.wav": 512 + (1 << 20)}
    assert x.refused("sdtest=start:1") == "already running"
    s = over(x)
    assert s["have"] and s["progress"] == 100 and s["writeMBps"] > 0 and s["readMBps"] > 0
    assert s["rand32Iops"] and s["rand32P99Ms"] <= s["rand32MaxMs"] <= s["mixedMaxMs"] + 20 and s["verdict"]
    assert set(files(x)) == {"sdtest.txt"}                             # the test's own files are gone
    assert x.said("sdtest").endswith(s["verdict"])

    y = Card(tmp_path)
    t = y.until(lambda s: s["sdtest"]["have"])["sdtest"]
    assert t["state"] == "idle" and {k: t[k] for k in KEYS - {"state", "progress", "phase"}} == {k: s[k] for k in KEYS - {"state", "progress", "phase"}}


def test_cancelled_it_leaves_nothing_and_can_start_again(x):
    x.said("sdtest=start:1")
    x.until(lambda s: s["sdtest"]["phase"] == "random reads", 20000)
    assert x.said("sdtest=cancel") == "sdtest: cancelled"
    assert not over(x, "cancelled")["have"] and not files(x)
    assert x.said("sdtest=start:1") == "sdtest: running (sdtest=cancel stops it)"


def test_what_is_refused(x):
    x.play(True)
    x.w.run(100)
    assert "sdtest=start! runs it anyway" in x.refused("sdtest=start:1")
    assert x.said("sdtest=start!:1") == "sdtest: running (sdtest=cancel stops it)"
    assert x.refused("sdtest=start!:900") == x.refused("sdtest=start!:x") == "a file of 1 to 256 MB"
    assert x.refused("sdtest=now") == "start, start! or cancel"
    assert x.said("sdtest=cancel") == "sdtest: cancelled"


def test_a_take_in_progress_is_not_disturbed(x):
    x.said("rec=start")
    x.w.run(300)
    assert "sdtest=start! runs it anyway" in x.refused("sdtest=start")


def test_it_needs_room_on_the_card(tmp_path):
    assert Card(tmp_path, free=100).refused("sdtest=start") == "only 100 MB free (128 MB needed)"
