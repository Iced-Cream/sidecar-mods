// SPDX-License-Identifier: GPL-3.0-or-later
// services/fx/clock.h - upstream's MIDI clock word (core/fx/stutter_fx.h ClockWord, sidecar-firmware ace19d7) from the
// runtime's CLOCK: SPACE and STUTTER read their tempo and grid from it. Upstream counts the box's 24 ticks a beat as they
// arrive; here the ticks are worked out from the tempo and the last clock mark, so they carry no MIDI jitter and the tempo
// is known while the box is stopped too.
#pragma once
#include "fx/stutter_fx.h"
#include "svc.h"

namespace fxs {

struct Clock {
  uint64_t phase = 0;                  // while stopped: the part of a tick gone, in kTick-ths
  static constexpr uint64_t kTick = 1200000;   // a tick is kTick / tempo frames: 48000 x 60 / 24, the tempo in tenths of a BPM
  int32_t pos = -1;                    // the song position's tick
  uint32_t ticks = 0;
  uint32_t starts = 0;

  uint32_t word(uint64_t frame, uint32_t n) {   // for the block of n frames at stream frame `frame`
    struct exb_clock c = {};
    exb_clock(&c);
    if (!c.tempo) return 0;            // the box has not said: as upstream before a tick
    const bool run = c.state == EXB_PLAY && frame >= c.step_frame;
    if (run) {
      const int32_t p = (int32_t)((c.step * 6u + (frame - c.step_frame) * c.tempo / kTick) & 0xFFFFFFu);
      if (c.starts != starts || pos < 0) starts = c.starts, pos = p, ++ticks;
      else if (p > pos) ticks += (uint32_t)(p - pos > 64 ? 1 : p - pos), pos = p;
      else if (p < pos - 2) pos = p, ++ticks;   // (a mark a little early or late: the tick is not counted twice)
      phase = 0;
    } else {
      phase += (uint64_t)n * c.tempo;
      ticks += (uint32_t)(phase / kTick), phase %= kTick;
    }
    return core::fx::ClockWord::pack(pos, ticks, run);
  }
};

}  // namespace fxs
