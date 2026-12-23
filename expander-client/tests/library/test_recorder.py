# SPDX-License-Identifier: GPL-3.0-or-later
"""The multitrack recorder: LIBRARY's part (services/library/recorder.h) and the RECORDER service, on the runtime's streams.
The box sends clicks on one channel; each of RECORDER's inputs has them at a gain of its own, so a file tells which it is."""
import json
import struct
from pathlib import Path

import pytest

from lib_world import LIBRARY, PORT_GAIN, RECORDER, Lib, needs_c, world

pytestmark = needs_c
PERIOD, AMP = 397, 0.8                                            # frames between two clicks
READY = "off: the Rytm's Sidecar has not started the recorder"
EPOCH = 1792238400                                                # 2026-10-17 12:00 UTC


def sources():
    """upstream core/rec/rec_names.cpp: (id, name, the inputs)"""
    out = [(0, "MASTER", (0, 1))]
    out += [(i + 1, n, (i,)) for i, n in enumerate("MAIN_L MAIN_R BD SD RS-CP BT LT MT-HT CH-OH CY-CB IN_L IN_R".split())]
    out += [(13 + i, f"VOICE{i + 1}", (12 + i,)) for i in range(8)]
    out += [(21, "FX1", (20, 21)), (22, "FX2", (22, 23)), (23, "PRE", (24, 25)), (24, "POST", (26, 27))]
    return out


def wav(path):
    """(channels, bits, frames as tuples of floats)"""
    b = path.read_bytes()
    assert b[:4] == b"RIFF" and b[8:12] == b"WAVE" and struct.unpack_from("<I", b, 4)[0] == len(b) - 8
    _, ch, rate, _, _, bits = struct.unpack_from("<HHIIHH", b, 20)
    assert rate == 48000 and b[504:508] == b"data" and struct.unpack_from("<I", b, 508)[0] == len(b) - 512
    w, full = bits // 8, float(1 << bits - 1)
    v = [int.from_bytes(b[k:k + w], "little", signed=True) / full for k in range(512, len(b), w)]
    return ch, bits, list(zip(*[v[c::ch] for c in range(ch)]))


def clicks(frames, c=0):
    return [(i, f[c]) for i, f in enumerate(frames) if f[c]]


def check(path, ports, bits=24, eps=2e-4):
    """A file has every click of its inputs, no frame lost or doubled; back come its frames and where the first click is."""
    ch, b, frames = wav(path)
    assert (ch, b) == (len(ports), bits)
    for c, p in enumerate(ports):
        at = clicks(frames, c)
        assert len(at) > 20 and all(y[0] - x[0] == PERIOD for x, y in zip(at, at[1:])), path
        assert all(v == pytest.approx(AMP * PORT_GAIN(p) / world.UNITY, abs=eps) for _, v in at), (path, p)
    return len(frames), at[0][0]


class Rec(Lib):
    def __init__(self, card, **kw):
        super().__init__(card, **{"recorder": True, **kw})
        self.project("ONE")
        self.pi.input(self.w.port, 0, PERIOD, AMP)
        self.indexed()
        self.takes = Path(card) / "Expander" / "shared" / "Recordings"
        self.status = {}
        self.w.run(600)
        self.now()

    def said(self, what):
        """A command's words in the log."""
        (code, words), log = self.cmd(what)
        assert code == 200, words
        return log[-1]

    def refused(self, what):
        (code, words), _ = self.cmd(what)
        assert code == 409
        return words.split(": ", 1)[1]

    def now(self):
        """The page's status, with the last that came."""
        self.heard()
        text, news, self.pushed = b"", self.pushed, []
        for m in news:
            if m[0] == LIBRARY and m[5:5 + m[4]] == b"status":
                at, total = struct.unpack_from("<II", m, 5 + m[4])
                text = (text if at else b"") + m[13 + m[4]:]
                if len(text) == total:
                    self.status.update(json.loads(text))
        return self.status

    def until(self, what, ms=4000):
        self.w.run(550)                                           # (the page is told twice a second)
        for _ in range(ms // 50):
            self.w.run(50)
            if what(self.now()):
                return self.status
        raise AssertionError(self.status)

    def state(self, n, ms=4000):
        return self.until(lambda s: s["rec"]["state"] == n, ms)["rec"]

    def folders(self):
        return sorted(p.name for p in self.takes.iterdir()) if self.takes.exists() else []

    def files(self, take):
        return sorted(p.name for p in (self.takes / take).iterdir())

    def take(self, ms=300):
        """A take by hand; its name."""
        self.said("rec=start")
        self.w.run(ms)
        self.said("rec=stop")
        return self.state(0)["take"]

    def time(self, tz=60):
        assert json.loads(self.to("q", f"POST /time\nepoch={EPOCH}&tz={tz}")[0][12:]) == {"ok": True}


@pytest.fixture
def x(tmp_path):
    return Rec(tmp_path)


def test_everything_at_once_each_file_its_source_all_from_one_frame(x):
    x.said("rec=ch:all")
    take = x.take(1000)
    assert take == "one_take-001"
    assert x.files(take) == [f"{i:02}_{n}.wav" for i, n, _ in sources()]
    got = {check(x.takes / take / f"{i:02}_{n}.wav", ports) for i, n, ports in sources()}
    assert len(got) == 1 and got.pop()[0] > 40000                 # as long, and the clicks on the same frame
    s = x.status["rec"]
    assert s["drops"] == s["silence"] == 0 and s["error"] == "" and len(s["peak"]) == 25


def test_a_library_that_starts_after_the_project_came_in_records_too(x):
    """EXB_EV_PROJECT goes to who is there; a box that first sends the blob has a Library seconds later (seen with a Rytm
    in the emulator: no take until a project was loaded)."""
    x.mod.release(LIBRARY)
    x.w.run(500)
    x.mod.set_counts(LIBRARY, [])
    x.w.run(500)
    x.library = x.mod.grants[LIBRARY].control
    x.indexed()                                                   # it read the card, and no project was loaded since
    take = x.take()
    assert take == "one_take-001" and x.files(take) == ["00_MASTER.wav"]
    check(x.takes / take / "00_MASTER.wav", (0, 1))


def test_play_and_stop_start_and_end_an_armed_take(x):
    x.said("rec=arm")
    x.w.run(400)
    s = x.now()["rec"]
    assert (s["state"], s["arm"], s["ready"]) == (1, 1, 1) and not x.folders()
    x.play(True)
    x.w.run(500)
    assert x.now()["rec"]["state"] == 2 and x.status["rec"]["peak"][0] in range(100, 1000)
    x.play(False)
    s = x.state(1)                                                # armed again
    assert s["arm"] == 1 and s["take"] == "one_take-001"
    n, _ = check(x.takes / "one_take-001" / "00_MASTER.wav", (0, 1))
    assert 480 * 48 <= n <= 580 * 48
    x.play(True)
    x.w.run(300)
    x.play(False)
    assert x.state(1)["take"] == "one_take-002"
    x.said("rec=stop")
    assert x.state(0)["arm"] == 0
    x.play(True)
    x.w.run(500)
    assert x.folders() == ["one_take-001", "one_take-002"]


def test_a_stop_and_a_play_close_together_lose_no_take(x):
    x.said("rec=arm")
    for _ in range(3):
        x.play(True)
        x.w.run(250)
        x.play(False)
    x.play(True)
    x.w.run(400)
    x.said("rec=stop")
    x.state(0)
    assert len(x.folders()) == 4
    for f in x.folders():
        check(x.takes / f / "00_MASTER.wav", (0, 1))


def test_a_very_short_take_is_whole_and_plays(x):
    """It is over before its files are there: what RECORDER held is written all the same."""
    x.said("rec=ch:all")
    for ms in (20, 40, 80):
        take = x.take(ms)
        got = {len(wav(x.takes / take / f)[2]) for f in x.files(take)}
        assert len(x.files(take)) == 25 and len(got) == 1 and got.pop() > 0
        x.w.run(600)
        x.said("play=start")
        x.w.run(1000)
        assert x.now()["play"]["state"] == 1 and x.status["play"]["error"] == ""


def test_the_names_as_upstreams(x):
    assert x.take() == "one_take-001"
    x.time()
    assert [x.take(), x.take()] == ["one_2026-10-17_1300", "one_2026-10-17_1300_2"]
    x.said("rec=name:jam-1")
    assert x.take() == "jam-1_2026-10-17_1300"
    assert "name jam-1" in x.said("rec")
    assert x.refused("rec=name:no/slash") == "name: 1..24 of A-Z a-z 0-9 _ - (or none: the project's name)"
    got = {e["n"]: e["t"] for e in x.get("/fs/ls?path=/Recordings")[1]["entries"]}
    assert got["jam-1_2026-10-17_1300"] == "2026-10-17 13:00"
    assert x.to("q", "POST /time\nepoch=12&tz=0")[0][4:6] == (400).to_bytes(2, "little")


def test_a_name_on_the_card_already_is_not_used_again(tmp_path):
    (tmp_path / "Expander" / "shared" / "Recordings" / "one_take-007").mkdir(parents=True)
    x = Rec(tmp_path)
    assert x.take() == "one_take-008"


def test_the_channels_and_the_bits(x):
    x.said("rec=ch:master,bd,voice2")
    x.said("rec=bits:16")
    x.w.run(600)
    s = x.now()["rec"]
    assert s["ch"] == [0, 3, 14] and s["bits"] == 16 and s["needKBps"] == 4 * 2 * 48000 >> 10
    take = x.take()
    assert x.files(take) == ["00_MASTER.wav", "03_BD.wav", "14_VOICE2.wav"]
    assert len({check(x.takes / take / f, p, 16) for f, p in (("00_MASTER.wav", (0, 1)), ("03_BD.wav", (2,)), ("14_VOICE2.wav", (13,)))}) == 1
    assert x.refused("rec=bits:20") == "bits: 16 or 24"
    assert x.refused("rec=ch:master,kazoo") == 'unknown channel "kazoo"'
    x.said("rec=ch:none")
    assert x.refused("rec=start") == "no channel selected"
    assert x.refused("rec=what").startswith("rec=start|stop|arm|")


def test_a_voice_on_pre_or_post_is_in_both_sides_and_the_fx_return_has_its_name(x):
    x.tell([ord("R"), ord("V"), 0b10, 1, 1])                      # voices 2 and 8
    x.said("rec=ch:in_l,in_r,voice1,voice2,voice8")
    take = x.take()
    assert x.files(take) == ["11_FX_L.wav", "12_FX_R.wav", "13_VOICE1.wav", "14_VOICE2.wav", "20_VOICE8.wav"]
    for f, p in (("13_VOICE1", (12,)), ("14_VOICE2", (13, 29)), ("20_VOICE8", (19, 35))):
        check(x.takes / take / f"{f}.wav", p)


def test_what_the_mod_says_during_a_take_counts_for_the_next(x):
    x.said("rec=ch:in_l,voice1")
    x.said("rec=start")
    x.w.run(200)
    x.tell([ord("R"), ord("V"), 1, 0, 1])
    x.said("rec=stop")
    first = x.state(0)["take"]
    second = x.take()
    assert (x.files(first), x.files(second)) == (["11_IN_L.wav", "13_VOICE1.wav"], ["11_FX_L.wav", "13_VOICE1.wav"])
    assert [wav(x.takes / t / "13_VOICE1.wav")[0] for t in (first, second)] == [1, 2]


def test_what_is_refused_while_it_records(x):
    x.said("rec=start")
    x.w.run(200)
    assert x.refused("rec=start") == "a take is running"
    assert x.refused("rec=ch:bd") == x.refused("rec=bits:16") == "busy: stop first"
    assert x.refused("play=start") == "a take is recording"
    assert x.refused("rec=del:one_take-001") == "a take is recording: stop first"
    x.said("rec=stop")
    x.state(0)
    assert x.refused("rec=del:nope") == x.refused("play=start:nope/00") == "no such take"


def test_without_a_recorder_it_says_so(tmp_path):
    x = Rec(tmp_path, recorder=False)
    assert x.now()["rec"]["ready"] == 0
    assert x.refused("rec=start") == x.refused("rec=arm") == READY


def test_a_recorder_that_goes_ends_the_take_with_an_error(x):
    x.said("rec=start")
    x.w.run(500)
    x.mod.release(RECORDER)
    s = x.state(0, 5000)
    assert s["error"] == "the recorder is not there any more" and s["ready"] == 0
    assert x.refused("rec=start") == READY
    n, _ = check(x.takes / s["take"] / "00_MASTER.wav", (0, 1))   # what was recorded is whole
    assert n > 15000


def test_a_take_being_deleted_does_not_play(x):
    a, b = x.take(), x.take()
    x.w.run(600)
    x.tell(f"PCrec=del:{b}".encode(), ms=0)
    for _ in range(20):
        x.tell(b"PCplay=start", ms=10)
    x.w.run(1000)
    s = x.now()["play"]
    assert x.folders() == [a] and (s["take"], s["error"], s["takes"]) == (a, "", 1)


def test_a_take_is_deleted_whole(x):
    a, b = x.take(), x.take()
    x.said("play=start")
    x.w.run(400)
    assert x.now()["play"]["state"] == 2 and x.status["play"]["take"] == b
    x.said(f"rec=del:{b}")
    x.w.run(1500)
    assert x.folders() == [a]
    s = x.now()["play"]
    assert (s["take"], s["takes"], s["state"], x.status["rec"]["error"]) == (a, 1, 1, "")


def heard(x, ms, since=None):
    start = x.pi.heard_frames(x.w.port) if since is None else since
    x.w.run(ms)
    return list(zip(*x.pi.heard(x.w.port, start)))


def test_a_take_plays_as_it_was_recorded(x):
    x.said("rec=ch:master,bd")
    take = x.take(1000)
    x.w.run(600)
    s = x.now()["play"]
    assert (s["state"], s["take"], s["ch"], s["chs"], s["takes"], s["takeI"]) == (1, take, "MASTER", 2, 1, 0) and s["lenMs"] in range(990, 1100)
    x.pi.input(x.w.port, 0, 0, 0)
    x.said("play=level:127")
    start = x.pi.heard_frames(x.w.port)
    x.said("play=start")
    out = heard(x, 2500, start)
    want = wav(x.takes / take / "00_MASTER.wav")[2]
    a, b = clicks(out), clicks(want)
    assert len(a) in (len(b), len(b) - 1)                         # (one of them can be in the first frames of the fade)
    lead = a[-1][0] - b[-1][0]
    assert all(i - lead == j for (i, _), (j, _) in zip(a[::-1], b[::-1]))
    assert all(out[i][c] == pytest.approx(want[i - lead][c], abs=1e-4) for i, _ in a[3:] for c in (0, 1))
    s = x.now()["play"]
    assert (s["state"], s["posMs"], s["underruns"], s["error"]) == (1, 0, 0, "")
    x.said(f"play=start:{take}/03")                               # a mono file is on both sides
    out = heard(x, 600)
    assert x.now()["play"]["ch"] == "BD"
    assert len(clicks(out)) > 10 and all(p == q for p, q in out)
    g = 0.25 * AMP * PORT_GAIN(2) / world.UNITY
    x.said("play=level:64")
    loud = max(p for p, _ in heard(x, 200))
    assert loud == pytest.approx(g * (64 / 63.5) ** 2, rel=0.01)


def test_pause_another_channel_and_stop(x):
    x.said("rec=ch:master,bd")
    take = x.take(1500)
    x.w.run(600)
    x.said(f"play=toggle:{take}")
    x.w.run(700)
    x.said(f"play=toggle:{take}")
    x.w.run(600)
    s = x.now()["play"]
    at = s["posMs"]
    assert s["state"] == 1 and 300 < at < 800
    x.w.run(1000)
    assert x.now()["play"]["posMs"] == at
    x.said(f"play=toggle:{take}")
    x.w.run(300)
    x.said("play=ch:1")
    x.w.run(700)
    s = x.now()["play"]
    assert (s["state"], s["ch"], s["chI"]) == (2, "BD", 1) and at + 200 < s["posMs"] < at + 1100
    x.said("play=stop")
    s = x.until(lambda s: s["play"]["state"] == 1)["play"]
    assert s["posMs"] == 0 and s["error"] == ""


def test_a_channel_changed_while_paused_goes_on_from_the_same_frame(x):
    x.said("rec=ch:master,bd")
    take = x.take(1500)
    x.w.run(600)
    x.pi.input(x.w.port, 0, 0, 0)
    x.said("play=level:127")
    x.said("play=start")
    x.w.run(700)
    x.said("play=pause")
    x.w.run(600)
    at = x.now()["play"]["posMs"]
    x.said("play=ch:1")
    x.w.run(600)
    s = x.now()["play"]
    assert (s["state"], s["ch"]) == (1, "BD") and s["posMs"] == at
    start = x.pi.heard_frames(x.w.port)
    x.said("play=start")
    out = heard(x, 1800, start)
    n, _ = check(x.takes / take / "03_BD.wav", (2,))
    rest = n // 48 - at
    a = clicks(out)
    assert (a[-1][0] - a[0][0]) / 48 == pytest.approx(rest, abs=PERIOD / 48 * 2 + 10)


def test_a_take_ends_the_playback(x):
    x.take(1500)
    x.w.run(600)
    x.said("play=start")
    x.w.run(400)
    assert x.now()["play"]["state"] == 2
    x.said("rec=start")
    x.w.run(700)
    assert x.now()["play"]["state"] == 1 and x.status["rec"]["state"] == 2
    x.said("rec=stop")
    x.state(0)
    assert x.folders() == ["one_take-001", "one_take-002"]


def test_takes_are_not_hashed_until_a_row_has_one(x):
    take = x.take()
    x.w.run(1500)
    said = x.indexed()
    assert "0 to hash" in said
    x.cmd(f"pool=smp:add:A:/Recordings/{take}/00_MASTER.wav")
    x.w.run(1000)
    rows = x.get("/pool?l=smp&b=0")[1]["bank"]["rows"]
    assert [r[4] for r in rows] == [f"/Recordings/{take}/00_MASTER.wav"]
    assert x.row("smp", "A%03d" % rows[0][0] if isinstance(rows[0][0], int) else rows[0][0])[1] == 1   # EXACT


def test_the_page_hears_nothing_new_while_nothing_happens(x):
    x.w.run(1000)
    x.now()
    x.w.run(3000)
    assert not x.heard() and not x.pushed
