// SPDX-License-Identifier: GPL-3.0-or-later
// tests/refs/nam_part.c - AMP's engine a whole tile at a time (../../upstream/patches/nam-part.patch, services/fx/amp_svc.cpp):
// nam_a2lite_process_part(16, m) must give the bits of nam_a2lite_process(m), for every m, in any order, whatever stands
// in the frames past m. Exit 0 when it does.
#include <stdio.h>
#include <string.h>

#include "nam_a2lite.h"

enum { TILE = NAM_A2LITE_MAX_BUFFER_SIZE, WEIGHTS = 1871, BLOCKS = 6000 };
static nam_a2lite_weights_t w;
static nam_a2lite_t e[2];
static nam_a2lite_state_t st[2];
static unsigned r = 7;
static float next(void) { return r = r * 1664525u + 1013904223u, (float)(int)r * (0.5f / 2147483648.0f); }

int main(void) {
  static float raw[WEIGHTS];
  for (int i = 0; i < WEIGHTS; ++i) raw[i] = next() * 0.7f;
  raw[WEIGHTS - 1] = 0.6f;
  if (nam_a2lite_load_weights(&w, raw, WEIGHTS)) return 1;
  for (int k = 0; k < 2; ++k) nam_a2lite_init(&e[k], &w, &st[k]);
  int loud = 0;
  for (int b = 0; b < BLOCKS; ++b) {
    const int m = b < BLOCKS / 2 ? 14 : 1 + (int)((r >> 8) % TILE);   // the Rytm's block, then any
    float in[TILE], a[TILE], c[TILE];
    for (int i = 0; i < TILE; ++i) in[i] = next();                    // past m too: it must not be heard
    const float* x[1] = {in};
    float *ya[1] = {a}, *yc[1] = {c};
    nam_a2lite_process(&e[0], x, ya, m);
    nam_a2lite_process_part(&e[1], x, yc, TILE, m);
    if (memcmp(a, c, sizeof(float) * (size_t)m)) return printf("FAIL nam_part: block %d of %d frames differs\n", b, m), 1;
    loud |= a[0] != 0.0f;
  }
  if (!loud) return puts("FAIL nam_part: silent"), 1;
  return puts("PASS nam_part: a whole tile kept in part, bit exact"), 0;
}
