// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/list_turn.h - a list's step from an encoder's turns: upstream core/ui/pages.cpp's list_turn and
// list_turn_long (sidecar-firmware ace19d7; declared in ui/page.h), for the services whose pages turn lists. Included once
// in a blob, which has now_ms().
#pragma once
#include "platform.h"
#include "ui/page.h"

namespace core {
namespace ui {
namespace {
struct ListKnob {
  uint32_t turn_ms = 0, step_ms = 0;   // the last report, the last step
  int acc = 0;                         // the counts since the last step, signed as the turn
};
ListKnob list_knobs[9];   // A..H, DATA
}  // namespace

int list_turn(int e, int delta, int n) {
  if (!delta) return delta;
  const int dir = delta > 0 ? 1 : -1;
  if (e < 0 || e > 8) return dir;
  ListKnob& k = list_knobs[e];
  const uint32_t ms = now_ms();
  const bool rest = ms - k.turn_ms >= kListRestMs;
  k.turn_ms = ms;
  if (rest || (k.acc > 0) != (delta > 0)) k.acc = 0;
  k.acc += delta;
  const bool at_once = rest && !(n > 0 && n <= kListSmall);   // (a small list: a touch after a rest is no step)
  if (!at_once && ((k.acc < 0 ? -k.acc : k.acc) < kListCounts || ms - k.step_ms < kListGapMs)) return 0;
  k.acc = 0, k.step_ms = ms;
  return dir;
}

int list_turn_long(int e, int delta) {
  return list_turn(e, delta) * ((delta < 0 ? -delta : delta) >= kListFastCounts ? kListFast : 1);
}
}  // namespace ui
}  // namespace core
