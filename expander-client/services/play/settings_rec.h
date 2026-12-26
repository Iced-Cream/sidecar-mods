// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/settings_rec.h - the project's sequencer settings as Play's record has them (upstream's tracks.txt): the
// record quantise, the pins and every track's default poly config. Play keeps it; Library takes it into a project bundle
// and out of one (../library/kit_texts.h).
#pragma once
#include <stdint.h>

namespace settings_rec {
constexpr int kKey = 0x200, kTracks = 12, kEach = 8, kBytes = 5 + kEach * kTracks;   // of scope 0
constexpr uint8_t kVersion = 1;
// version, quant, pin_seq, pin_extra's low and high byte, then a track's voices, alloc, unison, detune, spread, group,
// oct (signed), chord
constexpr uint8_t kMost[kEach] = {8, 2, 8, 127, 127, 4, 3, 1};   // seq.h kMaxVoicesCfg ..; oct is -3..3
}  // namespace settings_rec
