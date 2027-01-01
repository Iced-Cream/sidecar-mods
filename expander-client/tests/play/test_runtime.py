# SPDX-License-Identifier: GPL-3.0-or-later
"""The Play service on the expander runtime itself (its C runtime on the host, over its simulated wire), with a folder as
the card: a SONG take from arming to the file. The rest of SONG is check_song.py's, over a stand-in for the runtime. And the FILL page beside the Library
service, whose rows it names. Run by `make test-play` in ../../services, with an expander-runtime checkout's tests/ on the path."""
import json
import os
import wave
from pathlib import Path

import world
from sim.box import Mod, ModReq
from test_blobs_run import running
from test_screen import RYTM, Glass
from world import CODEC

os.environ.setdefault("PLAT_HOST_MEMORY", "256")                  # MB, the simulated expander's: LIBRARY asks for more than a test's usual 16
BLOB = Path(os.environ["PLAY_EXB"])
NONE = CODEC.const["NONE14"]
CLOCK, RECORDS, STREAMS, FILES, SAMPLES, SCREEN, WEB, NOTES = 1, 2, 3, 4, 5, 6, 8, 10


class World:
    def __init__(self, card):
        mod = Mod(3, items=[(CODEC.kind.BLOB, "PLAY", BLOB.read_bytes(), 1)], requests=[ModReq(12, [], control="PLAY")])
        self.w = running(mod, services=(CLOCK, RECORDS, FILES, SCREEN, WEB, NOTES), card_dir=card)
        self.mod = self.w.box.mods[0]
        self.play = self.mod.grants[12].control
        assert self.play != NONE

    def say(self, *data, ms=0):
        self.w.box.send("MSG", inst=self.play, stamp=NONE, data=bytes(data))
        self.w.run(ms)

    def line(self, text, ms=300):
        """What the service answers to a console line once the time is over."""
        self.say(0x60, 1, *text.encode(), ms=ms)
        self.say(0x60, 1, *b"song", ms=100)
        return [bytes(m[2:]).decode() for _, m in self.mod.msgs if m[0] == 0x60][-1]

    def transport(self, state):
        self.w.box.send("TRANSPORT", stamp=NONE, state=state, starts=1, tempo=1200)


def test_a_take_is_a_file_in_the_mod_s_folder(tmp_path):
    s = World(tmp_path)
    s.say(0x35, 1)
    s.say(0x64, 1, 1, *b"SONG TEST")
    s.say(0x2D, 1, 2, 0, 127, 0, 0, ms=500)
    assert "arming take-001" in s.line("song=arm", 8000)
    s.transport(1)
    folder = tmp_path / "Expander/boxes/00001000/00010003/songs/SONG TEST"
    for step in range(64):                                                 # eight seconds at 120 BPM
        if step % 16 == 0:                                                 # a mark a bar, as the box sends them
            s.w.box.send("CLOCK", stamp=NONE, step=step)
        s.w.run(125)
        if step == 40:                                                     # the journal is on the card while it plays
            assert [p.name for p in folder.iterdir()] == ["take-001.jsonl"]
    s.transport(0)
    s.w.run(3000)
    assert "saved take-001.json" in s.line("song")
    assert [p.name for p in folder.iterdir()] == ["take-001.json"]
    take = json.loads((folder / "take-001.json").read_text())
    assert take["format"] == "sidecar-song" and take["project"] == "SONG TEST"
    (t0, a, _), (t1, b, stop) = take["events"]
    assert (t0, a, b) == (0, "play", "stop") and abs(t1 - 64 * 96) <= 2 and abs(stop["ms"] - 8000) <= 2
    assert "loaded take-001" in s.line("song=load:take-001", 1000)
    assert s.w.pi.inst()["calls_refused"] == s.w.pi.inst()["steps_muted"] == 0


def test_the_fill_page_has_the_rows_of_library(tmp_path, monkeypatch):
    f = tmp_path / "Expander/shared/Samples/KICK.wav"
    f.parent.mkdir(parents=True)
    with wave.open(str(f), "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(48000), w.writeframes(bytes(4800))
    plain = world.make_profile
    monkeypatch.setattr(world, "make_profile", lambda *a, **k: plain(*a, **k, screen=RYTM))
    blobs = [(CODEC.kind.BLOB, "PLAY", BLOB.read_bytes(), 1),
             (CODEC.kind.BLOB, "LIBRARY", BLOB.with_name("library.exb").read_bytes(), 1)]
    mod = Mod(3, items=blobs, requests=[ModReq(12, [], control="PLAY"), ModReq(14, [], control="LIBRARY")])
    w = running(mod, services=(CLOCK, RECORDS, STREAMS, FILES, SAMPLES, SCREEN, WEB, NOTES), card_dir=tmp_path)
    w.screen = RYTM
    glass, (play, library) = Glass(w), (w.box.mods[0].grants[r].control for r in (12, 14))

    def tell(inst, *data, ms=100):
        w.box.send("MSG", inst=inst, stamp=NONE, data=bytes(data))
        w.run(ms)

    def opened(track=0):                                                  # its FROM is the pool's first row
        glass.top(NONE)
        w.run(50)
        tell(play, 0x49, 1, 2, 1)                                         # (another track first: the page starts again)
        tell(play, 0x49, 1, 1, 16)
        tell(play, 0x49, 1, 2, track)
        tell(play, 0x49, 1, 1, 16)
        glass.top(play)
        w.run(500)
        glass.take()
        return [bytes(glass.px[y * 16:y * 16 + 16]) for y in range(19, 27)]   # the line of FROM and TRIGS

    w.box.set_project(0x11, "ONE", count=0, why=0)
    w.run(1500)
    tell(play, 0x33, 1, 0x20, *[0x7F] * 11)
    before = opened()
    assert any(any(r) for r in before)
    tell(library, *b"PCpool=smp:set:A001:/shared/Samples/KICK.wav", ms=500)
    assert b"PS\x01" in [bytes(m) for _, m in w.box.mods[0].msgs]
    after = opened()
    assert after != before
    tell(library, *b"PCpool=smp:clear:A001:yes", ms=500)
    assert opened() == before
    assert w.pi.inst()["calls_refused"] == w.pi.inst()["steps_muted"] == 0


def test_modulation_moves_the_midi_machine_s_knobs():
    """Beside the real Modulation: an LFO's and MORPH's values go out as the controller they move, and a note
    starts the LFO again."""
    blobs = [(CODEC.kind.BLOB, "PLAY", BLOB.read_bytes(), 1),
             (CODEC.kind.BLOB, "MODULATION", BLOB.with_name("modulation.exb").read_bytes(), 1)]
    mod = Mod(3, items=blobs, requests=[ModReq(12, [], control="PLAY"), ModReq(13, [], control="MODULATION")])
    w = running(mod, services=(CLOCK, RECORDS, FILES, SCREEN, WEB, NOTES))
    play, modulation = (w.box.mods[0].grants[r].control for r in (12, 13))

    def tell(inst, *data, ms=100):
        mark = len(w.box.mods[0].msgs)
        w.box.send("MSG", inst=inst, stamp=NONE, data=bytes(data))
        w.run(ms)
        return [bytes(m[2:]) for _, m in w.box.mods[0].msgs[mark:] if m[0] == 0x4F]   # for the Rytm's MIDI OUT

    words = [32, 0, 0, 0, 0, 0, 0, 0, 10, 0, 0, 0, 75, 0, 0, 0]               # DIN, VAL1 10 on controller 74
    block = [x for v in words for x in (v, 0)]
    track, voice, val1 = 2, 7, 1 << 11 | 7 << 5 | 8
    tell(play, 0x33, 1, *[0x7F] * 12, 0, 1 << track)
    tell(play, 0x43, 1, track, *block)
    tell(modulation, *b"ML", 0, val1 & 255, val1 >> 8, 50 * 128 & 255, 50 * 128 >> 8)
    got = tell(modulation, *b"MA", 0, 255)
    assert [m[1:] for m in got if m[1:2] == bytes([74])][-1:] == [bytes([74, 50])], got   # the fader at A
    got = tell(modulation, *b"MF", 16383 & 255, 16383 >> 8, 1)
    assert [m[1:] for m in got if m[1:2] == bytes([74])][-1:] == [bytes([74, 10])], got   # at the other end: the box's
    got = []
    for m in ((0, 0, 4), (0, 1, 48), (0, 3, 1), (0, 4, 32)):                  # SQR, one a few seconds, on TRIG, a depth
        got += tell(modulation, *b"LS", *m)
    got += tell(modulation, *b"LT", 0, val1 & 255, val1 >> 8)
    for _ in range(200):                                                      # until its second half
        if got and got[-1][1] == 74 and got[-1][2] == 0:
            break
        got += tell(modulation, *b"LS", 0, 3, 1, ms=20)
    assert got[-1][1:] == bytes([74, 0]), got
    got = tell(play, 0x44, 1, track, 60, 100, 0, *block, ms=40)
    assert got[-1][1:] == bytes([74, 42]), got                                # the note began it again
    assert w.pi.inst()["calls_refused"] == w.pi.inst()["steps_muted"] == 0
