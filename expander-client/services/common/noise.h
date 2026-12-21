// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/noise.h - a short stereo noise in the shared part, for stress() of the machines that read the pool: no
// pool slot can be read there, so the worst state reads this in a slot's place.
#pragma once
#include "row_slots.h"

namespace noise {

constexpr uint32_t kFrames = 1u << 14;    // 64 KB: past the first cache, as a sample is
constexpr uint16_t kSlot = 0xFFFE;        // no pool slot has this number
struct Shared {
  int16_t pcm[2 * (kFrames + 1)];         // (and a guard frame)
};
constexpr uint32_t kSharedBytes = sizeof(Shared) + 64;
inline const void* init(void*) {
  Shared* s = (Shared*)exb_alloc(sizeof(Shared));
  if (!s) return nullptr;
  uint32_t x = 1;
  for (int16_t& v : s->pcm) x = x * 1664525u + 1013904223u, v = (int16_t)((int32_t)x >> 17);
  return s;
}
inline rows::Pcm pcm(const void* shared) { return rows::Pcm{((const Shared*)shared)->pcm, kFrames, 48000.0f, 2}; }

}  // namespace noise
