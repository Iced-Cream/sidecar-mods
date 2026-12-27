# SPDX-License-Identifier: GPL-3.0-or-later
"""The touchscreen app beside the services that fill its pages, as the client mod starts them (requests 12 to 15), on the
expander runtime itself: a finger on the simulated display, the line its key makes, what the service does with it, and the
page that shows it. What a view holds is compared with upstream's elsewhere (../play/check_touch.py, ...). Run by
`make test-display` in ../../services."""
import os
from pathlib import Path

import pytest

import test_loop
import test_runtime
from sim.box import Mod, ModReq
from test_blobs_run import NAME, UNITY, item
from test_runtime import CODEC, DISPLAY, LINE, SHOW, K, colours, lib

BUILD = Path(os.environ["DISPLAY_EXB"]).parent
PLAY, MODULATION = 12, 13
NAMES = {PLAY: "PLAY", MODULATION: "MODULATION", DISPLAY: "DISPLAY"}
SEQ, PAT, INSERTS, SONG, MASTER, MORPH, XY = 4, 5, 9, 10, 19, 20, 22


class Bench(test_runtime.Bench):
    names = NAMES

    def others(self):
        """More of the mod's: (items, requests, invites), and the mods before it."""
        return [], [], None, []

    routes = None                                               # and their sound's way

    def __init__(self, card, voices=(0x48,)):
        self.size = (800, 480)
        lib().rt_test_loop_display(*self.size, 60), lib().rt_test_loop_full(64 << 20)   # with every service
        self.sim = test_loop.Sim()
        self.pi = test_loop.LoopPi(self.sim, 1, split=True, card=card)
        link = test_loop.Link(self.sim, CODEC)
        self.pi.attach(link)
        blobs = [(K.BLOB, n, (BUILD / f"{n.lower()}.exb").read_bytes(), 1) for n in self.names.values()]
        items, requests, invites, before = self.others()
        self.mods = [Mod(4, items=blobs + items, requests=[ModReq(r, [], control=n) for r, n in self.names.items()] + requests, invites=invites, routes=self.routes)]
        self.box = test_loop.Box(self.sim, CODEC, link, box_id=0x2000, profile=self.profile(None),
                                 mods=[test_loop.thru_mod()] + before + self.mods, seed=20)
        self.box.boot()
        assert self.sim.until(lambda: all(r in self.mods[0].grants for r in self.names), 200_000), [i.code for i in self.mods[0].items]
        self.sim.run(300)
        if PLAY in self.names:
            self.tell(PLAY, 0x33, 1, *voices, *[0x7F] * (12 - len(voices)))
        self.send(SHOW, 1, 0)
        self.sim.run(300)

    def tell(self, service, *data, ms=50):
        self.box.send("MSG", inst=self.mods[0].grants[service].control, stamp=CODEC.const["NONE14"], data=bytes(data))
        self.sim.run(ms)

    def ask(self, service, line, ms=200):
        """The service's answer to a line from the mod."""
        n = len(self.mods[0].msgs)
        self.tell(service, LINE, 1, *line.encode(), ms=ms)
        return [bytes(m[2:]).decode() for _, m in self.mods[0].msgs[n:] if m[0] == LINE][-1]


@pytest.fixture
def bench(tmp_path):
    made = []

    def make(**kw):
        made.append(Bench(tmp_path, **kw))
        return made[-1]

    yield make
    for b in made:
        assert b["long"] == b["ended"] == 0
        b.pi.close()
    lib().rt_test_loop_display(0, 0, 0), lib().rt_test_loop_full(0)


def test_a_finger_sets_a_note_and_both_sides_take_it_back(bench):
    b = bench()
    empty = b.page(SEQ, 1500)
    b.ask(PLAY, "seq=track:1:on")
    b.sim.run(1500)
    track = b.picture()
    assert track != empty
    said = b.lines()
    b.tap(200, 200)                                             # the grid, step 9
    b.sim.run(1500)
    note = b.picture()
    assert note != track and b.lines() == said                  # the line went to Play, none to the mod
    b.tap(590, 455)                                             # UNDO on the display
    b.sim.run(4000)
    undone = b.picture()
    assert undone not in (note, track)                          # (REDO is lit now)
    b.tap(665, 455)                                             # REDO
    b.sim.run(4000)
    assert b.picture() != undone
    assert "undo T1 (0 left)" in b.ask(PLAY, "seqed=undo:0")
    b.sim.run(4000)
    assert b.picture() == undone


def test_the_play_head_moves_and_a_take_is_armed_with_a_finger(bench):
    b = bench()
    b.ask(PLAY, "seq=track:1:on")
    b.page(SEQ, 1500)
    b.box.send("TRANSPORT", stamp=CODEC.const["NONE14"], state=1, starts=1, tempo=1200)
    seen = set()
    for step in range(12):
        if step % 4 == 0:
            b.box.send("CLOCK", stamp=CODEC.const["NONE14"], step=step)
        b.sim.run(125)
        seen.add(tuple(b.picture()))
    assert len(seen) > 8
    b.box.send("TRANSPORT", stamp=CODEC.const["NONE14"], state=0, starts=1, tempo=1200)
    idle = b.page(SONG, 1500)
    b.tap(40, 455)                                              # ARM
    b.sim.run(500)
    assert b.picture() != idle and "arming take-001" in b.ask(PLAY, "song")


def pattern(number, trigs):
    """The Rytm's stock dump of a pattern: {track: steps}, a record of 13101 bytes packed in sevens with its sum."""
    rec = bytearray(13101)
    rec[3] = 5
    for t in range(13):
        at = 4 + 641 * t
        bits = sum(1 << (895 - 14 * (s - 1) - 13) for s in trigs.get(t + 1, ()))
        rec[at:at + 112] = bits.to_bytes(112, "big")
        rec[at + 0x70:at + 0x130] = b"\xff" * 192
        rec[at + 0x235], rec[at + 0x277] = 16, 2
    for k in range(72):
        rec[0x2091 + 66 * k:0x2093 + 66 * k] = b"\xff\xff"
    packed = bytearray()
    for i in range(0, len(rec), 7):
        seven = rec[i:i + 7]
        packed += bytes([sum((b >> 7) << (6 - k) for k, b in enumerate(seven))]) + bytes(b & 127 for b in seven)
    size = 10 + len(packed) + 5
    return (bytes([0xF0, 0, 0x20, 0x3C, 7, 0, 0x54, 1, 1, number]) + packed +
            bytes([sum(packed) >> 7 & 127, sum(packed) & 127, size - 10 >> 7, size - 10 & 127, 0xF7]))


def test_the_rytm_s_own_pattern_is_asked_for_and_shown(bench):
    b = bench()
    b.tell(PLAY, 0x2D, 1, 2, 3, 127, 0, 3, 127, 127)            # pattern 4 plays
    assert not b.pi.own
    waits = b.page(PAT, 300)
    assert [m for _, m in b.pi.own] == [bytes([0xF0, 0, 0x20, 0x3C, 7, 0, 0x64, 1, 1, 3, 0, 0, 0, 5, 0xF7])]
    dump = pattern(3, {1: (1, 5, 9, 13), 3: (5, 13)})
    assert len(dump) == 14988
    for at in range(0, len(dump), 600):
        lib().plat_host_link_put(0, dump[at:at + 600], len(dump[at:at + 600]))
        b.sim.run(1)
    b.sim.run(1500)
    shown = b.picture()
    assert sum(x != y for x, y in zip(waits, shown)) > 2000 and len(b.pi.own) == 1


def test_the_rytm_s_track_and_trig_turns_the_display_to_seq(bench):
    b = bench()
    b.ask(PLAY, "seq=track:1:on")
    home = b.page(0, 1500)
    b.tell(PLAY, 0x30, 1, 0x10, 1, 0, ms=1500)                  # TRK + TRIG of track 1
    assert b.picture() != home
    b.sim.run(4000)
    assert b.picture() == b.page(SEQ, 1500)


def test_a_display_made_again_gets_every_view_again(bench):
    b = bench()
    b.ask(PLAY, "seq=track:1:on")
    b.ask(PLAY, "seqed=add:0:4:60:0:100:96")
    b.sim.run(4000)
    page = b.page(SEQ, 5000)
    b.mods[0].release(DISPLAY)
    b.sim.run(500)
    request = b.mods[0].requests[-1]
    request.on = True
    b.box.ask(b.mods[0], request)
    assert b.sim.until(lambda: DISPLAY in b.mods[0].grants, 20_000)
    b.page(SEQ, 5000)
    assert b.picture() == page


def test_scenes_and_the_fader_with_a_finger(bench):
    b = bench()
    for lock in ("V1:P2:64", "RT2:FRQ:50.5", "S1:F1:100"):
        b.ask(MODULATION, "scene=lock:1:" + lock)
    page = b.page(MORPH, 1500)
    b.tap(75, 100), b.sim.run(300), b.tap(180, 200), b.sim.run(1500)          # A, then scene 4: that end of the fader
    assert "A 4 B 0" in b.ask(MODULATION, "scene")
    given = b.picture()
    assert given != page
    b.tap(400, 431), b.sim.run(1500)                                          # the fader, somewhere past its middle
    said = b.ask(MODULATION, "scene")
    assert 8192 < int(said.split("fader ")[1].split()[0]) < 13000, said
    b.tap(676, 157), b.sim.run(1500)                                          # DEL of the second lock
    assert "S1 2 locks" in b.ask(MODULATION, "scene")
    two = b.picture()
    b.ask(MODULATION, "scene=lock:1:S1:F1:20")
    b.sim.run(1500)
    assert b.picture() != two                                                 # what another changes shows too


def test_the_pad_follows_a_finger(bench):
    b = bench()
    b.ask(MODULATION, "xy=set:x:1:V1:P2:100")
    b.page(XY, 1500)
    b.tap(200, 250), b.sim.run(500)
    said = b.ask(MODULATION, "xy")
    assert "idle 0 0" not in said and "X1 V1:P2 +100" in said


class Sound(Bench):
    """With a sine on the Rytm's track SD, through its TRACK OUT and the MASTER."""
    def others(self):
        def blob(name, file, version):
            return K.BLOB, name, (BUILD / f"{file}.exb").read_bytes(), version
        return ([item("sine"), blob("TRACK OUT", "trackout", 3), blob("MASTER", "master", 1)],
                [ModReq(1, [[NAME["sine"], 1, 1]]), ModReq(19, [["TRACK OUT", 1, 1]]), ModReq(47, [["MASTER", 1, 1]])], None, [])

    @staticmethod
    def routes(g):
        if not all(r in g and sum(g[r].counts) for r in (1, 19, 47)):
            return {}
        v, out, mst = (g[r].handles(0)[0] for r in (1, 19, 47))
        return {**{c: ((1, v, c), (1, out, c), UNITY) for c in (0, 1)}, **{2 + c: ((1, out, 1 + c), (1, mst, c), UNITY) for c in (0, 1)},
                **{4 + c: ((1, mst, c), (0, c, 0), UNITY) for c in (0, 1)}}

    def note(self):
        self.box.send("TRIG", inst=self.mods[0].grants[1].handles(0)[0], stamp=CODEC.const["NONE14"], note=69, velocity=100, n=0, param=[], value=[])

    def out(self, route):
        self.box.send("PARAM", inst=self.mods[0].grants[19].handles(0)[0], stamp=CODEC.const["NONE14"], first=0, n=4,
                      value=[100 << 7, 64 << 7, 64 << 7, 1 + route])
        self.sim.run(300)


def test_inserts_with_a_finger(bench):
    b = bench()
    page = b.page(INSERTS, 800)
    said = b.lines()
    b.tap(200, 138), b.sim.run(800)                                           # A's TYPE of voice 1: the next one
    assert b.lines() == said                                                  # the line went to Modulation, none to the mod
    assert "V1 FILTER/OFF" in b.ask(MODULATION, "ins=V1:B:off")
    one = b.picture()
    assert one != page
    b.ask(MODULATION, "ins=V1:A:p1:3"), b.sim.run(500)
    assert b.picture() != one                                                 # what another changes shows too
    assert "not for a voice" in b.ask(MODULATION, "ins=V1:A:type:HALO")
    n = len(b.mods[0].msgs)
    b.tap(94, 403), b.sim.run(300)                                            # OUT: no machine of Sidecar's there
    assert not [m for _, m in b.mods[0].msgs[n:] if bytes(m[:2]) == b"IV"]


def test_master_with_a_finger(bench):
    b = bench()
    page = b.page(MASTER, 800)
    b.tap(100, 140), b.sim.run(800)                                           # slot 1's TYPE
    assert "1 FILTER" in b.ask(MODULATION, "mfx=src:ret")
    one = b.picture()
    assert one != page
    b.tap(100, 88), b.sim.run(800)                                            # ON
    assert "BYPASS" in b.ask(MODULATION, "mfx=src:ret") and b.picture() != one


def test_the_meters_move_with_the_sound_and_out_is_told_to_the_mod(tmp_path):
    lib().rt_test_machine()
    b = Sound(tmp_path)
    try:
        grants = b.mods[0].grants
        assert b.sim.until(lambda: all(r in grants and sum(grants[r].counts) for r in (1, 19, 47)), 5000), [i.code for i in b.mods[0].items]
        b.tell(MODULATION, *b"IG", 19), b.tell(MODULATION, *b"IG", 47)            # what the mod says of what it was granted
        b.out(1)                                                              # PRE
        b.tell(MODULATION, *b"LK", 1), b.page(INSERTS, 1000)                     # SD's voice
        b.ask(MODULATION, "mfx=1:type:SAT")                                  # (a master with no effect has no meters)
        for page in (INSERTS, MASTER):
            still = b.page(page, 1000)
            b.sim.run(500)
            assert b.picture() == still
            b.note(), b.sim.run(250)
            assert b.picture() != still
            b.sim.run(4000)
            assert b.picture() == still
        b.page(INSERTS, 1000)
        n = len(b.mods[0].msgs)
        b.tap(94, 403), b.sim.run(300)                                        # OUT: PRE to POST
        assert [bytes(m) for _, m in b.mods[0].msgs[n:] if bytes(m[:2]) == b"IV"] == [bytes([*b"IV", 2, 0, 2])]
    finally:
        b.pi.close(), lib().rt_test_loop_display(0, 0, 0), lib().rt_test_loop_full(0)
