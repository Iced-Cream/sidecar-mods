// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/loopfind.h - the loop of a sustained sound, found in bites a control step has room for. It gives what
// sidecar-firmware ace19d7 core/samp/dsp.cpp's sustained() and find_loop() give for the same frames
// (tests/library/samp_check.cpp). Their sums over a whole loop are taken from sums kept every kBlock frames, which is
// what makes a bite short: a level can differ from theirs in a float's last bit.
#pragma once
#include <stdint.h>

#include "../../upstream/core/samp/dsp.h"

namespace loopfind {

constexpr uint32_t kMost = 48000 * 15;    // frames of a sustained part: of the longest note, 20 s, what upstream looks at
constexpr uint32_t kBlock = 64;
constexpr uint32_t kWindow = 4096, kLagLo = core::samp::kRate / 2000, kLagHi = core::samp::kRate / 30, kSeam = 32;

struct Finder {
  float x[kMost];                         // the part, given in order
  uint32_t n;
  core::samp::Loop loop;

  void clear() { n = 0, sums[0] = 0, run = 0; }
  void feed(const float* from, uint32_t stride, uint32_t count);   // as much as there is room for
  bool sustained() const;
  void begin(uint32_t min_ms, float max_score);
  bool step();                            // true: over, `loop` is it (frames of x)

 private:
  double energy(uint32_t a, uint32_t b) const;
  float rms(uint32_t a, uint32_t b) const;
  void lags();
  void seams();
  double sums[kMost / kBlock + 1], run;   // sums[k]: the squares of the first k blocks
  float acf[kLagHi + 1], best, most, per, pw;
  double e0;
  uint32_t lag, len0, s, least;
  int k, d;
  uint8_t phase;                          // 0 over, 1 the period, 2 the seams
};

}  // namespace loopfind
