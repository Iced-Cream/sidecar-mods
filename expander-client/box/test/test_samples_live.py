# SPDX-License-Identifier: GPL-3.0-or-later
"""A sample from the card to a track's way into the Rytm, with everything real but the Rytm: the client mod, Library, BOX POOL,
DSP SAMPLE and SAMPLER on expander-runtime's C runtime. Skipped without the host builds (test/Makefile, `live`)."""
import array
import math
import wave

import pytest

import test_client as tc
from test_client import CORE, NONE14, blk
from test_play_live import installed, w, why  # noqa: F401  (it skips the module where there is no runtime)
from test_users_live import LOUD, QUIET, SD, SD_VOICE, asks

POOL = CORE / "services" / "build" / "host" / "boxpool.exb"
if not POOL.exists():
    pytest.skip("`make live` runs these", allow_module_level=True)
DSPS, SAMPLER = 45, 43
SMP = 19                                                          # the sound's index of the sample's word
HZ, RATE = 480, 48000
#        LEV      P1..P7: ENG STR BRI DMP MIX SEED TUN           TUN FIN SMP MOD STA END LOP LEV
WORDS = [100, 45, 64, 64, 64, 0, 64, 64, 64, 64, 0, 0, 0, 120, 0, 100]


FILES = {"tone": (1.0, HZ), "high": (1.0, 2 * HZ), "long": (8.0, HZ)}


@pytest.fixture(autouse=True)
def pool(monkeypatch, tmp_path):
    """the core's pool in its items, and the samples on the card before the Pi reads it"""
    monkeypatch.setattr(tc, "BOX_POOL", POOL.read_bytes())
    monkeypatch.setenv("PLAT_HOST_MEMORY", "768")                 # the pool takes 256 MB at the least
    folder = tmp_path / "card" / "Expander" / "shared" / "Samples"
    folder.mkdir(parents=True)
    for name, (seconds, hz) in FILES.items():
        with wave.open(str(folder / f"{name}.wav"), "wb") as f:
            f.setparams((1, 2, RATE, 0, "NONE", ""))
            f.writeframes(array.array("h", (round(16000 * math.sin(2 * math.pi * hz * n / RATE)) for n in range(int(RATE * seconds)))).tobytes())


def fill(w, row, name):
    said = asks(w, f"pool=smp:set:A{row:03}:/shared/Samples/{name}.wav")
    assert "NO SUCH" not in said, said
    w.sim.run(1500)


def machine(w, slot, row):
    w.lib.fc_select(SD)
    w.lib.sc_set_machine(SD, slot)
    w.lib.fc_word(SD, SMP, row << 8)
    w.sim.run(1500)


def hit(w, row, ms, **over):
    """a trig; what each way into the Rytm carries from then on"""
    words = list(WORDS)
    words[10] = row
    for k, v in over.items():
        words[{"STA": 12, "END": 13, "TUN": 8}[k]] = v
    at = len(w.pi.heard(0)[0])
    w.lib.fc_voice(SD_VOICE - 4, SD, 1, 110, 0, blk(*(v << 8 for v in words)), 60)
    w.sim.run(ms)
    return w.pi.heard(0, at)


def loud(out):
    return [max(map(abs, c), default=0) for c in out]


def pitch(c):
    """Hz, between the first rise through zero and the last"""
    up = [n for n in range(1, len(c)) if c[n - 1] < 0 <= c[n]]
    return (len(up) - 1) * RATE / (up[-1] - up[0])


def lasts(c):
    on = [n for n, v in enumerate(c) if abs(v) > QUIET]
    return (on[-1] - on[0]) / RATE if on else 0


def test_the_pool_is_there_for_library(w):
    assert w.lib.sc_pool_inst() != NONE14, why(w)


@pytest.mark.parametrize("slot", [DSPS, SAMPLER])
def test_a_sample_on_the_card_plays_from_the_pool_at_the_first_trig(w, slot):
    machine(w, slot, 1)
    assert max(loud(hit(w, 1, 500))) < QUIET                      # the row is empty yet
    fill(w, 1, "tone")
    out = hit(w, 1, 1600)
    peak = loud(out)
    assert peak[SD_VOICE] > LOUD, (peak, why(w))
    assert max(v for n, v in enumerate(peak) if n != SD_VOICE) < QUIET
    assert pitch(out[SD_VOICE]) == pytest.approx(HZ, rel=0.01)
    whole = lasts(out[SD_VOICE])
    assert lasts(hit(w, 1, 1600, END=60)[SD_VOICE]) == pytest.approx(whole / 2, rel=0.1)
    assert max(loud(hit(w, 0, 500))) < QUIET                      # OFF


def test_a_long_file_plays_to_its_end_from_the_pool(w):
    """several of the pool's reads long: it is all in memory before the trig, and no part of it is missing"""
    machine(w, DSPS, 1)
    fill(w, 1, "long")
    w.sim.run(2500)
    c = hit(w, 1, 9000, END=127)[SD_VOICE]
    first = next(n for n, v in enumerate(c) if abs(v) > QUIET)
    span, period = c[first:first + int(7.0 * RATE)], RATE // HZ
    assert min(max(map(abs, span[n:n + period])) for n in range(period, len(span) - period, period)) > LOUD
    assert pitch(span) == pytest.approx(HZ, rel=0.002)


def test_a_row_locked_on_a_step_plays_its_own_sample(w):
    machine(w, SAMPLER, 1)
    fill(w, 1, "tone")
    fill(w, 2, "high")
    assert pitch(hit(w, 1, 1500)[SD_VOICE]) == pytest.approx(HZ, rel=0.01)
    hit(w, 2, 1500)                                               # the first time it may still have to be read
    assert pitch(hit(w, 2, 1500)[SD_VOICE]) == pytest.approx(2 * HZ, rel=0.01)
    assert pitch(hit(w, 1, 1500)[SD_VOICE]) == pytest.approx(HZ, rel=0.01)
