// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/voice_words.h - what LIBRARY hears of a voice (../common/look.h), put together: GRANULAR's pictures, for the
// Rytm's SRC page (src_page.h) and the touchscreen (touch_look.h), which want its outline at their own widths.
#pragma once
#include <stdint.h>
#include <string.h>

#include "../common/look.h"

namespace words {
inline uint32_t r32(const uint8_t* d) { return d[0] | (uint32_t)d[1] << 8 | (uint32_t)d[2] << 16 | (uint32_t)d[3] << 24; }
inline uint16_t r16(const uint8_t* d) { return (uint16_t)(d[0] | d[1] << 8); }
inline float rf(const uint8_t* d) { const uint32_t u = r32(d); float f; return memcpy(&f, &u, 4), f; }

constexpr int kOwn = 64;                     // the grains of one instance
struct Cloud {
  uint8_t flags, n;
  uint16_t source;
  float head;
  struct { uint16_t at; uint8_t amp, rev; } g[kOwn];
};
// A picture as it comes, and the last whole one. kLine: whose outline it takes
template <int kCols, char kLine>
struct CloudIn {
  Cloud c, in;
  uint8_t tag;
  int got, cols;
  int16_t o[kCols][2], oin[kCols][2];
  bool any, outlined;

  void forget() { any = outlined = false, got = -1, in.n = 0; }
  void msg(const uint8_t* d, uint32_t n) {
    if (d[1] == 'S') {
      if (n < 12) return;
      tag = d[2], got = 0, cols = 0;
      in.flags = d[3], in.n = d[4] < kOwn ? d[4] : kOwn, in.source = r16(d + 6), in.head = rf(d + 8);
      return;
    }
    if (n < 3 || d[2] != tag || got < 0) return;
    if (d[1] == 'G' && n >= 4 && d[3] == got)
      for (uint32_t i = 4; i + 4 <= n && got < in.n; i += 4, ++got) in.g[got] = {r16(d + i), d[i + 2], d[i + 3]};
    if (d[1] == kLine && n >= 4 && d[3] == cols)
      for (uint32_t i = 4; i + 4 <= n && cols < kCols; i += 4, ++cols) oin[cols][0] = (int16_t)r16(d + i), oin[cols][1] = (int16_t)r16(d + i + 2);
    if (d[1] != 'E') return;
    if (got == in.n) {
      if (cols == kCols) memcpy(o, oin, sizeof o), outlined = true;
      else if (!any || in.source != c.source) outlined = false;
      c = in, any = true;
    }
    got = -1;
  }
};
}  // namespace words
