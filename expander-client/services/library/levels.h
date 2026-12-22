// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/levels.h - a wavetable frame's mip levels, a bite a step. The maths is upstream's analyze() and
// synth_frame() (../../upstream/core/wavetable/tables.cpp), operation for operation, so the levels are the same to the
// bit; upstream works a frame out in one go, which takes longer than a step here may (../../tests/library/check_levels.py
// compares the two).
#pragma once
#include "../../upstream/core/wavetable/tables.h"
#include "../../upstream/core/wavetable/wav_read.h"

namespace levels {

constexpr int kLongest = 16384;            // a file's frame at most (tables.h detect_frame_size: a 'clm ' chunk's)
static_assert(core::wt::kFrame <= kLongest, "a level's length is a frame's too");

struct Fft {                               // tables.cpp's fft(), as far as it is
  float *re, *im;
  int n, sign;
  int i, j;                                // the reordering
  int len, at, k;                          // the pass, its group, its place in it
  float wr, wi, cr, ci;

  void start(float* r, float* m, int points, int s);
  bool run(int* left);                     // true: done. Takes what it did off `left`
 private:
  void pass();
};

struct Frame {                             // one frame of a file into its levels
  enum : uint8_t { kIdle = 0, kMono, kSpectrum, kDft, kLevel, kCopy };
  uint8_t st;
  const core::wavread::Info* info;
  const uint8_t* raw;                      // the frame's bytes in the file
  int n;                                   // its samples
  int at, hmax;                            // samples read, or the DFT's harmonic; the top harmonic
  int i;                                   // the DFT's sample
  double wr, wi, cr, ci, sr, si;
  int level;
  float* out;                              // kFrameFloats
  Fft fft;
  float x[kLongest];
  float c[core::wt::kSpec];
  float re[kLongest], im[kLongest];

  void start(const core::wavread::Info* a, const uint8_t* bytes, int samples, float* to);
  bool run(int* left);                     // true: done
};

}  // namespace levels
