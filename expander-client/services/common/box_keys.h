// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/box_keys.h - the box's keys as upstream's pages know them: by the OS's codes. The profile numbers the
// keys its own way and names them, so a page's service reads the names once.
#pragma once
#include <stdint.h>
#include <string.h>

#include "exb.h"

namespace box_keys {
constexpr int kEntry = 0x07;                 // the profile's KEY entries, a key each: u8 code, then its name (docs/WIRE.md)
constexpr int kKeys = 128;
constexpr uint8_t kNone = 0xFF;              // not a page's
enum : int { kRight = 0x41, kUp = 0x42, kDown = 0x43, kNo = 0x45, kPush = 0x70, kPage = 0x84, kFunc = 0x80 };   // upstream's codes (the OS's); kPush: A's

struct Name {
  const char* name;
  uint8_t code;
};
// The keys a page may take, by the profile's names. RECORD, PLAY and STOP stay the box's
inline const Name kNames[] = {
  {"FX", 0x10}, {"TRIG", 0x30}, {"SRC", 0x31}, {"SMPL", 0x32}, {"FLTR", 0x33}, {"AMP", 0x34}, {"LFO", 0x35},
  {"LEFT", 0x40}, {"RIGHT", 0x41}, {"UP", 0x42}, {"DOWN", 0x43}, {"YES", 0x44}, {"NO", 0x45}, {"PUSH LEVEL", 0x78},
  {"FUNC", 0x80}, {"SONG", 0x81}, {"CHAIN", 0x82}, {"PAGE", 0x84}};

inline uint8_t find(const char* s) {
  if (s[0] == 'T' && s[1] >= '0' && s[1] <= '9') {
    int n = 0;
    const char* p = s + 1;
    for (; *p >= '0' && *p <= '9'; ++p) n = n * 10 + (*p - '0');
    return !*p && n >= 1 && n <= 16 ? (uint8_t)(n - 1) : kNone;
  }
  if (!memcmp(s, "PUSH ", 5) && s[5] >= 'A' && s[5] <= 'H' && !s[6]) return (uint8_t)(kPush + s[5] - 'A');
  for (const Name& n : kNames) {
    int k = 0;
    while (n.name[k] && n.name[k] == s[k]) ++k;
    if (!n.name[k] && !s[k]) return n.code;
  }
  return kNone;
}

struct Table {
  uint8_t code[kKeys];                       // the profile's key -> upstream's code
  int next;                                  // the profile's key to read, kKeys: all are

  void reset() { memset(code, kNone, sizeof code), next = 0; }
  bool reading() const { return next < kKeys; }
  void read() {                              // a few a step
    for (int n = 0; n < 8 && next < kKeys; ++n) {
      uint8_t b[1 + 20 + 1] = {};
      if (exb_profile(kEntry, next++, b, sizeof b - 1) < 2) next = kKeys;
      else if (b[0] < kKeys) code[b[0]] = find((const char*)b + 1);
    }
  }
};
}  // namespace box_keys
