// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/samp/sedit_io.h - in place of upstream core/samp/sedit_io.h (sidecar-firmware ace19d7): the sample
// editor's card side, what sedit.cpp calls of it. The card is read and written by the runtime's file jobs, one at a time, and a
// step decodes or encodes at most kBite frames; the errors, their words and the names are upstream's (../../sedit_io.cpp).
//
// A copy is written into a file of the service's own and moved to its place once it is whole, as a take is (../../sampler.h).
#pragma once
#include <stdint.h>

#include "../../index.h"

namespace core {
namespace cardq {
constexpr int kPathMax = ::card::kPath;
}  // namespace cardq
namespace sedit {
enum : int { kErrOpen = -1, kErrFormat = -2, kErrLong = -3, kErrRam = -4, kErrWrite = -5, kErrExists = -6, kErrName = -7,
             kErrBusy = -8 };
const char* err_text(int err);
constexpr uint32_t kBite = 1024;

// "<folder>/<stem>-ed<N>.wav", N one past the highest there. A folder of upstream's card is below /shared here
struct Namer {
  int begin(const char* src_path, char* out, int cap, const char* sfx = "-ed", bool make_dir = false);
  int step();                    // 1 still listing, 0 done, -1 too long, -2 no such folder
  uint32_t waits = 0;            // steps that only waited

 private:
  char* out_;
  int cap_, folder_, stem_, best_;   // folder_, stem_: characters of src_
  uint32_t from_;
  bool make_;
  char src_[cardq::kPathMax], sfx_[8];
};
struct Loader {
  int begin(const char* path, bool allow_float = false);
  int step();                    // 1 more, 0 done, < 0 an error
  uint32_t loaded() const { return frame_; }
  uint32_t waits = 0;
  float* x = nullptr;            // block blk, the caller's once it is done
  uint32_t frames = 0, rate = 0;
  uint8_t ch = 0, bits = 0;
  int blk = -1;

 private:
  int over(int err);
  char path_[cardq::kPathMax];
  uint8_t st_;
  bool float_;
  uint16_t format_;
  uint32_t frame_, frame_bytes_, data_, piece_, used_;   // piece_, used_: frames of the piece read, and decoded
};
struct Saver {
  int begin(const char* target, const float* x, int ch, int bits, uint32_t rate, uint32_t frames, bool table = false);
  int step();
  uint32_t written() const { return pos_; }
  uint32_t waits = 0;

 private:
  char target_[cardq::kPathMax];
  const float* x_;
  int ch_, bits_;
  uint32_t rate_, frames_, pos_, filled_;
  uint8_t st_;
  bool table_;
};
}  // namespace sedit
}  // namespace core
