// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/svc.cpp - the per-instance context table (svc.h) and newlib's rand() on it. Upstream links newlib's
// rand() on the Pi and core/host/newlib_rand.cpp on the host (next = next * 6364136223846793005 + 1, result
// (next >> 32) & 0x7fffffff, starting at 1); DAISYSP's exciter noise reads it.
#include <string.h>

#include "svc.h"

namespace svc {
Ctx* g_cur[EXB_CORES];
Ctx g_make = {0x21, 1, nullptr, 0};

#pragma GCC push_options
#pragma GCC optimize("O3")                // (runs for every note in every block: its loops in vectors)
static float peak(const float* x, int n) {   // as integers, which order as their floats do and need no -ffast-math
  int32_t m = 0;
  for (int s = 0; s < n; ++s) {
    int32_t a;
    memcpy(&a, &x[s], 4);
    a &= 0x7fffffff;
    m = a > m ? a : m;
  }
  float p;
  memcpy(&p, &m, 4);
  return p;
}

// soft_rows' knee on rows / 32768
static void knee(float* x, int n) {
  constexpr float kUnit = 32767.0f * kRow, kK = kSoftKnee * kUnit, kC = (kSoftCeil - kSoftKnee) * kUnit;
  if (!(peak(x, n) > kK)) return;
  for (int s = 0; s < n; ++s) {
    const float a = fabsf(x[s]);
    if (a > kK) x[s] = copysignf(kK + kC * tanhf((a - kK) / kC), x[s]);
  }
}

void together(Together& x, Part& me, float* l, float* r, int n, uint64_t frame, bool pooled, bool raw, float weight) {
  if (x.frame != frame || !x.used) {    // the block's first
    if (!x.used) x.gain = 1.0f;
    else if (frame != x.next) x.gain = 1.0f - (1.0f - x.gain) * expf((float)(frame - x.next) * (-1.0f / 720.0f));   // nobody played meanwhile
    x.used = true, x.frame = frame, x.next = frame + (uint64_t)n;
    x.notes = 0, x.raw = false, x.weight = 0.0f, x.from = x.gain;
    memset(x.own, 0, sizeof x.own), memset(x.pool, 0, sizeof x.pool), memset(x.out, 0, sizeof x.out);
  }
  float* const io[2] = {l, r};
  const float pl = peak(l, n), pr = peak(r, n), pk = pl > pr ? pl : pr;
  if (me.held) me.ref = pk > me.ref ? pk : me.ref;
  const float w = weight >= 0.0f ? weight : me.held ? 1.0f : me.ref > 0.0f ? pk / me.ref : 0.0f;
  if (pooled) x.weight += w < 1.0f ? w : 1.0f;   // (an instance with a chord of its own has turned that down itself)
  if (pooled && (me.held || pk > 0.0f)) ++x.notes, x.raw |= raw;
  const float to = x.weight > 1.0f ? 1.0f / sqrtf(x.weight) : 1.0f;
  if (x.from == 1.0f && to == 1.0f) {
    x.gain = 1.0f;
  } else {
    const float ms = (float)n * (1.0f / 48.0f);
    x.gain = x.from + (to - x.from) * (1.0f - expf(ms * (to < x.from ? -1.0f / 3.0f : -1.0f / 15.0f)));
    if (fabsf(x.gain - to) < 1e-5f) x.gain = to;
  }
  const float dg = (x.gain - x.from) / (float)n;
  const bool limit = x.raw || x.notes > 1;
  for (int c = 0; c < 2; ++c) {
    float* __restrict y = io[c];
    float* __restrict sum = pooled ? x.pool[c] : x.own[c];
    float* __restrict was = x.out[c];
    float v[kTogether];
    for (int s = 0; s < n; ++s) sum[s] += y[s];
    const float *own = x.own[c], *pool = x.pool[c];
    for (int s = 0; s < n; ++s) v[s] = own[s] + pool[s] * (x.from + dg * (float)(s + 1));
    if (limit) knee(v, n);
    for (int s = 0; s < n; ++s) y[s] = v[s] - was[s], was[s] = v[s];
  }
}
#pragma GCC pop_options
}  // namespace svc

extern "C" int rand(void) {
  uint64_t& n = svc::cur()->rand_next;
  n = n * 6364136223846793005ull + 1;
  return (int)((n >> 32) & 0x7fffffff);
}
extern "C" void srand(unsigned seed) { svc::cur()->rand_next = seed; }

// C library functions upstream's engines call that blob/exb.h does not list: the blob's own (hidden) copies.
extern "C" char* strncpy(char* d, const char* s, size_t n) {   // juno::Voice::UsePatch
  size_t i = 0;
  for (; i < n && s[i]; ++i) d[i] = s[i];
  for (; i < n; ++i) d[i] = 0;
  return d;
}
// fminf / fmaxf: one instruction on AArch64 (fminnm / fmaxnm, which the compiler emits there); a call on the host
// build. As C99 says: a NaN argument gives the other.
extern "C" float fminf(float a, float b) { return a != a ? b : b != b ? a : a < b ? a : b; }
extern "C" float fmaxf(float a, float b) { return a != a ? b : b != b ? a : a > b ? a : b; }
