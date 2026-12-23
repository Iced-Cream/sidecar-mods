// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/levels.cpp - see levels.h.
// The service is built for size; this is its one piece of real work, whose floats are upstream's to the bit.
#pragma GCC optimize("O2")
#include "levels.h"

#include <math.h>
#include <string.h>

namespace levels {

using namespace core::wt;

namespace {
constexpr int kSamples = 512;              // of the file read at a time
bool pow2(int n) { return n > 0 && !(n & (n - 1)); }
}  // namespace

void Fft::start(float* r, float* m, int points, int s) {
  re = r, im = m, n = points, sign = s;
  i = 1, j = 0, len = 0;
}
void Fft::pass() {                         // the next pass, twice as long
  len = len ? len << 1 : 2, at = k = 0;
  const double a = sign * 2.0 * 3.14159265358979323846 / len;
  wr = (float)cos(a), wi = (float)sin(a), cr = 1, ci = 0;
}
bool Fft::run(int* left) {
  if (!len) {
    for (; i < n && *left > 0; ++i, *left -= 2) {   // (all over the memory: dearer)
      int bit = n >> 1;
      for (; j & bit; bit >>= 1) j ^= bit;
      j ^= bit;
      if (i < j) {
        float t = re[i]; re[i] = re[j]; re[j] = t;
        t = im[i]; im[i] = im[j]; im[j] = t;
      }
    }
    if (i < n) return false;
    pass();
  }
  while (len <= n) {
    while (at < n) {
      if (*left <= 0) return false;
      const int half = len / 2, end = half - k < *left ? half : k + *left;
      float r = cr, m = ci;
      *left -= end - k;
      for (; k < end; ++k) {
        const int p = at + k, q = p + half;
        const float tr = re[q] * r - im[q] * m, ti = re[q] * m + im[q] * r;
        re[q] = re[p] - tr, im[q] = im[p] - ti;
        re[p] += tr, im[p] += ti;
        const float nr = r * wr - m * wi;
        m = r * wi + m * wr, r = nr;
      }
      if (k < half) return cr = r, ci = m, false;
      at += len, k = 0, cr = 1, ci = 0;
    }
    pass();
  }
  return true;
}

void Frame::start(const core::wavread::Info* a, const uint8_t* bytes, int samples, float* to) {
  info = a, raw = bytes, n = samples, out = to;
  at = 0, st = kMono;
  hmax = (n - 1) / 2;
  if (hmax > kHarm) hmax = kHarm;
}
bool Frame::run(int* left) {
  while (*left > 0) {
    switch (st) {
      case kMono: {
        const int m = n - at < kSamples ? n - at : kSamples;
        core::wavread::to_mono(*info, raw + (size_t)at * core::wavread::frame_bytes(*info), (uint32_t)m, x + at);
        at += m, *left -= 2 * m;
        if (at < n) break;
        memset(c, 0, sizeof c);
        memset(out, 0, sizeof(float) * kFrameFloats);
        level = 0;
        if (pow2(n)) {
          memcpy(re, x, sizeof(float) * (size_t)n), memset(im, 0, sizeof(float) * (size_t)n), *left -= n / 4;
          fft.start(re, im, n, -1), st = kSpectrum;
        } else {
          at = 1, i = 0, st = kDft;
        }
        break;
      }
      case kSpectrum:
        if (!fft.run(left)) return false;
        for (int h = 1; h <= hmax; ++h) c[2 * h] = 2.0f * re[h] / n, c[2 * h + 1] = 2.0f * im[h] / n;
        *left -= hmax, st = kLevel;
        break;
      case kDft: {                         // harmonic `at`, a rotation a sample
        if (at > hmax) { st = kLevel; break; }
        if (!i) {
          const double a = -2.0 * 3.14159265358979323846 * at / n;
          wr = cos(a), wi = sin(a), cr = 1, ci = 0, sr = 0, si = 0;
        }
        const int end = n - i < *left ? n : i + *left;
        *left -= end - i;
        double r = cr, m = ci, s = sr, t = si;
        for (; i < end; ++i) {
          s += x[i] * r, t += x[i] * m;
          const double u = r * wr - m * wi;
          m = r * wi + m * wr, r = u;
        }
        cr = r, ci = m, sr = s, si = t;
        if (i == n) c[2 * at] = (float)(2.0 * sr / n), c[2 * at + 1] = (float)(2.0 * si / n), ++at, i = 0;
        break;
      }
      case kLevel: {                       // its harmonics, both halves
        const int m = kLevelSize[level], hm = kLevelHarm[level];
        memset(re, 0, sizeof(float) * (size_t)m), memset(im, 0, sizeof(float) * (size_t)m);
        for (int h = 1; h <= hm && h < m / 2; ++h) {
          re[h] = 0.5f * c[2 * h], im[h] = 0.5f * c[2 * h + 1];
          re[m - h] = re[h], im[m - h] = -im[h];
        }
        *left -= hm;
        fft.start(re, im, m, +1), st = kCopy;
        break;
      }
      case kCopy: {
        if (!fft.run(left)) return false;
        const int m = kLevelSize[level];
        float* y = out + level_off(level);
        memcpy(y, re, sizeof(float) * (size_t)m);
        y[-1] = y[m - 1], y[m] = y[0], y[m + 1] = y[1];
        *left -= m / 4;
        st = kLevel;
        if (++level == kLevels) return st = kIdle, true;
        break;
      }
      default: return true;
    }
  }
  return false;
}

}  // namespace levels
