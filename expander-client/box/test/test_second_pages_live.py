# SPDX-License-Identifier: GPL-3.0-or-later
"""PLAITS, WAVETABLE and MD as the Rytm plays them once they are chosen: the real machines on expander-runtime's C runtime, with the
words of both knob pages as the client mod leaves them. Skipped without the host builds (test/Makefile, `live`)."""
import pytest

from test_client import SLOTS, blk
from test_play_live import SD, SD_VOICE, installed, w, why  # noqa: F401  (it skips the module where there is no runtime)

PLAITS, MD, WAVETABLE, GRANULAR = 0, 4, 5, 8
QUIET, LOUD = 1 << 12, 1 << 22                                    # of 1 << 31
WAY = 5                                                           # SD's way into the Rytm: MAIN, FX and BD before it


def chosen(w, m):  # noqa: F811
    """the track's sixteen words, from the sound's index 9, after the machine list's YES: stock writes the SRC knobs' defaults"""
    w.lib.fc_select(SD)
    w.lib.sc_set_machine(SD, SLOTS[m])
    w.sim.run(1500)
    return [w.lib.sc_mach_knob(m, k, 0) << 8 for k in range(8)] + [w.lib.core_param_word(SD, 17 + k) for k in range(8)]


def hit(w, words, ms=300, **p):  # noqa: F811
    """a trig with P9..P16 as given; what the voice's way into the Rytm carries"""
    words = [p.get(f"p{k + 1}", v >> 8) << 8 if k > 7 else v for k, v in enumerate(words)]
    at = len(w.pi.heard(0)[0])
    w.lib.fc_voice(SD_VOICE, SD, 1, 110, 0, blk(*words), 60)
    w.sim.run(ms)
    out = w.pi.heard(0, at)[WAY]
    w.lib.fc_voice(SD_VOICE, SD, 0, 0, 1, blk(*words), 60)        # let go, and its tail
    w.sim.run(2500)
    return out


def peak(c):
    return max(map(abs, c), default=0)


def test_md_is_heard_as_chosen_and_its_second_page_picks_the_drum(w):  # noqa: F811
    words = chosen(w, MD)
    bd = hit(w, words)
    assert peak(bd) > LOUD, (words, why(w))
    assert peak(hit(w, words, p11=0)) < QUIET                      # LEV, 0 while the page was missing
    hh, trx = hit(w, words, p10=100), hit(w, words, p9=100)        # FM HH, TRX BD
    assert min(peak(hh), peak(trx)) > QUIET
    turns = [sum(a < 0 <= b for a, b in zip(c, c[1:])) for c in (bd, hh, trx)]
    assert turns[1] > 4 * turns[0]                                 # a hi-hat is no bass drum
    assert trx != bd


def test_plaits_second_page_is_heard(w):  # noqa: F811
    words = chosen(w, PLAITS)
    plain = peak(hit(w, words))
    assert plain > LOUD, why(w)
    assert peak(hit(w, words, p16=0)) < QUIET                      # VOL
    assert peak(hit(w, words, p16=50)) == pytest.approx(plain / 2, rel=0.15)


def test_wavetables_second_page_is_heard(w):  # noqa: F811
    words = chosen(w, WAVETABLE)
    plain = peak(hit(w, words, 100))
    assert plain > LOUD, why(w)
    assert peak(hit(w, words, 100, p9=127)) < plain / 4            # ATK


@pytest.mark.parametrize("before", [PLAITS, GRANULAR])
def test_wavetables_picture_is_there_before_its_first_note(w, before):  # noqa: F811
    """a machine that is chosen after another has played rests in the track's voice group until its first trig: its picture wakes it"""
    def table():
        shown = w.lib.sc_picture() == 2
        return shown and sum(c != " " for row in w.pic().split("\n")[4:13] for c in row[20:108]) > 150   # (LOADING has less)
    words = chosen(w, before)
    chosen(w, WAVETABLE)                                           # both are granted
    chosen(w, before)
    hit(w, words, 100)
    w.lib.sc_set_machine(SD, SLOTS[WAVETABLE])
    w.sim.run(1500)
    w.lib.sc_src(1, 0, -1)
    assert w.sim.until(table, 1000), w.pic()
