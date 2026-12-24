// SPDX-License-Identifier: GPL-3.0-or-later
// What upstream's stream_voice.h takes from the card, for stream_check.cpp: a file in memory
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
namespace core {
struct File {
  const uint8_t* d = nullptr;
  uint64_t n = 0, at = 0;
  bool isOpen() const { return d; }
  void close() { d = nullptr; }
  bool seekSet(uint64_t p) { return p <= n && (at = p, true); }
  int read(void* o, size_t k) {
    if (k > n - at) k = n - at;
    memcpy(o, d + at, k), at += k;
    return (int)k;
  }
};
}  // namespace core
namespace card {
struct FileRec {
  char name[1];
  uint16_t channels, bits;
  uint32_t data_offset, data_len, rate;
};
struct Index {
  bool file(int, int, FileRec*) { return false; }
  bool open(int, const FileRec&, core::File*) { return false; }
};
}  // namespace card
