// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/midi_mod.h - how Modulation moves the words of the MIDI machine, which Play has: the machine has no
// instance that the runtime could modulate (exb_mod_scale). Messages between the two, all from kOp:
//
//   to Modulation  kTracks tracks(2)           the tracks on the machine, a bit each: when it changes and at a grant
//                  kWords voice, 16 x two      a voice's words as the box has them, 0..16383: after that, and when one changed
//                  kNotes tracks(2)            the tracks that got a note: LFOs on TRIG start again, and sidechains pump
//   to Play        kMoves all, Entry ...       the words moved otherwise than before; all 1: the others are not moved now
//
// Numbers are little endian. kMoves goes out at most once a step of Modulation's, a millisecond, and only with what changed.
#pragma once
#include <stdint.h>

namespace midi_mod {
constexpr uint8_t kOp = 'W', kTracks = 'T', kWords = 'W', kNotes = 'N', kMoves = 'M';
constexpr int kVoices = 8, kPs = 16;
struct Entry {
  uint8_t at, pad;                            // voice << 4 | P - 1
  uint16_t scale;                             // of EXB_MOD_ONE, as exb_mod_scale's
  int16_t offset;                             // 1/128 of a step
};
static_assert(sizeof(Entry) == 6, "as it is sent");
}  // namespace midi_mod
