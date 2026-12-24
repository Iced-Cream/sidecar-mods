# SPDX-License-Identifier: GPL-3.0-or-later
"""One LIBRARY for every track (services/common/requests.h, row_slots.h), under expander-runtime's C runtime and its
simulated wire (`make pooltest`): the tracks are requests of their own, and LIBRARY's request may come after them, or be
made again. test_samples_pool.py has the sound of one track."""
import shutil
import wave

import pytest

import crt
import test_blobs_run as t
import world
from test_samples_pool import LIBRARY, SMP, Track, dry, matches, reference

pytestmark = pytest.mark.skipif(world.Pi is not crt.CPi, reason="run with EXPANDER_RUNTIME=c")
_, NOTE, PRE, MONO = dry("one_mix0")                              # row 1
STEREO = dry("st_pre_mix0")[3]                                    # row 2
AT_ONCE = 14 * 4 + 12 + 96


def knobs(x, track, p, pre=False):
    x.voice = x.voices[track]
    x.knobs("sampler", p, pre)


def asks(x):
    """The events the control core dropped: what a voice sent to a LIBRARY that is not there."""
    return x.w.pi.inst()["dropped"] - x.dropped


def fill(x, name, frames, value):
    with wave.open(str(x.dir / name), "wb") as f:
        f.setnchannels(2), f.setsampwidth(2), f.setframerate(48000), f.writeframes(bytes([value]) * (4 * frames))
    x.fill(name)


def crowd(x):
    """Another mod holds the first 580 KB of the 1 MB pool: the tracks' samples lie behind it."""
    fill(x, "crowd.wav", 148000, 1)
    slot = next(m for m in x.pool(1, 1, 0, 0, *[0] * 10, *b"/shared/Samples/crowd.wav") if m[0] == 0x41)[5:7]
    x.pool(2, *slot)


def flood(x):
    """And wants 340 KB more: whatever of the tracks' is not pinned goes."""
    fill(x, "flood.wav", 87000, 2)
    x.w.run(1000)


def test_two_tracks_play_through_one_service(tmp_path):
    x = Track(tmp_path, tracks=(0, 11), machines=("sampler",))
    knobs(x, 0, MONO)
    knobs(x, 1, STEREO, True)
    x.w.run(400)
    assert x.stats()["loads"] == 2
    start = x.mark()
    for v in x.voices:
        t.trig(x.w, v["sampler"], note=NOTE)
    x.w.run(560)
    for track, name in enumerate(("one_mix0", "st_pre_mix0")):
        late, got = x.heard(start, track)
        assert late < AT_ONCE
        matches(got, reference("sampler", name), 0)
    x.sound()


def test_twelve_tracks_ask_at_once(tmp_path):
    x = Track(tmp_path, tracks=range(12), machines=("sampler",))
    for k in range(12):                                           # one row a file, so twelve files
        shutil.copy(x.dir / f"{('mono', 'stereo')[k % 4 == 3]}.wav", x.dir / f"n{k}.wav")
        x.row(3 + k, f"/shared/Samples/n{k}.wav")
    x.w.run(20)
    for k in range(12):
        knobs(x, k, [*MONO[:SMP], 3 + k, *MONO[SMP + 1:]])
        t.trig(x.w, x.voices[k]["sampler"], note=NOTE)
    x.w.run(1500)
    start = x.mark()
    for v in x.voices[:2]:
        t.trig(x.w, v["sampler"], note=NOTE)
    x.w.run(560)
    for track in (0, 1):                                          # two files of one content
        late, got = x.heard(start, track)
        assert late < AT_ONCE
        matches(got, reference("sampler", "one_mix0"), 0)
    x.sound()


def test_a_trig_waits_for_a_service_that_comes_after_it(tmp_path):
    x = Track(tmp_path, machines=("sampler",), library=False)
    start = x.mark()
    x.knobs("sampler", MONO)
    x.trig("sampler", NOTE)
    x.w.run(300)
    lost = asks(x)
    assert 2 <= lost <= 20                                        # it asked again, but not at every block
    x.grant_library()
    x.w.run(1000)
    late, got = x.heard(start)
    assert 48 * 300 < late < 48000
    matches(got, reference("sampler", "one_mix0"), 0)
    lost = asks(x)
    x.w.run(500)
    assert asks(x) == lost and x.stats()["loads"] == 1            # answered: it asks no more


def test_a_service_made_again_is_told_what_the_voices_have(tmp_path):
    """The selected sample is pinned anew, so a pool filled by another mod keeps it."""
    x = Track(tmp_path, machines=("sampler",))
    crowd(x)
    x.knobs("sampler", STEREO, True)
    x.w.run(400)
    x.trig("sampler", NOTE)
    x.w.run(400)
    x.release(LIBRARY)
    x.w.run(200)
    x.grant_library()
    x.w.run(400)
    flood(x)
    start = x.mark()
    x.trig("sampler", NOTE)
    x.w.run(560)
    late, got = x.heard(start)
    assert late < AT_ONCE
    matches(got, reference("sampler", "st_pre_mix0"), 0)


def test_a_track_that_goes_lets_its_sample_go(tmp_path):
    x = Track(tmp_path, tracks=(0, 11), machines=("sampler",))
    crowd(x)
    knobs(x, 0, MONO)
    knobs(x, 1, STEREO, True)
    x.w.run(400)
    x.release(11)
    x.w.run(1500)
    flood(x)
    loads = x.stats()["loads"]
    knobs(x, 0, STEREO, True)                                     # row 2, the track's that went: loaded again
    x.w.run(400)
    assert x.stats()["loads"] == loads + 1


@pytest.mark.parametrize("library", [True, False])
def test_junos_knobs_reach_the_mod_once(tmp_path, library):
    """PAT picks a patch: the box is to set its six knobs. With no service yet, once there is one."""
    x = Track(tmp_path, tracks=(5,), machines=("juno",), library=library)
    t.param(x.w, x.voice["juno"], 0, 0)
    x.w.run(200)
    if not library:
        assert 2 <= asks(x) <= 12                                 # its knobs, and the project's list
        x.grant_library()
    x.w.run(300)
    synced = [bytes(m) for _, m in x.mod.msgs if m[:2] == b"JK"]
    v = x.voice["juno"]
    assert len(synced) == 1 and synced[0][2:4] == bytes([v & 127, v >> 7])
    t.param(x.w, v, 0, 20 << 7)                                   # PAT 20
    x.w.run(500)
    synced = [bytes(m) for _, m in x.mod.msgs if m[:2] == b"JK"]
    assert len(synced) == 2 and synced[1] != synced[0]
    lost = asks(x)
    x.w.run(300)
    assert asks(x) == lost
