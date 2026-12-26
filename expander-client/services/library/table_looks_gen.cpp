// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/table_looks_gen.cpp - run on the computer that builds: WAVETABLE's built-in tables as the touchscreen's machine
// view draws them (touch_lists.cpp), nine frames of each, 200 columns. The voice makes the tables themselves; a step has no time
// to make one again only to show it.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "../../upstream/core/wavetable/tables.h"

using namespace core::wt;
int main() {
  constexpr int kStack = 9, kCols = 200;
  static float c[kSpec], scratch[4 * kFrame], a[2][kFrameFloats], y[kStack][kCols];
  printf("// made by services/library/table_looks_gen.cpp\n#pragma once\n#include <stdint.h>\nnamespace looks {\n");
  printf("constexpr int kTables = %d, kFrames = %d, kStack = %d, kCols = %d;\n", kBuiltins, kBuiltinFrames, kStack, kCols);
  printf("constexpr int8_t kLook[kTables][kStack][kCols] = {\n");
  for (int b = 0; b < kBuiltins; ++b) {
    float peak = 1e-6f;
    for (int k = 0; k < kStack; ++k) {   // upstream's viz_frame at k / 8 of the table
      const float p = (float)k / (kStack - 1) * (float)(kBuiltinFrames - 1);
      const int f = (int)p, g = f + 1 < kBuiltinFrames ? f + 1 : f;
      builtin_frame(b, f, c, scratch), synth_frame(c, a[0], scratch);
      builtin_frame(b, g, c, scratch), synth_frame(c, a[1], scratch);
      for (int i = 0; i < kCols; ++i) {
        const int at = level_off(0) + i * kFrame / kCols;
        y[k][i] = a[0][at] + (a[1][at] - a[0][at]) * (p - (float)f);
        peak = fmaxf(peak, fabsf(y[k][i]));
      }
    }
    printf("{");
    for (const auto& row : y) {
      printf("{");
      for (const float v : row) printf("%d,", (int)lrintf(v / peak * 127.0f));
      printf("},\n");
    }
    printf("},\n");
  }
  printf("};\n}  // namespace looks\n");
}
