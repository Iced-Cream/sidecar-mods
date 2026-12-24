// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/loopfind.cpp - see loopfind.h.
#include "loopfind.h"

#include <math.h>

namespace loopfind {
namespace {
constexpr int kLags = 3;                  // a step: 24,576 products
constexpr int kSeams = 48, kLook = 2048;  // a step: ends tried, frames looked at for a crossing
}  // namespace

void Finder::feed(const float* from, uint32_t stride, uint32_t count) {
  for (uint32_t i = 0; i < count && n < kMost; ++i) {
    const float v = x[n++] = from[i * stride];
    run += (double)v * v;
    if (n % kBlock == 0) sums[n / kBlock] = run;
  }
}
double Finder::energy(uint32_t a, uint32_t b) const {
  double e = 0;
  const uint32_t p = (a + kBlock - 1) / kBlock, q = b / kBlock;
  if (p >= q) {
    for (uint32_t i = a; i < b; ++i) e += (double)x[i] * x[i];
    return e;
  }
  for (uint32_t i = a; i < p * kBlock; ++i) e += (double)x[i] * x[i];
  for (uint32_t i = q * kBlock; i < b; ++i) e += (double)x[i] * x[i];
  return e + (sums[q] - sums[p]);
}
float Finder::rms(uint32_t a, uint32_t b) const { return b <= a ? 0.0f : (float)sqrt(energy(a, b) / (double)(b - a)); }

bool Finder::sustained() const {
  if (n <= 8 * 480) return false;
  float r[8], m = 0;
  for (uint32_t i = 0; i < 8; ++i) m += r[i] = rms((uint32_t)((uint64_t)n * i / 8), (uint32_t)((uint64_t)n * (i + 1) / 8));
  m /= 8;
  if (m < 0.003f) return false;           // -50 dBFS
  for (const float v : r)
    if (v < m * 0.708f || v > m * 1.413f) return false;   // 3 dB either way
  return true;
}

void Finder::begin(uint32_t min_ms, float max_score) {
  loop = {false, 0, 0, 0, 1e9f};
  phase = 0, least = min_ms * core::samp::kRate / 1000, most = max_score;
  if (n <= kWindow + kLagHi + 64) return;
  const float* const w = x + n / 2 - (kWindow + kLagHi) / 2;
  e0 = 0;
  for (uint32_t i = 0; i < kWindow; ++i) e0 += (double)w[i] * w[i];
  if (e0 > 1e-9) phase = 1, lag = kLagLo, best = 0;
}
void Finder::lags() {                     // the normalised autocorrelation, then the period
  const float* const w = x + n / 2 - (kWindow + kLagHi) / 2;
  for (int c = 0; c < kLags && lag <= kLagHi; ++c, ++lag) {
    double sum = 0, e1 = 0;
    for (uint32_t i = 0; i < kWindow; ++i) sum += (double)w[i] * w[i + lag], e1 += (double)w[i + lag] * w[i + lag];
    acf[lag] = (float)(sum / sqrt(e0 * e1 + 1e-12));
    if (acf[lag] > best) best = acf[lag];
  }
  if (lag <= kLagHi) return;
  phase = 0;
  uint32_t p = 0;
  for (uint32_t g = kLagLo + 1; g < kLagHi && !p; ++g)
    if (acf[g] >= best * 0.9f && acf[g] >= acf[g - 1] && acf[g] >= acf[g + 1]) p = g;
  if (!p || best < 0.5f) return;
  const float y0 = acf[p - 1], y1 = acf[p], y2 = acf[p + 1], den = y0 - 2 * y1 + y2;
  loop.period = per = (float)p + (den != 0 ? 0.5f * (y0 - y2) / den : 0);
  k = (int)ceilf((float)least / per);
  if (k < 1) k = 1;
  pw = rms(0, n), pw = pw * pw * 32 + 1e-9f;
  if ((float)k * per < (float)n * 0.6f) phase = 2, len0 = (uint32_t)((float)k * per + 0.5f), s = kSeam, d = -4;
}
void Finder::seams() {                    // each rising crossing of the first half, nine ends for each
  for (int tries = 0, look = 0; tries < kSeams && look < kLook;) {
    if (!(s + len0 + 8 < n && s < n / 2)) {   // this length is through: the next, unless what there is will do
      k *= 2;
      if (loop.score < most || !((float)k * per < (float)n * 0.6f)) {
        loop.ok = loop.score < most && loop.e > loop.s;
        return (void)(phase = 0);
      }
      len0 = (uint32_t)((float)k * per + 0.5f), s = kSeam, d = -4;
      continue;
    }
    if (d == -4 && !(x[s - 1] < 0 && x[s] >= 0)) {
      ++s, ++look;
      continue;
    }
    const uint32_t e = s + len0 + (uint32_t)d;
    if (e + 1 < n && e > s + kSeam) {
      double err = 0;
      for (uint32_t i = 0; i < kSeam; ++i) {
        const float u = x[e - kSeam + i] - x[s - kSeam + i];
        err += (double)u * u;
      }
      const float r1 = rms(s, s + (e - s) / 2), r2 = rms(s + (e - s) / 2, e);
      const float score = (float)(err / pw) + (r1 + r2 > 0 ? fabsf(r1 - r2) / (r1 + r2) : 0);
      if (score < loop.score) loop.score = score, loop.s = s, loop.e = e;
    }
    ++tries;
    if (++d > 4) d = -4, ++s;
  }
}
bool Finder::step() {
  if (phase == 1) lags();
  else if (phase == 2) seams();
  return !phase;
}

}  // namespace loopfind
