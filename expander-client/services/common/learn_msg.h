// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/learn_msg.h - MIDI learn as another service of the mod sees it (LIBRARY's MIDI page): MODULATION (request
// req::kModulation) answers each of these with the State.
//   'M' 'I' kAsk  0
//   'M' 'I' kArm  what     the next controller is for this, in place of the one it has
//   'M' 'I' kStop 0        no controller is waited for any more
//   'M' 'I' kClear 0       every learned controller goes, those of other targets too
//                   ->     'M' 'I', then the State (the QPERF FADER setting is set by 'M' 'K' mode)
#pragma once
#include <stdint.h>

namespace learn_msg {
enum Op : uint8_t { kAsk, kArm, kStop, kClear };
enum QpMode : uint8_t { kQpMutedOnly, kQpOff, kQpAlways };   // while its macros are muted (FUNC + QPER), never, always
constexpr int kWhats = 3;                    // the MORPH fader, scene A, scene B
struct Route { uint8_t set, cc, ch; };       // ch 0..15
struct State {
  uint8_t waiting;                           // what a controller is waited for + 1, 4 another target; 0 none
  uint8_t last;                              // what the last one was learned for, the same way; 0 none, or there was no room
  uint8_t locked;                            // the box's record is a newer version's: nothing is kept
  uint8_t n;                                 // how many there are
  Route route[kWhats];                       // the newest of each
  uint8_t qperf;                             // the QUICK PERF knob as the MORPH fader: a QpMode
};
static_assert(sizeof(State) == 14, "bytes only");
}  // namespace learn_msg
