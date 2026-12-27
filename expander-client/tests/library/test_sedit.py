# SPDX-License-Identifier: GPL-3.0-or-later
"""SAMPLE EDIT in LIBRARY (services/library/sedit_live.h) against 0.5.3's own: the console lines of golden/sedit.script, each
answer and every file they wrote compared with upstream's (golden/sedit.txt, sedit_oracle.cpp); and what is the port's own: a
card that is late, a place taken meanwhile, another project, a Library without the memory. Live play: ../pool/test_sedit.py.

    python3 test_sedit.py <sedit_oracle>      writes golden/sedit.txt again
    python3 test_sedit.py <sedit_oracle> <sedit_page_oracle>      ... and golden/sedit_page.txt (test_sedit_page.py)"""
import hashlib
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

GOLDEN = Path(__file__).with_name("golden")
SCRIPT = (GOLDEN / "sedit.script").read_text().splitlines()


def wav(path, frames, bits, rate=48000, fmt=1):
    """`frames`: a tuple each, full scale 1 << 31; integers alone, so every machine makes the same file"""
    ch = len(frames[0])
    put = (lambda v: struct.pack("<f", v / (1 << 31))) if fmt == 3 else lambda v: (v >> (32 - bits)).to_bytes(bits // 8, "little", signed=True)
    data = b"".join(put(v) for f in frames for v in f)
    data += b"\0" * (len(data) & 1)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, fmt, ch, rate, rate * ch * bits // 8, ch * bits // 8, bits)
                     + b"data" + struct.pack("<I", len(data)) + data)


def triangle(k, period):                                          # -1 << 30 .. 1 << 30
    x = (k % period) * (1 << 32) // period
    return (x if x < 1 << 31 else (1 << 32) - x) - (1 << 30)


def samples(card):
    def hit(k):                                                   # half a second of nothing, then a tone that dies away
        v = 0 if k < 24000 else triangle(k, 436) * 3800 // (3800 + 8 * (k - 24000))
        return v, v * 9 // 10
    noise, seed = [], 1
    for k in range(30001):
        seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF
        quiet = k < 3000 or k > 25000
        noise.append((0 if quiet else (seed - (1 << 30)) // 3,))
    wav(card / "Samples" / "hit.wav", [hit(k) for k in range(48000)], 24)
    wav(card / "Samples" / "saw.wav", [((k * 9400000 & 0x7FFFFFFF) - (1 << 30),) for k in range(20000)], 16, 44100)
    wav(card / "Samples" / "wide.wav", noise, 32)
    wav(card / "Samples" / "float.wav", noise[:5000], 32, fmt=3)
    wav(card / "Samples" / "silent.wav", [(0,)] * 4800, 16)


def written(card):
    """What was saved: (path, the file's sha256)"""
    return [f"{hashlib.sha256(p.read_bytes()).hexdigest()} /{p.relative_to(card)}"
            for d in ("Samples", "WAVETABLES") for p in sorted((card / d).glob("*-*.wav"))]


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as d:
        card = Path(d)
        samples(card), (card / ".rytm").mkdir()
        got = subprocess.run([sys.argv[1], d], input="\n".join(SCRIPT) + "\n", capture_output=True, text=True, check=True).stdout
        (GOLDEN / "sedit.txt").write_text("\n".join([ln for ln in got.splitlines() if ln.startswith(("sedit", "pool:"))] + written(card)) + "\n")
    pages = ""
    for script in sorted(GOLDEN.glob("sedit_page*.script")) if sys.argv[2:] else []:
        with tempfile.TemporaryDirectory() as d:
            samples(Path(d)), (Path(d) / ".rytm").mkdir()
            pages += subprocess.run([sys.argv[2], d], input=script.read_text(), capture_output=True, text=True, check=True).stdout
    if pages:
        (GOLDEN / "sedit_page.txt").write_text(pages)
    sys.exit()

os.environ["PLAT_HOST_MEMORY"] = "256"                            # MB: the longest edit there may be, beside the pool

import pytest  # noqa: E402

import world  # noqa: E402
from lib_world import NONE, Lib, needs_c, u14  # noqa: E402

pytestmark = needs_c
ANSWERS = [ln for ln in (GOLDEN / "sedit.txt").read_text().splitlines()]


class Edit(Lib):
    def __init__(self, card, **kw):
        samples(card / "Expander" / "shared")
        super().__init__(card, **kw)
        self.shared = card / "Expander" / "shared"
        self.indexed()

    def rests(self, ms=20000):
        for _ in range(ms // 20):
            s = self.pool("sedit")
            if s.split()[1] not in ("st=loading", "st=busy", "st=saving"):
                return s
            self.w.run(20)
        raise AssertionError(s)

    def do(self, line):
        said = self.pool(line)
        return self.rests() if said.startswith("sedit: st=") else said


@pytest.fixture
def x(tmp_path):
    return Edit(tmp_path)


def test_every_edit_and_file_is_as_in_053(x):
    want = iter(ANSWERS)
    for line in SCRIPT:
        w = next(want).partition(" outline=")[0]
        if line.startswith("pool"):
            got = x.pool(line.replace(":/", ":/shared/"))
            x.w.run(300)
            assert got.replace("/shared/", "/") == w, line
        else:
            assert x.do(line) == w, line
    assert written(x.shared) == list(want)
    assert not list(x.dir.glob("Expander/boxes/*/*/library/sedit/*"))   # (nothing of its own is left)


def test_without_the_memory_nothing_opens_and_the_rest_goes_on(tmp_path, monkeypatch):
    monkeypatch.setenv("PLAT_HOST_MEMORY", "64")
    x = Edit(tmp_path)
    x.pool("pool=smp:set:A001:/shared/Samples/hit.wav")
    assert "st=error" in (said := x.do("sedit=open:code:1")) and said.endswith("msg=NO RAM"), said


def test_the_longest_there_may_be_and_one_too_long(x):
    """2^22 stereo frames: 87 s. All its memory is in use, and is there again for the next."""
    head = (x.shared / "Samples" / "hit.wav").read_bytes()[:44]
    def zeros(name, frames):
        n = frames * 4
        b = bytearray(head)
        struct.pack_into("<I", b, 4, 36 + n), struct.pack_into("<IHH", b, 28, 48000 * 4, 4, 16), struct.pack_into("<I", b, 40, n)
        with open(x.shared / "Samples" / name, "wb") as f:
            f.write(b), f.truncate(44 + n)
    zeros("long.wav", 1 << 22), zeros("over.wav", (1 << 22) + 1)
    x.rescan()
    x.pool("pool=smp:set:A001:/shared/Samples/long.wav"), x.pool("pool=smp:set:A002:/shared/Samples/over.wav")
    for _ in range(2):
        assert "frames=4194304 ch=2 bits=16" in x.do("sedit=open:code:1")
        x.pool("sedit=region:0:4000000")
        assert "frames=4000000" in x.do("sedit=apply:CROP")
        assert "msg=SILENT" in x.do("sedit=apply:NORMALISE")
        assert "frames=4194304" in x.do("sedit=undo")
        assert "msg=TOO LONG (MAX 87 S)" in x.do("sedit=open:code:2")
        x.do("sedit=close")
    print(x.pi.inst())


def test_a_file_that_came_meanwhile_is_not_written_over(x):
    x.pool("pool=smp:set:A001:/shared/Samples/hit.wav")
    x.do("sedit=open:code:1")
    (x.shared / "Samples" / "HIT-ED7.WAV").write_bytes(b"another's")
    assert "name=hit-ed8.wav" in x.do("sedit=save")
    assert (x.shared / "Samples" / "HIT-ED7.WAV").read_bytes() == b"another's"


def test_another_project_drops_the_edit(x):
    x.pool("pool=smp:set:A001:/shared/Samples/hit.wav")
    x.do("sedit=open:code:1"), x.pool("sedit=apply:REVERSE")
    x.project("TWO")
    assert "st=closed" in x.pool("sedit")
    assert not written(x.shared)


def test_the_web_page_has_the_words_too(x):
    x.pool("pool=smp:set:A001:/shared/Samples/hit.wav")
    x.cmd("sedit=open:code:1")
    assert "st=ready name=hit.wav" in x.rests()
