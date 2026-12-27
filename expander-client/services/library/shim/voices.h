// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/voices.h - of upstream core/voices.h (sidecar-firmware ace19d7) what page_chop.cpp and the sample
// editor take. Which voices play CHOP, for a page that no track was named for: in the port one always is. A voice's knobs, and
// the editor's buffer in place of its sample: ../sedit_live.cpp.
#pragma once
#include <stdint.h>

#include "machines.h"

namespace core {
struct VoiceKnobs {
  int vi;
  float operator[](int k) const;              // P(k + 1) of the track that plays it, 0..127.99
};
struct VoiceTable {
  int vi;
  operator bool() const;                      // a track plays WAVETABLE on it
};
struct Voice {
  const void* cp;
  VoiceKnobs p;
  VoiceTable wt;
};
struct AllVoices {
  constexpr Voice operator[](int vi) const { return {nullptr, {vi}, {vi}}; }
};
inline constexpr AllVoices v;

struct DspOverride {
  const int16_t* pcm;
  uint32_t frames;
  float rate;
  uint8_t ch;
  int slot;                                   // the row, as LIBRARY's voices count them
  int32_t fa, fb;                             // fa < 0: the track's STA..END
};
void dsps_override(int vi, const DspOverride* o);
bool dsps_reads(const int16_t* lo, const int16_t* hi);
inline void dsps_detach_idle(const int16_t*, const int16_t*) {}   // (a voice looks its buffer up anew each block)
void dsps_preview(int vi, uint32_t a, uint32_t b);
}  // namespace core
