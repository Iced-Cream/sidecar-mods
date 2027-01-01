// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/meters.h - the peaks of the touchscreen's INSERTS and MASTER pages and of the web page's meters: Modulation
// asks an effect's instance ('K' 'P') with each view it makes, and is answered 'K' 'P' <two peaks, 0..127> <the two again and a
// third value, u16 each, 65535 full>, those since it asked last. The third is the service's own: TRACK OUT's own channel, MASTER's
// limiter. An instance that nobody asks measures nothing.
#pragma once
#include <math.h>
#include <stdint.h>

#include "exb.h"

namespace meters {
constexpr uint8_t kAsk[2] = {'K', 'P'};
constexpr int kAnswer = 10;                    // bytes
constexpr uint32_t kGoOn = 24000;               // frames it measures on after it was asked

struct Peaks {
  float p[3];
  uint32_t left;                                // frames to go, 0: off
  bool on() const { return left != 0; }
  // A message to the instance: true, it was the question
  bool asked(const exb_event& e) {
    const uint8_t* d = (const uint8_t*)e.data;
    if (e.n != 2 || d[0] != kAsk[0] || d[1] != kAsk[1]) return false;
    uint8_t m[kAnswer] = {kAsk[0], kAsk[1], level(p[0]), level(p[1])};
    for (int k = 0; k < 3; ++k) {
      const uint32_t v = (uint32_t)(p[k] >= 1.0f ? 65535.0f : p[k] * 65535.0f);
      m[4 + 2 * k] = (uint8_t)v, m[5 + 2 * k] = (uint8_t)(v >> 8);
    }
    exb_send(e.a, EXB_EV_MSG, 0, 0, m, sizeof m, 0);
    p[0] = p[1] = p[2] = 0.0f, left = kGoOn;
    return true;
  }
  void add(int k, const float* x, uint32_t n, float full) {
    float a = p[k] * full;
    for (uint32_t i = 0; i < n; ++i) {
      const float b = fabsf(x[i]);
      a = b > a ? b : a;
    }
    p[k] = a / full;
  }
  void block(uint32_t n) { left = left > n ? left - n : 0; }

 private:
  static uint8_t level(float x) { return (uint8_t)(x >= 1.0f ? 127 : x * 127.0f); }
};
}  // namespace meters
