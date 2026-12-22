// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/sample_rows.h - what the sample machines (dsps/) and LIBRARY (library/) say to each other, by
// EXB_EV_MSG in 7-bit bytes: library/library_svc.cpp's head has the messages.
#pragma once
#include <stdint.h>

namespace rows {
constexpr int kRows = 8 * 127;        // upstream's SAMPLES pool: 8 banks of 127 rows; row 0 is none
constexpr uint16_t kNoSlot = 0x3FFF;
constexpr uint16_t kFromMod = 0x3FFF; // EXB_EV_MSG's a for bytes from the mod

inline void put14(uint8_t* o, uint32_t v) { o[0] = v & 127, o[1] = v >> 7 & 127; }
inline uint32_t get14(const uint8_t* d) { return (uint32_t)(d[0] & 127) | (uint32_t)(d[1] & 127) << 7; }
inline void put5(uint8_t* o, uint32_t v) {
  for (int i = 0; i < 5; ++i) o[i] = (uint8_t)(v >> (7 * i) & 127);
}
inline uint32_t get5(const uint8_t* d) {
  uint32_t v = 0;
  for (int i = 0; i < 5; ++i) v |= (uint32_t)(d[i] & 127) << (7 * i);
  return v;
}
}  // namespace rows
