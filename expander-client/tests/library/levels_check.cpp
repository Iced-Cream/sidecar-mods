// SPDX-License-Identifier: GPL-3.0-or-later
// tests/library/levels_check.cpp - LIBRARY's wavetable frames, worked out a bite at a time (services/library/levels.cpp),
// against upstream's analyze() and synth_frame() in one go: the same floats to the bit, whatever the bites are. With
// "time" also how long a step's bite takes. `make check-levels` in services/. "table B FILE" writes the built-in table B as a
// file for ../pool/test_tables.py.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <initializer_list>

#include "../../services/library/levels.h"

using namespace core::wt;

static double now_us() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1e6 + t.tv_nsec * 1e-3;
}

// A built-in table's level 0 as a file: 64 frames of 2048 samples, 32-bit float
static int table_wav(int b, const char* path) {
  static float c[kSpec], scratch[4 * kFrame], fr[kFrameFloats];
  FILE* f = fopen(path, "wb");
  if (!f) return 1;
  const uint32_t data = kBuiltinFrames * kFrame * 4;
  const uint32_t head[11] = {0x46464952, 36 + data, 0x45564157, 0x20746D66, 16, 3 | 1 << 16, 48000, 48000 * 4, 4 | 32 << 16, 0x61746164, data};
  fwrite(head, 4, 11, f);
  for (int k = 0; k < kBuiltinFrames; ++k) {
    builtin_frame(b, k, c, scratch), synth_frame(c, fr, scratch);
    fwrite(level(fr, 0), 4, kFrame, f);
  }
  return fclose(f);
}

int main(int argc, char** argv) {
  if (argc == 4 && !strcmp(argv[1], "table")) return table_wav(atoi(argv[2]), argv[3]);
  static levels::Frame f;
  static float want[kFrameFloats], got[kFrameFloats], x[levels::kLongest], c[kSpec], scratch[4 * levels::kLongest];
  static uint8_t raw[levels::kLongest * 16];
  const int sizes[] = {4, 5, 16, 64, 100, 256, 512, 600, 1000, 1024, 2047, 2048, 4096, 5000, 8192, 16384};
  struct { int format, ch, bits; } kinds[] = {{1, 1, 16}, {1, 2, 16}, {1, 1, 8}, {1, 2, 24}, {1, 1, 32}, {3, 1, 32}, {3, 2, 64}};
  int frames = 0;
  srand(1);
  for (int n : sizes)
    for (auto& k : kinds)
      for (int bite : {4096, 777, 1}) {
        if (bite == 1 && n > 600) continue;
        core::wavread::Info a = {};
        a.format = (uint16_t)k.format, a.ch = (uint16_t)k.ch, a.bits = (uint16_t)k.bits;
        const int bps = k.bits / 8;
        for (int i = 0; i < n * k.ch; ++i) {
          const double v = 0.7 * sin(6.283185 * 3 * i / (n * k.ch)) + 0.25 * (rand() / (double)RAND_MAX - 0.5);
          if (k.format == 3 && bps == 4) { const float y = (float)v; memcpy(raw + i * 4, &y, 4); }
          else if (k.format == 3) memcpy(raw + i * 8, &v, 8);
          else {
            const int32_t y = (int32_t)(v * 2147483647.0);
            for (int b = 0; b < bps; ++b) raw[i * bps + b] = (uint8_t)(y >> (32 - k.bits + 8 * b));
          }
        }
        core::wavread::to_mono(a, raw, (uint32_t)n, x);
        analyze(x, n, c, scratch);
        synth_frame(c, want, scratch);
        memset(got, 0x55, sizeof got);
        f.start(&a, raw, n, got);
        int steps = 0;
        for (bool end = false; !end; ++steps) {
          int left = bite;
          end = f.run(&left);
          if (steps > 100000000) return printf("no end: %d samples\n", n), 1;
        }
        ++frames;
        if (memcmp(want, got, sizeof want)) return printf("differs: %d samples, %d-bit, bites of %d\n", n, k.bits, bite), 1;
      }
  printf("%d frames are upstream's to the bit\n", frames);
  if (argc < 2) return 0;
  core::wavread::Info a = {};
  a.format = 3, a.ch = 2, a.bits = 64;
  for (int n : {600, 2048, 16384}) {       // each step's least time over the runs, then the longest step
    static double least[4096];
    for (double& t : least) t = 1e9;
    int steps = 0;
    for (int run = 0; run < 200; ++run) {
      f.start(&a, raw, n, got);
      steps = 0;
      for (bool end = false; !end; ++steps) {
        int left = 4096;
        const double t = now_us();
        end = f.run(&left);
        const double d = now_us() - t;
        if (d < least[steps]) least[steps] = d;
      }
    }
    double most = 0, all = 0;
    for (int i = 0; i < steps; ++i) most = least[i] > most ? least[i] : most, all += least[i];
    printf("%5d samples: %d steps, the longest %.1f us, %.0f us in all\n", n, steps, most, all);
  }
  return 0;
}
