# SPDX-License-Identifier: GPL-3.0-or-later
"""The picture over the Rytm's SRC page (services/library/src_page.h): every machine 0.5.3 draws one for, with its rows, values
and turns from golden/src_page.script, each picture compared with the one 0.5.3's own code drew (golden/src_page.txt,
src_page_oracle.cpp); how it goes between the picture, a page and neither; and what the voices say meanwhile.

`python3 test_src_page.py DIR` writes the card the oracle reads."""
import math
import struct
import sys
from pathlib import Path

HERE = Path(__file__).with_name("golden")
FOLDERS = {"smp": "Samples", "wt": "WAVETABLE", "inst": "MULTISAMPLE"}
SFZ = "<region> sample=low.wav lokey=0 hikey=59 pitch_keycenter=48\n<region> sample=high.wav lokey=60 hikey=127 pitch_keycenter=72\n"


def wav(pcm, rate=48000):
    data = struct.pack(f"<{len(pcm)}h", *pcm)
    return b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, rate, 2 * rate, 2, 16) + b"data" + struct.pack("<I", len(data)) + data


def saw(frames, hit):                                             # hits of a falling saw, whole numbers only
    def at(n):
        i, left = n % hit, hit * 3 // 4 - n % hit
        return (n * (37 + 11 * (n // hit)) % 2001 - 1000) * (left * 560 // hit) // 24 if left > 0 else 0
    return [at(n) for n in range(frames)]


def files():
    sine = [round(9000 * math.sin(2 * math.pi * 220 * n / 48000)) for n in range(24000)]
    table = [round(20000 * ((1 - f / 7) * math.sin(2 * math.pi * k / 2048) + f / 7 * (k / 1024 - 1))) for f in range(8) for k in range(2048)]
    return {"Samples/hits.wav": wav(saw(96000, 12000)), "Samples/long.wav": wav(saw(480000, 60000)), "Samples/soft.wav": wav([v // 6 for v in saw(30000, 30000)], 44100),
            "WAVETABLE/morph.wav": wav(table), "WAVETABLE/two.wav": wav(table[6 * 2048:]),
            "MULTISAMPLE/keys.sfz": SFZ.encode(), "MULTISAMPLE/low.wav": wav(sine), "MULTISAMPLE/high.wav": wav(sine[:12000])}


def write(folder):
    for name, data in files().items():
        (folder / name).parent.mkdir(parents=True, exist_ok=True)
        (folder / name).write_bytes(data)


if __name__ == "__main__":
    write(Path(sys.argv[1]))
    sys.exit()

import pytest
import test_blobs_run as t

from lib_world import NONE, needs_c
from test_library_pages import SIDECAR_CODE, Pages
from test_rec_page import Page
from test_chop_page import off

pytestmark = needs_c
SCRIPT = [line.split() for line in open(HERE / "src_page.script") if line[0] not in "#\n"]
GOLDEN = {n: bytes.fromhex(h) for n, h in map(str.split, open(HERE / "src_page.txt"))} if (HERE / "src_page.txt").exists() else {}
BLOBS = {0x78: None, 0x00: None, 0x18: "CHOP", 0x20: "DSP SAMPLE", 0x21: "SAMPLER", 0x08: "JUNO", 0x48: "6-OP FM", 0x30: "MULTISAMPLE",
         0x28: "WAVETABLE", 0x38: "GRANULAR"}


def value(text):
    v, _, f = text.partition(".")
    return int(v), int(f or 0)


class Src(Pages):
    """The box with one of the machines on BD and its SRC page up"""
    def __init__(self, card, machine, play=False):
        self.shared, self.flag, self.vals = card / "Expander" / "shared", machine, [0] * 16
        write(self.shared)
        Page.__init__(self, card, machine=BLOBS[machine] or "JUNO", play=play)
        self.open(SIDECAR_CODE)
        self.indexed()
        for what, *a in SCRIPT:
            if what == "row":
                name = a[2] if a[2][0] == "@" else f"/shared/{FOLDERS[a[0]]}/{a[2]}"
                said = self.pool(f"pool={a[0]}:replace:{a[1]}:{name}:force")
                assert "ERR" not in said, said
        self.w.run(500)
        self.rytm([machine] + [0x7F] * 7)
        self.press("NO")
        assert self.closed()

    def knobs(self, first=0):
        if BLOBS[self.flag]:
            t.param(self.w, self.voice, first, *[v << 7 | f for v, f in self.vals[first:]])

    def send(self, first, n, held=0):
        self.tell(bytes([*b"PX", held, self.flag, first, n, *(b for p in self.vals[first:first + n] for b in p)]), ms=5)

    def set(self, texts):
        self.vals = [value(x) for x in texts]
        self.knobs()
        self.send(0, 16)
        if self.closed():
            self.glass.top(self.library)
        self.w.run(20)

    def do(self, what, *a):
        if what == "set":
            self.set(a)
        if what == "turn":
            p = int(a[0])
            self.vals[p] = value(a[1])
            self.knobs()
            self.send(p, 1)
            self.w.run(20)
        if what == "wait":
            self.w.run(int(a[0]))

    def shot(self):
        self.glass.take()
        return bytes(self.glass.px)


def part(machine):
    at, out = None, []
    for what, *a in SCRIPT:
        at = int(a[0], 16) if what == "machine" else at
        if at == machine and what != "machine":
            out.append((what, *a))
    return out


@pytest.mark.parametrize("machine", BLOBS, ids=[f"{m:02x}" for m in BLOBS])
def test_every_picture_is_0_5_3s(tmp_path, machine):
    x, bad = Src(tmp_path, machine), {}
    for what, *a in part(machine):
        if what != "show":
            x.do(what, *a)
            continue
        got = x.shot()
        left = off(GOLDEN[a[0]], got)
        if left:
            bad[a[0]] = (len(left), left[:6])
    assert not bad


def still(x, machine, name=None):
    """A picture of the script, its first unless named, up and at rest."""
    for what, *a in part(machine):
        if what == "show":
            if name in (None, a[0]):
                return x.shot()
            continue
        x.do(what, *a)


@pytest.mark.parametrize("machine, name", [(0x20, None), (0x21, None), (0x38, None), (0x30, "msamp_chord"), (0x48, "fm_chord")], ids=["20", "21", "38", "30", "48"])
def test_a_note_shows_in_the_picture(tmp_path, machine, name):
    """The playhead, the grains; of the two that play chords, the chord on the keys from the note's root."""
    x = Src(tmp_path, machine, play=bool(name))
    at_rest, seen = still(x, machine, name), []
    t.trig(x.w, x.voice, note=65)
    for _ in range(8):
        x.w.run(60)
        seen.append(x.shot())
    moved = [off(at_rest, got) for got in seen]
    assert any(moved), "nothing shows of the note"
    assert not {y for m in moved for _, y in m} - set(range(9, 54 if name else 26)), "a note changes the picture and no knob"
    if machine in (0x20, 0x38):
        assert len(set(seen)) > 3, "the playhead and the grains move"


def test_the_chord_of_the_pads_is_named(tmp_path):
    """PLAY's words for the picture: the pads' chord, until a trig plays another."""
    from test_bundle_parts import to_play
    x = Src(tmp_path, 0x48, play=True)
    knobs = still(x, 0x48, "fm_chord")
    to_play(x, 0x33, 1, 0x48, *[0x7F] * 11, 0, 0)
    for note in (60, 64, 67):
        to_play(x, 0x10, 1, 0, note, 100, ms=1)
    x.w.run(400)
    pads = x.shot()
    assert {y for _, y in off(knobs, pads)} & set(range(32, 40)), "its name"
    t.trig(x.w, x.voice, note=65)
    x.w.run(400)
    assert {y for _, y in off(pads, x.shot())} & set(range(32, 40))


def test_the_picture_gives_way_to_a_page_and_comes_back(tmp_path):
    x = Src(tmp_path, 0x20)
    first = still(x, 0x20)
    x.tell(b"PX\x7f\x01")                                         # a page of Library's over it: the box says why
    x.tell(bytes([*b"PO", SIDECAR_CODE]))
    x.answer()
    assert off(first, x.shot())
    x.press("NO")
    assert x.closed()
    x.send(0, 16)                                                 # the mod again, as the SRC page is up
    x.glass.top(x.library)
    x.w.run(400)
    assert not off(first, x.shot())


def test_nothing_is_asked_of_the_voice_once_the_page_is_left(tmp_path):
    x = Src(tmp_path, 0x20)
    first = still(x, 0x20)
    x.glass.top(NONE)
    x.tell(b"PX\x7f\0")
    x.w.run(2000)
    left = x.glass.px[:]
    t.trig(x.w, x.voice)
    x.w.run(500)
    assert bytes(x.glass.px) == bytes(left) and x.wants() == []
    x.send(0, 16)
    x.glass.top(x.library)
    x.w.run(60)
    assert x.shot()[:16 * 9] == first[:16 * 9]
