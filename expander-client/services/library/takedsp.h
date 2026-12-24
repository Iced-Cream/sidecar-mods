// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/takedsp.h - a take worked into a sample, in pieces: the silence cut off, the gain, the slices and the
// WAV's bytes. It gives what sidecar-firmware ace19d7 core/samp does with the whole take in memory (sampler.cpp's
// process_step, dsp.cpp's trim, peak, transients and grid, out.cpp's WavWriter), sample for sample
// (tests/library/samp_check.cpp).
//
// The caller reads the take from the card and gives it in order, `at` on, up to `end`, any number of frames at a time;
// then the next pass says what it wants. The passes: the level of what came before the start, where the sound begins and
// ends and its peak, the sample itself.
#pragma once
#include <stdint.h>

#include "../../upstream/core/samp/dsp.h"

namespace takedsp {

constexpr int kMaxSlices = 92;            // keys 36..127
constexpr uint32_t kHop = 256;            // dsp.cpp transients()

struct Work {
  int ch;
  uint32_t frames, before;                // of the take; those before its start
  bool trim, normalise;
  float least_db;                         // what is never silence
  int slices, grid;                       // samp::Slices
  float sens;
  uint32_t from = 0;                      // the sample's first frame, when it is not trimmed
};

enum Pass : uint8_t { kFloor = 0, kScan, kWrite, kOver, kSilent };   // kSilent: no sound in it

struct Take {
  Work w;
  Pass pass;
  uint32_t at, end;                       // the frames of the take wanted now
  uint32_t start, len;                    // the sample, from kWrite on
  float gain, gain_db;
  uint32_t slice[kMaxSlices];
  int slices;

  void begin(const Work& work);
  // n frames, interleaved. out: in kWrite the WAV's data, n * ch * 3 bytes; the last one's pad byte is the caller's
  void feed(const float* x, uint32_t n, uint8_t* out);

 private:
  void next();
  void scan(const float* x, uint32_t n);
  void onsets(const float* x, uint32_t n);
  void crossings(const float* x, uint32_t n);

  double sum;
  float floor, peak;
  uint32_t first, last;                   // frames over the floor; last: one past
  uint32_t fade_in, fade_out;
  // transients
  float hop[2 * kHop * 2];                // the hop before and this one
  float hist[8], before_e, floor_e;
  int hists;
  uint32_t onset;
  // grid
  uint32_t near[kMaxSlices];              // how far the crossing taken is
  int from;                               // the first whose place is not passed
  uint32_t edge;                          // where it is
  uint32_t place(int k) const { return (uint32_t)((uint64_t)len * (uint32_t)k / (uint32_t)slices); }
  void next_place();
  float held;                             // the frame before
};

}  // namespace takedsp
