# SPDX-License-Identifier: GPL-3.0-or-later
"""The touchscreen's pages that the Library fills, as test_services.py has Play's and Modulation's: beside a CHOP, a GRANULAR,
a WAVETABLE, a MULTISAMPLE, a 6-OP FM, a DAISYSP and a LIVE IN on tracks 1 to 7 and the RECORDER, with BOX POOL and a card. Run by `make test-display` in ../../services."""
import ctypes
import math
import os
import struct
from pathlib import Path

import pytest

import test_services
import world
from sim.box import Mod, ModReq
from test_blobs_run import UNITY
from test_runtime import CODEC, DISPLAY, DOWN, K, MOVE, UP, WANTS, lib
from test_screen import RYTM, Glass

CORE = Path(os.environ["CORE_SERVICES_BUILD"])
LIBRARY, RECORDER = 14, 30
NONE = CODEC.const["NONE14"]
READ, BYTES = CODEC.const["INV_READ"], CODEC.const["INV_BYTES"]
MACH, VOICE, REC, SCOPE, STATUS, PROJECT, POOL, CHOP, PRESET, SEDIT, LOOP = 7, 8, 11, 12, 13, 14, 15, 17, 18, 21, 25
SOUND, MAC_OFF, MAC_ON = 1, (87, 307), (254, 307)
TRACKS = (("CHOP", "chop", 0x18), ("GRANULAR", "granular", 0x38), ("WAVETABLE", "wavetable", 0x28), ("MULTISAMPLE", "msamp", 0x30),
          ("6-OP FM", "fm", 0x48), ("DAISYSP", "daisy", 0x10), ("LIVE IN", "livein", 0x78))

LIVE = 6


def wav(pcm, rate=48000):
    data = struct.pack(f"<{len(pcm)}h", *pcm)
    return b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, rate, 2 * rate, 2, 16) + b"data" + struct.pack("<I", len(data)) + data


class Heard(list):
    """The mod's messages; which item a project bundle's patterns and kits are ('I' 'G', box/names.c) is answered: none has one."""
    def __init__(self, bench):
        super().__init__(bench.mods[0].msgs)
        self.bench = bench

    def append(self, m):
        super().append(m)
        if m[1][:2] == b"IG":
            self.bench.box.send("MSG", inst=self.bench.mods[0].grants[LIBRARY].control, stamp=NONE,
                                data=b"IN" + bytes(m[1][2:4]) + struct.pack("<H", 0x7F7F) * 8)


class Bench(test_services.Bench):
    names = {LIBRARY: "LIBRARY", DISPLAY: "DISPLAY"}
    chords = {}                                                   # the instances of a track, where the mod asks for more than one

    def __init__(self, card):
        sounds = card / "Expander/shared/Samples"
        (sounds / "Drums").mkdir(parents=True)
        for k, name in enumerate(("hits", "kick", "snare", "Drums/one")):
            (sounds / f"{name}.wav").write_bytes(wav([int(9000 * math.sin(n * (k + 1) / 30) * (1 - n % 12000 / 12000)) for n in range(48000)]))
        many = card / "Expander/shared/MULTISAMPLE/two"
        many.mkdir(parents=True)
        (many / "two.sfz").write_text("".join(f"<region> sample=../../Samples/{n}.wav lokey={lo} hikey={hi} pitch_keycenter={root}\n"
                                              for n, lo, hi, root in (("kick", 24, 59, 48), ("snare", 60, 96, 72), ("hits", 60, 96, 72))))
        self.card = card
        super().__init__(card)
        self.mods[0].msgs = Heard(self)
        assert self.sim.until(lambda: all(t in self.mods[0].grants for t in (*range(len(TRACKS)), RECORDER)), 20_000)
        self.box.set_project(0x11, "ONE", count=0, why=0)
        self.tell(LIBRARY, *b"PT", 0x18, 0x38, 0x28, 0x48, 0x10, *[0x7F] * 3, 0, 0, 0, 0, 0, 0, 0, 0, 0)
        assert self.sim.until(lambda: self.said("lib").startswith("lib: READY"), 20_000), self.said("lib")
        self.sim.run(500)

    def others(self):
        items = [(K.BLOB, n, (test_services.BUILD / f"{f}.exb").read_bytes(), 1) for n, f, _ in (*TRACKS, ("RECORDER", "recorder", 0))]
        core = Mod(5, items=[(K.BLOB, "BOX POOL", (CORE / "boxpool_small.exb").read_bytes(), 1)], requests=[ModReq(0, [], control="BOX POOL")],
                   invites=lambda g: {0: [(READ | BYTES, NONE)]} if 0 in g else {})
        return (items, [ModReq(t, [[n, self.chords.get(t, 1), self.chords.get(t, 1)]], plays=1) for t, (n, _, _) in enumerate(TRACKS)] + [ModReq(RECORDER, [["RECORDER", 1, 1]])],
                lambda g: {LIBRARY: [(BYTES, NONE)]} if LIBRARY in g else {}, [core])

    @staticmethod
    def routes(g):
        """What clicks() puts on the box's channel 0 is on each of the RECORDER's first inputs, each quieter than the one before."""
        if RECORDER not in g or not sum(g[RECORDER].counts):
            return {}
        r = {10 + p: ((0, 0, 0), (1, g[RECORDER].handles(0)[0], p), UNITY * (24 - p) // 24) for p in range(12)}
        return {**r, **{30 + p: ((0, 0, 0), (1, g[LIVE].group, p), UNITY) for p in range(2)}} if LIVE in g and g[LIVE].group != NONE else r

    def clicks(self, period, amp=0.8, ms=500):
        self.pi.input(0, 0, period, int(amp * 2147483647))
        self.sim.run(ms)

    def said(self, line, ms=100):
        """The Library's answer to a line from the mod."""
        n = len(self.mods[0].msgs)
        self.tell(LIBRARY, *b"PC", *line.encode(), ms=ms)
        return [bytes(m[2:]).decode() for _, m in self.mods[0].msgs[n:] if bytes(m[:2]) == b"PA"][-1]

    def voice(self, track):
        return self.mods[0].grants[track].handles(0)[0]

    def knob(self, track, k, value):
        self.box.send("PARAM", inst=self.voice(track), stamp=NONE, first=k, n=1, value=[value])
        self.sim.run(300)

    def note(self, track, note=60, velocity=100, ms=300):
        self.box.send("TRIG", inst=self.voice(track), stamp=NONE, note=note, velocity=velocity, n=0, param=[], value=[])
        self.sim.run(ms)

    def off(self, track, ms=300):
        self.note(track, velocity=0, ms=ms)

    def select(self, track):
        self.tell(LIBRARY, *b"LK", track)

    def told(self, what):
        """What the mod was told since the last call that begins with these."""
        n, self.seen = getattr(self, "seen", 0), len(self.mods[0].msgs)
        return [bytes(m) for _, m in self.mods[0].msgs[n:] if bytes(m).startswith(what)]

    def tap(self, x, y, ms=1000):
        super().tap(x, y)
        self.sim.run(ms)
        return self.picture()

    def wants_page(self):
        return [m[2] for _, m in self.mods[0].msgs if m[0] == WANTS][-1]

    def slices(self):
        """How many slices CHOP's map has, and where the first begins."""
        said = self.said("chop=map:0")
        return int(said.split(" slices")[0].split()[-1]), int(said.split(" 1:")[1].split("-")[0])


@pytest.fixture
def b(tmp_path):
    os.environ["PLAT_HOST_MEMORY"] = "256"
    made = Bench(tmp_path)
    for line in ("smp:set:A001:/Samples/hits.wav", "smp:set:A002:/Samples/kick.wav", "wt:set:A007:/Samples/snare.wav", "inst:set:A001:/MULTISAMPLE/two/two.sfz"):
        assert made.said("pool=" + line).split(": ")[-1] in ("SET", "READING")
    for track, row in enumerate((1, 2, 2, 1)):
        made.knob(track, 0, row << 7)
    made.sim.run(1500)
    yield made
    assert made["long"] == made["ended"] == 0
    made.pi.close()
    lib().rt_test_loop_display(0, 0, 0), lib().rt_test_loop_full(0)


def test_each_machine_shows_what_it_plays(b):
    seen = []
    for track, page in ((0, CHOP), (1, MACH), (2, MACH), (3, MACH)):
        b.select(track)
        seen.append(b.page(page, 2000))
    assert len(set(map(tuple, seen))) == 4
    b.select(2)
    table = b.page(MACH, 2000)
    b.knob(2, 1, 64 << 7), b.sim.run(500)                       # POS
    moved = b.picture()
    assert moved != table
    b.knob(2, 0, 7 << 7), b.sim.run(1500)                       # a table of the card, which the Library reads itself
    assert b.picture() != moved
    b.knob(2, 0, 2 << 7), b.sim.run(1500)
    assert b.picture() == moved


def machines(b, *who):
    """What plays on tracks 1 to 12: the mod's word, by voice and by track."""
    flags = [*who, *[0x7F] * (12 - len(who))]
    b.tell(LIBRARY, *b"PT", flags[0], flags[1], flags[2], flags[4], flags[5], flags[6], flags[8], flags[10], *[0] * 9, *flags, ms=300)


ALL = [f for _, _, f in TRACKS]


def test_a_granular_shows_its_outline_and_its_grains(b):
    machines(b, *ALL), b.select(1)
    off = b.page(MACH, 2500)
    b.sim.run(1000)
    assert b.picture() == off                                   # nothing moves with no note
    b.knob(1, 0, 1 << 7), b.sim.run(1500)                       # another file: another outline
    other = b.picture()
    b.knob(1, 0, 2 << 7), b.sim.run(1500)
    assert other != off and b.picture() == off
    b.note(1)
    seen = {tuple(b.picture())}
    for _ in range(4):
        b.sim.run(250), seen.add(tuple(b.picture()))
    assert len(seen) == 5 and tuple(off) not in seen            # its grains come and go
    b.off(1, 6000)
    assert b.picture() == off


def test_a_wavetables_frame_moves_as_it_is_heard(b):
    machines(b, *ALL), b.select(2)
    for row in (2, 7):                                          # a built-in table, a file's
        b.knob(2, 0, row << 7), b.knob(2, 1, 0), b.sim.run(1500)
        still = b.page(MACH, 2500)
        b.note(2)
        b.box.send("PARAM", inst=b.voice(2), stamp=NONE, first=1, n=1, value=[127 << 7])
        b.sim.run(1200)
        assert b.picture() != still
        b.knob(2, 1, 0), b.sim.run(1200)
        assert b.picture() == still
        b.off(2)


@pytest.mark.parametrize("page", [MACH, VOICE])
def test_the_keys_that_sound_on_a_multisample(b, page):
    machines(b, *ALL), b.select(3)
    none = b.page(page, 2500)
    b.note(3, 40)
    low = b.picture()
    b.off(3, 1500)
    assert differ(low, none) and not differ(b.picture(), none)
    b.note(3, 72)
    assert differ(b.picture(), none) and differ(b.picture(), low)


def test_nothing_is_asked_of_the_voices_while_no_page_shows_them(b):
    """An ask is answered whether or not anything changed, so what the Library gets a second says whether it asks."""
    machines(b, *ALL), b.select(1)
    b.page(0, 3000)
    b.note(1)                                                   # (grains: a picture 12 times a second, were it asked for)
    quiet = b.picture()
    b.sim.run(1500)
    assert not differ(b.picture()[800 * 40:], quiet[800 * 40:])


def test_status_has_live_ins_level_and_the_voices_loads(b):
    machines(b, *ALL), b.page(STATUS, 3000)
    silent = b.picture()
    b.clicks(48, ms=2500)
    loud = b.picture()
    assert differ(loud, silent)
    b.clicks(48, amp=0.05, ms=2500)
    soft = b.picture()
    assert differ(soft, loud) and differ(soft, silent)
    b.knob(LIVE, 2, 127 << 7), b.sim.run(2500)                  # GATE over it
    assert differ(b.picture(), soft)
    lib().plat_host_calls_take.argtypes = [ctypes.c_uint64]
    idle = b.picture()
    lib().plat_host_calls_take(4000)                            # each process() 4 us
    b.sim.run(4000)
    busy = b.picture()
    lib().plat_host_calls_take(0)
    assert differ(busy, idle)


def test_status_counts_what_the_sequencer_plays_chords_on(tmp_path):
    """A track with four instances: "GRAN x4" in place of its name, and how many there are in a line of its own."""
    os.environ["PLAT_HOST_MEMORY"] = "256"
    seen = []
    for chords in ({}, {1: 4}):
        b = type("Chords", (Bench,), {"chords": chords})(tmp_path / str(len(seen)))
        machines(b, *ALL)
        seen.append(b.page(STATUS, 3000))
        b.pi.close()
    lib().rt_test_loop_display(0, 0, 0), lib().rt_test_loop_full(0)
    assert differ(*seen)


def test_a_row_picked_with_a_finger_is_the_mods_to_set(b):
    b.select(1)
    b.page(MACH, 2000)
    b.tap(615, 440), b.told(b"PW")                              # its list
    b.tap(100, 171)
    assert b.told(b"PW") == [bytes([*b"PW", 1, 0, 0, 1])]       # track 2's first knob: row A001


def test_a_file_is_put_in_the_pool_with_a_finger(b):
    b.page(POOL, 1500)
    b.tap(100, 279), b.tap(100, 279)                            # A003, which is empty: the card
    b.tap(100, 243)
    inside = b.tap(100, 171)
    b.tap(100, 135)  # SAMPLES/, DRUMS/, up again
    assert b.tap(100, 171) == inside
    b.tap(100, 171)                                             # one.wav
    n = len(b.mods[0].msgs)
    b.tell(LIBRARY, *b"PG", 0, 3, 0)
    assert bytes(b.mods[0].msgs[n][1]).endswith(b"one")


def test_a_take_with_a_finger(b):
    b.page(REC, 2500)
    b.tap(460, 210), b.tap(60, 125, 1500)                       # the first track's machine too; REC
    assert "recording" in b.said("rec") and "2 files" in b.said("rec")
    b.tap(60, 125, 2000)                                        # STOP
    assert "idle" in b.said("rec")
    empty = b.picture()
    assert b.tap(180, 52, 1500) != empty                        # TAKES
    takes = list((b.card / "Expander").rglob("*take-001*"))
    assert takes, list((b.card / "Expander").iterdir())


def test_a_preset_is_added_with_a_finger(b):
    built_in = b.page(PRESET, 1500)
    b.tap(480, 440)                                             # ADD: the card's index
    index = b.tap(100, 171)                                     # FACTORY/
    assert index != built_in and b.tap(660, 171) != index       # its first: the list is the project's own from here on
    assert b.page(PRESET, 5000) not in (built_in, index)


def test_slices_with_a_finger(b):
    page = b.page(CHOP, 2000)
    assert b.slices() == (16, 0)
    b.tap(305, 455)                                             # GRID
    assert b.slices() == (32, 0) and b.picture() != page
    b.tap(565, 455)                                             # DEL, the first
    assert b.slices() == (31, 1508)
    b.tap(210, 455)                                             # UNDO
    assert b.slices() == (32, 0)


def test_the_rytms_page_and_the_touchscreen_share_the_outline(b):
    """Both ask CHOP for it, which has one at a time."""
    whole = b.page(CHOP, 2500)
    b.tell(LIBRARY, *b"PO", 34, 0)                              # the Rytm's CHOP page
    b.sim.run(1500)
    assert b.picture() == whole


def test_a_project_is_exported_with_a_finger(b):
    b.page(PROJECT, 1500)
    b.tap(65, 455, 3000)
    assert (b.card / "Expander/shared/Bundles/ONE 001.sidecar.zip").exists()


def test_a_display_made_again_gets_every_page_again(b):
    b.select(3)
    pages = {n: b.page(n, 3000) for n in (MACH, POOL, CHOP, PRESET, REC, PROJECT, LOOP)}
    b.mods[0].release(DISPLAY)
    b.sim.run(500)
    request = next(r for r in b.mods[0].requests if r.req == DISPLAY)
    request.on = True
    b.box.ask(b.mods[0], request)
    assert b.sim.until(lambda: DISPLAY in b.mods[0].grants, 20_000)
    b.page(0, 500)
    assert [n for n, was in pages.items() if b.page(n, 3000) != was] == []


ANALOG, MIDI_FLAG = 0x7F, 0x01
KNOB = [(42 + 88 * k, 137) for k in range(8)]


def word(b, track, flag, machine=0, values=(0,) * 8, ms=1200):
    """The mod's on the selected track, while VOICE shows."""
    b.select(track)
    b.tell(LIBRARY, *b"PK", track, flag, machine, *values, ms=ms)
    return b.picture()


def drag(b, k, up=40):
    x, y = KNOB[k]
    b.finger(DOWN, x, y)
    for d in range(10, up + 1, 10):
        b.finger(MOVE, x, y - d)
    b.finger(UP, x, y - up, ms=500)


def test_voice_shows_the_selected_track(b):
    b.page(VOICE, 1500)
    seen = [word(b, t, flag) for t, (_, _, flag) in enumerate(TRACKS)]
    assert len(set(map(tuple, seen))) == len(TRACKS)
    assert word(b, 4, TRACKS[4][2]) == seen[4]
    b.knob(4, 1, 100 << 7), b.sim.run(500)                      # 6-OP FM's TIM: the service has it, the mod says nothing
    assert b.picture() != seen[4]


def test_voice_shows_the_rytms_own_machine_as_the_mod_tells_it(b):
    b.page(VOICE, 1500)
    values = [100, 64, 30, 12, 50, 60, 70, 80]
    plastic = word(b, 7, ANALOG, 21, values)
    assert word(b, 7, ANALOG, 20, values) != plastic            # its name and labels
    assert word(b, 7, ANALOG, 21, [99, *values[1:]]) != plastic
    assert word(b, 7, ANALOG, 21, values) == plastic
    assert word(b, 7, MIDI_FLAG, 0, values) != plastic
    b.told(b"PW"), drag(b, 1)
    assert not b.told(b"PW")                                    # neither takes a finger


def test_a_knob_turned_with_a_finger_is_the_mods_to_set(b):
    b.page(VOICE, 1500)
    word(b, 4, TRACKS[4][2])
    b.told(b"PW"), drag(b, 1)
    wrote = b.told(b"PW")
    assert len(wrote) > 1 and all(m[:5] == bytes([*b"PW", 4, 1, 0]) for m in wrote)      # its P2; the value is the high half
    assert wrote[-1][5] > 64
    drag(b, 0)                                                  # PAT is a list
    assert not b.told(b"PW")


def test_a_home_tile_opens_its_voice(b):
    b.page(VOICE, 1500)
    fm = word(b, 4, TRACKS[4][2])
    b.page(0, 1500)
    b.tap(305, 300, 1500)                                       # BT, while the Rytm has it selected
    assert b.picture() == fm
    b.page(0, 1500)
    b.tap(130, 300, 1500)                                       # SD: GRANULAR has a page of its own
    assert b.wants_page() == MACH
    word(b, 0, TRACKS[0][2]), b.page(0, 1500)
    b.tap(305, 300, 1500)                                       # BT, while the Rytm has BD: seen, not to be turned
    assert b.picture() == fm
    b.told(b"PW"), drag(b, 1)
    assert not b.told(b"PW")


def test_home_names_the_machines_and_the_project(b):
    b.tell(LIBRARY, *b"PT", 0x18, 0x38, 0x28, 0x48, 0x10, *[0x7F] * 3, 0, 0, 0, 0, 0, 0, 0, 0, 0)
    home = b.page(0, 1500)
    b.tell(LIBRARY, *b"PT", *[0x7F] * 8, 0, 0, 0, 0, 0, 0, 0, 0, 0, ms=1500)
    bare = b.picture()
    assert bare != home
    b.box.set_project(0x12, "TWO", count=0, why=0)
    b.sim.run(1500)
    assert b.picture() != bare


def trace(picture):
    """SCOPE's trace: the places on the line above its middle where it stands up, a group each."""
    at = [x for x in range(8, 690) if picture[800 * 150 + x] >> 11 > 28]
    return [x for k, x in enumerate(at) if not k or x - at[k - 1] > 8]


def test_the_scope_of_the_selected_track(b):
    b.select(4)
    silent = b.page(SCOPE, 1000)
    assert not trace(silent)
    b.clicks(480)
    page = b.picture()                                          # 85 ms a screen, a click every 10
    assert len(trace(page)) in (8, 9) and page != silent
    faster = b.tap(222, 445)
    assert len(trace(faster)) in (4, 5)                         # 43 ms
    b.clicks(960)
    assert len(trace(b.picture())) in (2, 3)
    b.tap(443, 445), b.tap(443, 445), b.tap(443, 445)
    b.clicks(4800, ms=1500)                                     # 340 ms: a sweep
    assert len(trace(b.picture())) in (3, 4)


def test_the_scope_of_another_channel(b):
    b.select(4), b.clicks(480)
    b.page(SCOPE, 1000)
    track = [p for p in b.picture()[800 * 80:800 * 310]]
    b.tap(25, 375)                                              # MAIN's meter
    assert b.picture()[800 * 80:800 * 310] != track
    b.clicks(0)
    assert not trace(b.picture())


def test_scope_on_the_rytm_beside_the_touchscreens(tmp_path, monkeypatch):
    """Each has columns of its own from RECORDER: BD at 85 ms here, MAIN at 43 ms there."""
    plain = world.make_profile
    monkeypatch.setattr(world, "make_profile", lambda *a, **k: plain(*a, **{**k, "screen": RYTM}))
    b = Bench(tmp_path)
    b.select(4), b.clicks(480)
    assert len(trace(b.page(SCOPE, 1000))) in (8, 9)
    b.sim.screen = RYTM
    glass = Glass(b.sim, b.box)
    b.tell(LIBRARY, *b"PO", 9)
    glass.top(b.mods[0].grants[LIBRARY].control)
    b.sim.run(1500)
    assert glass.take()
    px = [glass.px[16 * 16 + x // 8] >> (7 - x % 8) & 1 for x in range(128)]                     # a row above the trace's middle
    assert sum(on and not px[x - 1] for x, on in enumerate(px)) in (4, 5)
    assert len(trace(b.picture())) in (8, 9)


def test_ups_map_lights_the_touchscreens_keys(b):
    """T1 to T5 and T8 are pages that only the touchscreen has; SONG, REC, SCOPE, STATUS, PROJECT and POOL go there too, SAMPLE stays."""
    b.told(b"\x34"), b.tell(LIBRARY, *b"PM", 1, ms=500)
    b.box.send("PAGE_TOP", inst=b.mods[0].grants[LIBRARY].control, where=0, page=0x7F, views=0, view=[], columns=[], lines=[])
    b.sim.run(800)
    led = b.told(b"\x34\1\1")[-1][3:]
    blue = led[0]
    assert blue and {k + 1 for k, c in enumerate(led) if c == blue} == {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 13}


def test_voice_has_the_tracks_scope_and_level(b):
    b.page(VOICE, 1500)
    silent = word(b, 4, ANALOG, 20)
    b.clicks(480)
    level = [silent[800 * y + 697] != b.picture()[800 * y + 697] for y in range(225, 390)]
    assert any(level) and b.picture()[800 * 225:800 * 390] != silent[800 * 225:800 * 390]
    b.clicks(0, ms=3000)
    assert b.picture() == silent
    b.clicks(480), b.page(0, 3000)                              # neither page: RECORDER is asked no more
    b.page(VOICE, 1500)
    assert b.picture() != silent


def board(b, net=2, via=1, hot=0, temp=55, mhz=1800, low=0):
    """What the Pi's kernel says of itself (expander-runtime loop.h loop_board)."""
    lib().loop_board.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
    lib().loop_board(b.pi.l, struct.pack("<4B8hh3H7I", 0, net, via, hot, *[0] * 8, temp, mhz, low, *[0] * 8))
    b.sim.run(3000)
    return b.picture()


def differ(one, two):
    """The first and the last line that are not the same, None: they are."""
    off = [y for y in range(480) if one[800 * y:800 * (y + 1)] != two[800 * y:800 * (y + 1)]]
    return (off[0], off[-1]) if off else None


def test_status_shows_how_the_expander_does(b):
    b.page(STATUS, 2500)
    cool = board(b)
    assert differ(board(b, temp=61), cool) and not differ(board(b), cool)
    hot = board(b, hot=1, temp=82, mhz=600, low=600)
    assert differ(hot, cool)
    down = board(b, net=1)
    wired = board(b, via=0)
    assert differ(down, cool) and differ(wired, cool) and differ(wired, down)
    b.tell(LIBRARY, *b"PT", *[0x7F] * 8, 0, 0, 0, 0, 0, 0, 0, 0, 0, ms=2500)
    assert differ(b.picture(), wired)


def test_a_sample_is_edited_with_a_finger(b):
    """The page opens as there is an edit, whoever opened it, and goes when it is closed."""
    before = b.page(POOL, 1500)
    b.said("sedit=open:code:1", ms=1500)
    assert b.wants_page() == SEDIT
    whole = b.picture()
    assert whole != before
    status = lambda: b.said("sedit")
    size = int(status().split("frames=")[1].split()[0])
    b.finger(DOWN, 4, 105), b.finger(MOVE, 90, 105), b.finger(MOVE, 180, 105), b.finger(UP, 180, 105), b.sim.run(800)
    start = int(status().split(" a=")[1].split()[0])                          # the start's marker follows the finger
    assert abs(start / size - 176 / 694) < 0.02 and b.picture() != whole
    b.tap(38, 458)                                                            # CROP
    assert f"frames={size - start} " in status()
    b.tap(302, 408)                                                           # UNDO
    assert f"frames={size} " in status()
    b.tap(478, 458)                                                           # REV
    b.tap(390, 408), b.tap(350, 344, 2000)                                    # SAVE, and SAVE again to its question
    assert "SAVED" in status() and (b.card / "Expander/shared/Samples/hits-ed1.wav").exists()
    b.tap(654, 408, 1500)                                                     # CLOSE
    assert "st=closed" in status() and b.wants_page() == POOL


def test_edit_on_a_wavetable_opens_its_file(b):
    b.knob(2, 0, 7 << 7)                                                      # A007, a file
    b.select(2), b.page(MACH, 2500)
    b.said("sedit=open:wt:2", ms=1500)
    assert "name=snare.wav" in b.said("sedit") and b.wants_page() == SEDIT
    b.said("sedit=close", ms=1000)
    assert b.wants_page() == MACH


def test_the_computer_audio_switch(b):
    """SETTINGS' Sound page: COMPUTER AUDIO (USB-C), which is the Library's (services/library/outside.h)"""
    b.tell(LIBRARY, *b"SR", 1)
    none = b.page(SOUND, 1500)
    b.told(b"SR"), b.tap(*MAC_OFF)
    assert not b.told(b"SR")                                    # no device: nothing to press
    b.tell(LIBRARY, *b"SR", 2, ms=1500)
    on = b.picture()
    assert on != none and [m[2] & 1 for m in b.told(b"SR")] == [1]
    off = b.tap(*MAC_OFF, ms=1500)
    assert [m[2] & 1 for m in b.told(b"SR")] == [0] and off not in (on, none)
    assert b.tap(*MAC_ON, ms=1500) == on and [m[2] & 1 for m in b.told(b"SR")] == [1]


def test_status_says_what_is_on_usb_c(b):
    b.tell(LIBRARY, *b"SR", 1)
    none = b.page(STATUS, 2500)
    b.tell(LIBRARY, *b"SR", 2, ms=2500)
    assert b.picture() != none
