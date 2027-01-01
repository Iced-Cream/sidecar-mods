# SPDX-License-Identifier: GPL-3.0-or-later
"""A sample from the card to a track's way into the Rytm, with everything real but the Rytm: the client mod, Library, BOX POOL,
the sample machines on expander-runtime's C runtime. Skipped without the host builds (test/Makefile, `live`)."""
import array
import ctypes
import math
import wave

import pytest

import test_client as tc
from test_client import CORE, NONE14, blk
from test_play_live import DESC, installed, rtloop, scale, w, why  # noqa: F401  (it skips the module where there is no runtime)
from test_users_live import LOUD, QUIET, SD, SD_VOICE, asks

POOL = CORE / "services" / "build" / "host" / "boxpool.exb"
if not POOL.exists():
    pytest.skip("`make live` runs these", allow_module_level=True)
DSPS, SAMPLER, GRANULAR, LIVEIN, CHOP, MSAMP = 45, 43, 47, 48, 49, 52
SMP = 19                                                          # the sound's index of the sample's word
HZ, RATE = 480, 48000
#        LEV      P1..P7: ENG STR BRI DMP MIX SEED TUN           TUN FIN SMP MOD STA END LOP LEV
WORDS = [100, 45, 64, 64, 64, 0, 64, 64, 64, 64, 0, 0, 0, 120, 0, 100]


SLICE = 6000                                                      # frames


def tone(k):
    return 400 + 80 * k


FILES = {"tone": (1.0, HZ), "high": (1.0, 2 * HZ), "long": (8.0, HZ)}


@pytest.fixture(autouse=True)
def pool(monkeypatch, tmp_path):
    """the core's pool in its items, and the samples on the card before the Pi reads it"""
    monkeypatch.setattr(tc, "BOX_POOL", POOL.read_bytes())
    monkeypatch.setenv("PLAT_HOST_MEMORY", "768")                 # the pool takes 256 MB at the least
    folder = tmp_path / "card" / "Expander" / "shared" / "Samples"
    folder.mkdir(parents=True)
    with wave.open(str(folder / "steps.wav"), "wb") as f:         # sixteen tones, one each of CHOP's slices (no map: 1/16 each)
        f.setparams((1, 2, RATE, 0, "NONE", ""))
        f.writeframes(array.array("h", (round(16000 * math.sin(2 * math.pi * tone(n // SLICE) * n / RATE)) for n in range(16 * SLICE))).tobytes())
    (folder / "Kits" / "808").mkdir(parents=True)
    (folder / "Kits" / "808" / "deep.wav").write_bytes((folder / "steps.wav").read_bytes())
    (folder / "keys.sfz").write_text("<region> sample=tone.wav lokey=0 hikey=127 pitch_keycenter=60\n")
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


# --- GRANULAR, LIVE IN, CHOP and MULTISAMPLE: P1..P8 on the SRC page, P9..P16 on the SMPL page -------------------------------

#              P8   P1..P7                            P9..P16
FOUR = {GRANULAR: [0, 1, 64, 0, 64, 64, 0, 0] + [0, 60, 0, 0, 0, 0, 0, 0],
        LIVEIN: [127, 80, 64, 0, 28, 0, 0, 77] + [40, 0, 0, 0, 0, 0, 0, 0],
        CHOP: [100, 1, 0, 64, 0, 0, 0, 64] + [0] * 8,
        MSAMP: [64, 1, 127, 100, 0, 64, 64, 64] + [64, 64, 0, 0, 0, 0, 0, 0]}


CLICK = 1 << 29


def four(w, slot):
    w.lib.fc_select(SD)
    w.lib.sc_set_machine(SD, slot)
    w.sim.run(2000)


def plays(w, slot, ms=900, note=60, **over):
    words = list(FOUR[slot])
    for k, v in over.items():
        words[int(k[1:]) & 7 if int(k[1:]) < 9 else int(k[1:]) - 1] = v
    at = len(w.pi.heard(0)[0])
    w.lib.fc_voice(SD_VOICE - 4, SD, 1, 110, 0, blk(*(v << 8 for v in words)), note)
    w.sim.run(ms)
    out = w.pi.heard(0, at)
    assert max(v for n, v in enumerate(loud(out)) if n != SD_VOICE) < QUIET
    return out[SD_VOICE]


def peak(c):
    return max(map(abs, c), default=0)


def sounding(c):
    on = [n for n, v in enumerate(c) if abs(v) > QUIET]
    return c[on[0] + 480:on[-1] - 480]


def test_granular_plays_a_row_of_the_pool(w):
    four(w, GRANULAR)
    assert peak(plays(w, GRANULAR)) < QUIET                        # the row is empty yet
    fill(w, 1, "tone")
    assert peak(plays(w, GRANULAR)) > LOUD, why(w)
    assert peak(plays(w, GRANULAR, p1=0, ms=3000)[-RATE:]) < QUIET  # OFF, once the grains have gone


@pytest.mark.parametrize("name,channel", [("IN", 10), ("MAIN", 0), ("SD", 3), ("CY-CB", 9)])
def test_granular_hears_the_rytm_by_its_row(w, name, channel):
    four(w, GRANULAR)
    said = asks(w, f"pool=smp:input:A001:{name}")
    assert "row" not in said and "TYPE" not in said, said
    w.sim.run(1000)
    assert peak(plays(w, GRANULAR)) < QUIET                        # nothing to hear
    w.pi.input(0, channel, 200, CLICK)
    assert peak(plays(w, GRANULAR)) > QUIET, why(w)
    w.pi.input(0, channel, 0, 0)
    w.sim.run(3000)
    w.pi.input(0, 5, 200, CLICK)                                  # another voice of the Rytm's
    assert peak(plays(w, GRANULAR)) < QUIET


def test_live_in_passes_audio_in(w):
    four(w, LIVEIN)
    assert peak(plays(w, LIVEIN)) < QUIET
    w.pi.input(0, 10, 200, CLICK)
    assert peak(plays(w, LIVEIN, p1=0)) > QUIET, why(w)            # INPT L
    assert peak(plays(w, LIVEIN, p1=40, ms=2000)[-RATE // 2:]) < QUIET   # R


def test_chops_trig_plays_slc_and_the_notes_from_there(w):
    four(w, CHOP)
    fill(w, 1, "steps")
    plays(w, CHOP)                                                # the first time it may still have to be read
    for knob, note, k in ((0, 60, 0), (8, 60, 4), (0, 63, 3)):    # SLC counts in twos: 8 is slice 5
        c = sounding(plays(w, CHOP, p2=knob, note=note, ms=600))
        assert pitch(c) == pytest.approx(tone(k), rel=0.02), (knob, note)
        assert len(c) < SLICE


def test_a_sequenced_step_on_chop_plays_the_slice_of_its_note(w):
    """The step's note is 60: with sixteen slices the 13th, where a trig of the Rytm's plays the first"""
    scale(w)
    four(w, CHOP)
    fill(w, 1, "steps")
    w.tap("UP", "TRIG")
    w.sim.run(300)
    w.tap("YES")
    w.sim.run(1000)
    assert w.said(0x2E)[-1][2:4] == [1 << SD, 0]
    w.tap("T1")
    for k, v in enumerate(FOUR[CHOP]):                            # the sound has what its voice is given
        w.lib.fc_word(SD, 9 + k, v << 8)
    w.lib.fc_voice(1, SD, 0, 0, 0, blk(*(v << 8 for v in FOUR[CHOP])), 60)
    w.sim.run(1500)                                               # the row is read
    at = len(w.pi.heard(0)[0])
    w.play(8)
    c = w.pi.heard(0, at)[SD_VOICE]
    assert peak(c) > LOUD, why(w)
    assert pitch(sounding(c)) == pytest.approx(tone(12), rel=0.02)


def test_multisample_plays_an_instrument_of_the_card(w):
    four(w, MSAMP)
    said = asks(w, "pool=inst:set:A001:/shared/Samples/keys.sfz")
    assert "NO SUCH" not in said, said
    w.sim.run(3000)
    plays(w, MSAMP)
    assert pitch(sounding(plays(w, MSAMP))) == pytest.approx(HZ, rel=0.02), why(w)
    w.sim.run(1500)
    assert pitch(sounding(plays(w, MSAMP, note=72, ms=400))) == pytest.approx(2 * HZ, rel=0.02)


def test_chops_editor_has_the_sample_before_the_first_trig(w):
    """Its page is the same before the track has ever played and after: the slices, and not NO SAMPLE ON SRC."""
    fill(w, 1, "steps")
    four(w, CHOP)
    w.lib.fc_word(SD, 10, 1 << 8)                                 # SRC, turned to A001
    w.sim.run(1500)
    for flags in (1, 16):                                         # a push of C, and its release
        assert w.lib.sc_push(w.lib.sc_src_id(CHOP, 2), 0, 2, flags)
    w.sim.run(2500)
    before = w.pic()
    assert peak(w.pi.heard(0)[SD_VOICE]) < QUIET                  # it has not played
    plays(w, CHOP, ms=3000)
    assert w.pic() == before and any(before), why(w)


# ---- the card in the Rytm's sample browser (box/browse.c and Library's box_browser)
def browser(w, folder):
    """The folder as the Rytm's browser gets it: {name: (its place, its size, the folder it is, or -1)}."""
    w.lib.sc_drive_entry.restype = ctypes.c_char_p
    assert w.sim.until(lambda: w.lib.sc_drive_list(folder) >= 0, 5000), why(w)
    out = {}
    for i in range(w.lib.sc_drive_list(folder)):
        size, to = ctypes.c_uint32(), ctypes.c_int()
        name = w.lib.sc_drive_entry(folder, i, ctypes.byref(size), ctypes.byref(to))
        out[name.decode()] = (i, size.value, to.value)
    return out


def test_load_to_proj_in_the_rytms_browser_fills_a_row_that_plays(w):
    top = browser(w, 0)
    assert list(top) == ["Kits", "high", "long", "steps", "tone"] and top["tone"][1:] == (44 + 2 * RATE, -1)
    assert w.lib.sc_drive_load(0, top["tone"][0]) == 1
    w.sim.run(1500)
    machine(w, DSPS, 1)
    out = hit(w, 1, 1600)
    assert loud(out)[SD_VOICE] > LOUD and pitch(out[SD_VOICE]) == pytest.approx(HZ, rel=0.01), why(w)


def pi_again(w):
    """the Pi with its card, started again"""
    w.link.cut()
    w.sim.run(20)                                                 # what was under way
    w.sim._ends.remove(w.pi)
    w.pi.close()
    w.sim.run(15_000)                                             # the box notices
    w.link.mend()
    w.pi = rtloop.LoopPi(w.sim, 1, ins=len(DESC["in"]), outs=len(DESC["out"]), card=w.card)
    w.pi.attach(w.link)


def test_a_subfolder_open_while_the_pi_starts_again_comes_back_by_itself(w):
    kits = browser(w, 0)["Kits"][2]
    deep = browser(w, kits)["808"][2]
    was = browser(w, deep)
    assert list(was) == ["deep"] and w.lib.sc_drive_parent(deep) == kits
    pi_again(w)
    assert browser(w, deep) == was and w.lib.sc_drive_load(deep, 0) == 0
    assert w.sim.until(lambda: w.lib.sc_library() == NONE14, 90_000), why(w)
    assert w.sim.until(lambda: w.lib.sc_drive_load(deep, 0) == 1, 120_000), why(w)      # all the files go over again first, 92 s with MASTER's
    assert browser(w, deep) == was
    up = w.lib.sc_drive_parent(deep)
    assert list(browser(w, up)) == ["808"] and w.lib.sc_drive_parent(up) == 0


def edit_opened(w):
    """a push of B on SRC, and its release: what SAMPLE EDIT shows"""
    for flags in (1, 16):
        assert w.lib.sc_push(w.lib.sc_src_id(DSPS, 1), 0, 1, flags)
    w.sim.run(3000)
    return w.pic()


@pytest.mark.parametrize("struck", [False, True])
def test_sample_edit_opens_the_row_smp_shows(w, struck):
    """SMP turned, and the pad struck before the turn went out by itself: the trig brings the row to the voice alone, and
    SAMPLE EDIT asks what the knob holds. A turn to another row and back was the way out of NO SAMPLE."""
    w.lib.fc_select(SD)
    w.lib.sc_set_machine(SD, DSPS)
    w.sim.run(1500)
    fill(w, 1, "tone")
    nothing = edit_opened(w)
    w.tap("NO")
    w.sim.run(1500)
    w.lib.fc_word(SD, SMP, 1 << 8)
    if struck:
        assert loud(hit(w, 1, 500))[SD_VOICE] > LOUD, why(w)
    w.sim.run(1500)
    assert edit_opened(w) != nothing, why(w)
