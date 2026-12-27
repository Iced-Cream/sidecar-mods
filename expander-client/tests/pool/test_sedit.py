# SPDX-License-Identifier: GPL-3.0-or-later
"""The sample being edited in SAMPLE EDIT is what DSP SAMPLE and SAMPLER play (services/library/sedit_live.h), before anything is
saved: what is heard is compared with the file as it is played from the pool, to the bit. `make pooltest` in services/. The
edits themselves: ../library/test_sedit.py."""
import os

os.environ["PLAT_HOST_MEMORY"] = "256"                            # MB: the editor's memory beside the pool

import pytest  # noqa: E402

import test_blobs_run as t  # noqa: E402
import test_samples_pool as sp  # noqa: E402
from test_samples_pool import NONE, SMP, Track, check_refs  # noqa: E402

pytestmark = sp.pytestmark
FLAG = {"dsps": 0x20, "sampler": 0x21}
P = [0, 64, 64, 64, 0, 64, 64, 100, 64, 64, 1, 0, 0, 120, 0, 100]   # one shot, STA..END as good as all of it


class Edit(Track):
    def __init__(self, tmp_path, service, p=P, track=0, **kw):
        super().__init__(tmp_path, **kw)
        self.service, self.track = service, track
        self.select(service)
        self.plays(service)
        self.set(p)
        self.w.run(300)

    def set(self, p):
        self.p = list(p)
        self.knobs(self.service, p)

    def plays(self, service, flag=None):
        """The mod's word on what is on each voice."""
        self.tell(b"PT", FLAG[service], *[0x7F] * 7, *[0] * 9)

    def tell(self, what, *more, ms=30):
        n = len(self.mod.msgs)
        self.w.box.send("MSG", inst=self.control, stamp=NONE, data=what + bytes(more))
        self.w.run(ms)
        got = [bytes(m) for _, m in self.mod.msgs[n:]]
        for m in got:                                             # the mod turns the track's knobs as it is asked to
            if m[:2] == b"PW":
                t.param(self.w, self.voice[self.service], m[3], m[4] | m[5] << 7)
                self.p[m[3]] = m[5] + m[4] / 128
        return got

    def line(self, line):
        got = [m[2:].decode() for m in self.tell(b"PC" + line.encode()) if m[:2] == b"PA"]
        assert len(got) == 1, (line, got)
        return got[0]

    def do(self, line):
        said = self.line(line)
        for _ in range(500):
            if said.split()[1] not in ("st=loading", "st=busy", "st=saving"):
                self.w.run(60)                                    # (a copy for the voices is made after the edit)
                return said
            said = self.line("sedit")
        raise AssertionError(said)

    def note(self, ms=1600, note=60, **locks):
        """What a trig sounds like, to where it is over"""
        start = self.mark()
        self.trig(self.service, note, **locks)
        self.w.run(ms)
        return self.after(start)

    def after(self, start):
        x = self.heard(start)[1]
        n = max((k + 1 for c in x for k, v in enumerate(c) if v), default=0)
        return [c[:n] for c in x]


@pytest.fixture(params=["sampler", "dsps"])
def x(tmp_path, request):
    x = Edit(tmp_path, request.param)
    yield x
    x.sound()


def test_an_edit_is_heard_before_it_is_saved_and_the_saved_file_sounds_the_same(x):
    plain = x.note()
    assert plain[0]
    assert "st=ready name=mono.wav" in x.do("sedit=open:track:0")
    assert x.note() == plain                                      # nothing is changed yet
    x.do("sedit=apply:REVERSE")
    back = x.note()
    assert back != plain and back[0]
    x.do("sedit=undo")
    assert x.note() == plain
    x.do("sedit=apply:REVERSE")
    assert x.note() == back
    said = x.do("sedit=save:use")
    assert "name=mono-ed1.wav" in said and "SAVED" in said, said
    x.w.run(500)
    assert x.p[SMP] not in (1, 2)                                 # the track has the saved row
    assert x.note() == back
    x.do("sedit=close")
    x.w.run(500)
    assert x.note() == back                                       # ... and now it is the pool's


def test_closing_gives_the_track_its_sample_back(x):
    plain = x.note()
    x.do("sedit=open:track:0"), x.do("sedit=apply:GAIN -3")
    assert x.note() != plain
    x.do("sedit=close")
    assert x.note() == plain


def test_a_note_plays_on_as_it_began_while_the_sample_is_edited(x):
    """As in 0.5.3 the editor is busy after the second edit, until the note that has the other copy is over."""
    plain = x.note()
    x.do("sedit=open:track:0")
    start = x.mark()
    x.trig(x.service), x.w.run(20)
    x.line("sedit=apply:REVERSE"), x.w.run(60)
    x.line("sedit=apply:GAIN -3"), x.w.run(60)
    assert "st=busy" in x.line("sedit")
    x.w.run(1600)
    assert x.after(start) == plain
    edited = x.note()
    assert edited != plain
    x.do("sedit=undo"), x.do("sedit=apply:GAIN -3")
    assert x.note() == edited


def test_another_row_and_a_locked_one(x):
    x.set([*P[:SMP], 2, *P[SMP + 1:]]), x.w.run(300)
    other = x.note()
    x.set(P), x.w.run(300)
    x.do("sedit=open:track:0"), x.do("sedit=apply:REVERSE")
    edited = x.note()
    assert x.note(**{f"p{SMP}": check_refs.value14(2)}) == other    # only the edit's row is the edit
    assert x.note(**{f"p{SMP}": check_refs.value14(1)}) == edited


def test_the_preview_plays_the_region_once(x):
    x.do("sedit=open:track:0")
    said = x.do("sedit=region:4000:7000")
    start = x.mark()
    x.tell(b"PC" + b"sedit=preview", ms=500)
    got = x.after(start)
    assert 2900 < len(got[0]) < 3300, (said, len(got[0]))


def test_another_project_closes_it(x):
    plain = x.note()
    x.do("sedit=open:track:0"), x.do("sedit=apply:REVERSE")
    x.w.box.set_project(0x22, "TWO", count=0, why=0)
    x.w.run(1000)
    assert "st=closed" in x.line("sedit")
    x.row(1, "/shared/Samples/mono.wav"), x.w.run(500)
    assert x.note() == plain
