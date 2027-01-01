// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/samp/preview.h - of upstream core/samp/preview.h (sidecar-firmware ace19d7) what the file browser of the list
// on knob A takes: a file of the card played once, at a level that is a setting. ../../file_preview.h does it.
#pragma once
#include <stdint.h>

namespace core {
namespace preview {
constexpr uint32_t kMaxSeconds = 10;
constexpr int kLevelMinDb = -40, kLevelMaxDb = -6, kLevelDefDb = -9;
enum State : uint8_t { kIdle, kOpening, kHeader, kLoading, kDone, kFailed };
struct Status {
  State st;
  bool play;                                     // false: only what the file is
  uint32_t rate, frames;
  uint16_t ch, bits;
};
int start(const char* path);                     // -1 refused, an input or a built-in for one
int info(const char* path);
void stop();
bool sounding();
const Status& status();
void set_level_db(int db);
int level_db();
}  // namespace preview
}  // namespace core
