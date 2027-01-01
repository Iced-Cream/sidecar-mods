// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/tap.h - the newest sound of one point of an effect's instance, for the web page's spectrum: Modulation asks
// for it ('K' 'S' which, which point is the service's own matter) and reads it back with exb_view(), where upstream's audio
// side writes into pi/engine/spectrum.h's Tap (sidecar-firmware ace19d7). An instance that is not asked copies nothing: one
// compare a block. Asked, it puts one mono sample a frame by, until kGoOn frames after the last ask.
//
// The samples stand in chunks of kChunk frames by the box's stream frame, so those of several instances line up. A view's id
// is the chunk's number (number()); a chunk the instance slept through is none (-1), frames it slept through are silence. A
// reader takes chunks that are past, and the ring holds kChunks of them: nothing is waited for and nothing tears.
#pragma once
#include <stdint.h>
#include <string.h>

#include "exb.h"

namespace tap {
constexpr uint8_t kAsk[2] = {'K', 'S'};
constexpr uint32_t kGoOn = 24000;
constexpr int kChunk = 256, kChunks = 16, kHalf = kChunk / 2;
enum Point : uint8_t { kStrip, kPost };         // the strip's own sound after its EQ; what it puts on the POST pair

inline uint32_t number(uint64_t frame) { return (uint32_t)(frame / kChunk) & 0x7FFFFFFF; }

struct Tap {
  uint32_t left;                                // frames to go, 0: off
  uint8_t point;
  uint32_t held[kChunks];                       // each place's chunk, its number + 1
  int16_t x[kChunks][kChunk];

  bool on(Point p) const { return left && point == p; }
  // A message to the instance: true, it was the ask
  bool asked(const exb_event& e) {
    const uint8_t* d = (const uint8_t*)e.data;
    if (e.n != 3 || d[0] != kAsk[0] || d[1] != kAsk[1]) return false;
    if (point != d[2]) memset(held, 0, sizeof held);
    return point = d[2], left = kGoOn, true;
  }
  // n frames from stream frame `frame` on; f(i): the sample, 1 full scale
  template <class F>
  void add(uint64_t frame, uint32_t n, F f) {
    for (uint32_t i = 0; i < n;) {
      const uint32_t c = number(frame + i), at = (uint32_t)((frame + i) % kChunk);
      int16_t* to = x[c % kChunks];
      if (held[c % kChunks] != c + 1) memset(to, 0, sizeof x[0]), held[c % kChunks] = c + 1;
      for (uint32_t k = at; k < (uint32_t)kChunk && i < n; ++k, ++i) {
        const float v = f(i) * 32767.0f;
        to[k] = (int16_t)(v > 32767.0f ? 32767.0f : v < -32767.0f ? -32767.0f : v);
      }
    }
  }
  void block(uint32_t n) { left = left > n ? left - n : 0; }
  // The service's view()
  int view(int id, struct exb_view* v) const {
    const uint32_t c = (uint32_t)id;
    if (id < 0 || held[c % kChunks] != c + 1) return -1;
    static_assert(sizeof v->peaks >= kChunk && sizeof v->text >= kChunk, "half a chunk each");
    v->kind = EXB_VIEW_PEAKS;
    memcpy(v->peaks, x[c % kChunks], kChunk), memcpy(v->text, x[c % kChunks] + kHalf, kChunk);
    return 0;
  }
};
// Adds a view's chunk to `to`, kChunk samples
inline void take(const struct exb_view& v, float* to) {
  int16_t x[kChunk];
  memcpy(x, v.peaks, kChunk), memcpy(x + kHalf, v.text, kChunk);
  for (int i = 0; i < kChunk; ++i) to[i] += (float)x[i] * (1.0f / 32767.0f);
}
}  // namespace tap
