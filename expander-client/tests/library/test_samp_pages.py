# SPDX-License-Identifier: GPL-3.0-or-later
"""The SAMPLE and AUTO pages on the box's screen (services/library/samp_page.h): upstream's drawing against 0.5.3's own pictures
(golden/pages.txt, pages_oracle.cpp), and what their keys and knobs do to the sampler and the auto sampler."""
import pytest
import test_blobs_run as t

from lib_world import needs_c
from test_autosamp import CANCELLED, Auto, notes
from test_library_pages import SIDECAR_CODE, Pages, same
from test_rec_page import Page
from test_recorder import AMP
from test_sampler import DONE, IDLE, RECORDING

pytestmark = needs_c
SAMPLE = 11
A, B, C, D, E, F, G, H = range(8)
MULTI = 0x30


class Both(Pages, Auto):
    def __init__(self, card, **kw):
        Page.__init__(self, card, **kw)
        self.open(SIDECAR_CODE)

    def quiet(self):
        """No sound comes in, and the levels have fallen."""
        self.pi.input(self.w.port, 0, 0, 0)
        self.w.run(5000)

    def knobs(self, *turns):
        """(knob, counts), each a while after the last: a slow turn."""
        for e, n in turns:
            self.turn(e, n, 400)


@pytest.fixture
def x(tmp_path):
    return Both(tmp_path)


def test_sample_is_0_5_3s_page(x):
    x.quiet()
    x.open(SAMPLE)
    tempo = [(84, 128, 48, 55)]                                   # upstream's box had sent no clock
    same(x.picture(), "sample", but=tempo)
    x.set("src:main", "start:thr:-24", "len:8", "slices:grid:8")
    same(x.picture(), "sample-thr", but=tempo)
    x.set("src:voice:3", "start:play", "len:0", "slices:off")
    same(x.picture(), "sample-voice", but=tempo)
    x.set("src:track:6", "start:bar", "slices:grid:16")
    same(x.picture(), "sample-track", but=tempo)


def test_its_knobs_are_the_samplers_settings(x):
    x.quiet()
    x.open(SAMPLE)
    x.knobs((A, 4), (B, 4), (C, 4), (D, 4))
    s = x.until(lambda s: s["samp"]["src"] == 1)["samp"]
    assert (s["src"], s["start"], s["slices"], s["grid"]) == (1, 1, 2, 8) and s["bars"] >= 1
    x.w.box.send("PAGE_INPUT", kind=1, code=16, value=0)          # FUNC held: the threshold
    x.knobs((B, 6))
    x.w.box.send("PAGE_INPUT", kind=0, code=16, value=0)
    assert x.until(lambda s: s["samp"]["thr"] != -30)["samp"]["thr"] == -24
    for _ in range(3):
        x.knobs((A, -20))
    assert x.until(lambda s: s["samp"]["src"] == 0)["samp"]["src"] == 0   # it stops at the list's end


def test_yes_takes_a_sample_and_says_its_row(x):
    x.open(SAMPLE)
    x.w.run(300)
    heard = x.rows(34, 48)
    x.quiet()
    assert sum(map(int.bit_count, heard)) > sum(map(int.bit_count, x.rows(34, 48)))   # its level
    x.pi.input(x.w.port, 0, 9600, AMP)
    before = x.rows(48, 55)
    x.key("YES", 1000)
    assert x.now() and x.samp(RECORDING)
    x.key("YES")
    s, _ = x.whole()
    assert s["row"] == "A001" and x.rows(48, 55) != before        # TAKE -> A001 ..
    x.key("YES", 500)
    x.key("PUSH A")                                               # given up
    assert x.samp(IDLE) and not (x.shared / "Samples" / "ONE" / "SMP_002.wav").exists()


def test_its_keys_again_show_auto_and_then_sample(x):
    x.open(SAMPLE)
    sample = x.picture()
    x.open(SAMPLE)
    auto = x.picture()
    assert auto != sample and not x.closed()
    x.open(SAMPLE)
    assert x.picture()[:16 * 30] == sample[:16 * 30] and not x.closed()
    x.press("RIGHT")                                              # its neighbour
    assert x.picture() == auto
    x.press("LEFT", "LEFT", "LEFT")                               # SCOPE between them
    assert x.leds() is not None                                   # REC


def test_auto_is_0_5_3s_page(x):
    x.quiet()
    x.open(SAMPLE), x.open(SAMPLE)
    name = [(40, 78, 0, 9)]                                       # the title bar's: beside the dots
    same(x.picture(), "auto-fm", but=name)
    x.plan("src:juno:10", "notes:c2:c5:3", "vel:60,120", "rr:2", "hold:12000", "loop:off")
    same(x.picture(), "auto-juno", but=name)
    x.plan("src:voice:3", "loop:on", "tail:1000")
    same(x.picture(), "auto-voice", but=name)
    x.plan("src:track:4")
    same(x.picture(), "auto-track", but=name)
    x.plan("src:ext:dev:5:l")
    same(x.picture(), "auto-ext", but=name)
    x.plan("notes:0:127:1", "vel:20,40,60,120")
    same(x.picture(), "auto-many", but=name)


def test_its_knobs_and_pushes_are_the_plan(x):
    x.quiet()
    x.open(SAMPLE), x.open(SAMPLE)
    x.knobs((A, 4), (B, 4), (C, 12), (D, -36), (E, 24), (F, 4), (G, 4), (H, -10))
    said = x.pool("asamp")
    assert "src juno:" in said and "notes 48..60 " in said and " 2 vel, 2 rr, hold 500 ms" in said and "loop on" in said, said
    x.press("PUSH E", "PUSH H")
    said = x.pool("asamp")
    assert "loop off" in said and "tail 4000 ms" in said
    x.pi.midi_plug(3, "SYNTH")                                    # EXT begins with the device that is there
    x.w.run(50)
    for _ in range(4):
        x.knobs((A, 4))
    assert "midi DEV ch 1, in L+R" in x.pool("asamp")
    x.press("PUSH B")
    assert "in L" in x.pool("asamp").split("ch 1, ")[1] and "L+R" not in x.pool("asamp")


def finished(x, name):
    x.plan("src:juno:3", "notes:48:60:12", "vel:100", "hold:1500", "tail:1000", "loop:off", f"name:{name}")
    x.open(SAMPLE), x.open(SAMPLE)
    plan = x.picture()
    x.key("YES")
    assert x.spare == 0
    x.tick(1500)
    assert x.picture() != plan and x.pool("asamp").split()[1] == "taking"
    return plan


def test_yes_runs_the_plan_and_no_cancels_it(x):
    plan = finished(x, "gone")
    x.press("NO")
    assert x.asamp(CANCELLED) and not x.closed()
    x.quiet()
    assert x.picture() == plan
    x.press("NO")
    assert x.closed()


def test_a_finished_instrument_is_heard_on_a_multisample_track(tmp_path):
    x = Both(tmp_path, machine="MULTISAMPLE")
    finished(x, "pad")
    assert x.asamp(3, 4)["error"] == ""
    x.quiet()
    done = x.picture()
    assert [r[4] for r in x.bank("inst", "A")["rows"]] == ["/shared/MULTISAMPLE/pad/pad.sfz"]
    x.key("YES")                                                  # no track has the machine, as far as the box has said
    said = x.rows(55, 64)
    assert said != done[16 * 55:]
    x.w.run(2000)
    assert x.picture() == done
    x.rytm([MULTI] + [0x7F] * 7)

    def loud(ms):
        """The loudest that MULTISAMPLE plays, on the box's outputs."""
        start = x.pi.heard_frames(x.w.port)
        x.w.run(ms)
        return max(max(map(abs, ch), default=0) for ch in x.pi.heard(x.w.port, start)[:2])
    assert loud(200) == 0
    x.key("YES", 10)
    playing = loud(700)
    assert playing > 0.01 and x.rows(55, 64) != done[16 * 55:]    # PLAYING...
    x.w.run(3000)
    assert loud(200) == 0 and x.picture() == done
    # the track's own knobs are as they were: no instrument there, so its trig is silent
    t.trig(x.w, x.voice, 60, 100)
    assert loud(500) == 0
    x.press("PUSH A")                                             # the plan again
    assert x.picture() != done
