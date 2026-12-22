// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/shim/voices.h - the two things upstream's arpeggiator reads of a voice (core/voices.h V): its machine is
// 6-OP FM (a trig plays its CHD chord), its machine is MIDI. Kept by voice.cpp from the mod's 33.
#pragma once
#include "machines.h"
namespace core {
struct V {
  bool fm, mi;
};
extern V v[kVoices];
inline void voice_wake(int) {}   // upstream: the voice renders from now on. A TRIG does that here
}  // namespace core
