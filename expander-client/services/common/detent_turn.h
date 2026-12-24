// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/detent_turn.h - a knob's step past its centre: upstream core/ui/pages.cpp's detent_step (sidecar-firmware
// ace19d7; declared in ui/page.h), less its scope of a voice, for the services whose pages have a value with a middle.
// Included once in a blob, which has now_ms().
#pragma once
#include "platform.h"
#include "ui/page.h"

namespace core {
namespace ui {
namespace {
struct Detent {
  const void* key = nullptr;   // the parameter held on its centre, null none
  int acc = 0;                 // the counts pushed into the detent since it caught, signed as the turns
  uint32_t ms = 0;             // the last of them
};
Detent detents[9];             // A..H, DATA
constexpr uint32_t kDetentIdleMs = 1500;   // left alone this long, the detent holds again from its centre
}  // namespace

int detent_step(int e, const void* key, int v, int step, int neutral, bool coarse) {
  Detent& d = detents[e < 0 || e > 8 ? 8 : e];
  if (!step) return v;
  if (v == neutral) {   // held on the centre (landed there, or found there): the turns push into the detent
    const uint32_t now = now_ms();
    if (d.key != key || now - d.ms >= kDetentIdleMs) d.key = key, d.acc = 0;
    d.ms = now;
    if (coarse) {   // FUNC: a coarse step leaves the centre whole (a tune's octave stays one)
      d.key = nullptr, d.acc = 0;
      return neutral + step;
    }
    d.acc += step;
    if (d.acc >= -kDetentCounts && d.acc <= kDetentCounts) return neutral;
    const int out = d.acc > 0 ? neutral + d.acc - kDetentCounts : neutral + d.acc + kDetentCounts;
    d.key = nullptr, d.acc = 0;
    return out;
  }
  const int nv = v + step;
  if ((v < neutral && nv >= neutral) || (v > neutral && nv <= neutral)) {   // crosses or lands: stops
    d.key = key, d.acc = 0, d.ms = now_ms();
    return neutral;
  }
  if (d.key == key) d.key = nullptr;
  return nv;
}
}  // namespace ui
}  // namespace core
