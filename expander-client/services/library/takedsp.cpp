// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/takedsp.cpp - see takedsp.h.
#include "takedsp.h"

#include <math.h>
#include <string.h>

#include "../../upstream/core/samp/sampler.h"

namespace takedsp {
namespace {
using core::samp::kRate;
inline float size(float v) { return v < 0 ? -v : v; }
inline float top(const float* x, int ch, uint32_t i) {
  const float a = size(x[i * (uint32_t)ch]);
  if (ch == 1) return a;
  const float b = size(x[i * 2 + 1]);
  return b > a ? b : a;
}
inline float mono(const float* x, int ch, uint32_t i) { return ch == 2 ? 0.5f * (x[i * 2] + x[i * 2 + 1]) : x[i]; }
}  // namespace

void Take::begin(const Work& work) {
  w = work;
  if (w.grid > kMaxSlices) w.grid = kMaxSlices;
  if (w.grid < 1) w.grid = 1;
  pass = kFloor, at = 0, end = w.before < w.frames ? w.before : w.frames;
  sum = 0, floor = peak = 0, first = ~0u, last = 0;
  if (w.trim || w.from > w.frames) w.from = 0;
  start = w.from, len = w.frames - w.from, gain = 1, gain_db = 0, slices = 0;
  if (!w.trim || !end) next();
}

void Take::next() {
  if (pass == kFloor) {
    floor = core::samp::db_to_lin(w.least_db);
    if (w.trim && end) {
      const float r = (float)sqrt(sum / ((double)end * w.ch)) * 3.98f;   // + 12 dB
      if (r > floor) floor = r;
    }
    pass = kScan, at = w.from, end = w.frames;
    if (at < end) return;
  }
  if (pass == kScan) {
    if (w.trim) {
      if (first == ~0u) return void((pass = kSilent, at = end = 0));
      const uint32_t pre = kRate / 500, post = kRate / 100;
      start = first > pre ? first - pre : 0;
      len = (last + post < w.frames ? last + post : w.frames) - start;
    }
    if (w.normalise && peak > 1e-5f) {
      gain = 0.891f / peak;               // -1 dBFS
      if (gain > 100) gain = 100;
      gain_db = 20 * log10f(gain);
    }
    fade_in = w.trim ? kRate / 1000 : 0, fade_out = w.trim ? kRate / 100 : 0;
    if (fade_in > len / 2) fade_in = len / 2;
    if (fade_out > len / 2) fade_out = len / 2;
    memset(hist, 0, sizeof hist);
    hists = 0, before_e = 0, onset = 0, floor_e = (peak * 0.03f) * (peak * 0.03f);
    from = 1, held = 0;   // (the first stays at 0)
    if (w.slices == core::samp::kTransients) slice[0] = 0, slices = 1;
    if (w.slices == core::samp::kGrid) {
      slices = w.grid;
      for (int k = 0; k < slices; ++k) slice[k] = place(k), near[k] = ~0u;
      next_place();
    }
    pass = kWrite, at = start, end = start + len;
    if (at < end) return;
  }
  pass = kOver, at = end = 0;
}

void Take::scan(const float* x, uint32_t n) {
  float p = peak;
  for (uint32_t i = 0; i < n; ++i) {
    const float a = top(x, w.ch, i);
    if (a > p) p = a;
    if (a > floor) {
      if (first == ~0u) first = at + i;
      last = at + i + 1;
    }
  }
  peak = p;                               // (cut to what is over the floor or not, the peak is the same)
}

void Take::onsets(const float* x, uint32_t n) {
  const uint32_t ch = (uint32_t)w.ch;
  uint32_t t = at - start;                // of the sample
  if (len / kHop < 2) return;
  while (n) {
    const uint32_t in = t % kHop, k = n < kHop - in ? n : kHop - in;
    memcpy(hop + (kHop + in) * ch, x, k * ch * sizeof(float));
    x += k * ch, t += k, n -= k;
    if (t % kHop) continue;
    const uint32_t h = t / kHop - 1;
    const float* here = hop + kHop * ch;
    double e = 0;
    for (uint32_t i = 0; i < kHop; ++i) {
      const float m = mono(here, w.ch, i);
      e += (double)m * m;
    }
    const float ef = (float)(e / kHop);
    float mean = 0;
    for (int j = 0; j < hists; ++j) mean += hist[j];
    mean = hists ? mean / (float)hists : 0;
    if (h > 0 && ef > floor_e && ef > w.sens * mean && ef > before_e) {
      float hp = 0;                       // the first frame over a quarter of the peak, in this hop or the one before
      for (uint32_t i = 0; i < 2 * kHop; ++i) hp = top(hop, w.ch, i) > hp ? top(hop, w.ch, i) : hp;
      const uint32_t found = (h - 1) * kHop + core::samp::first_above(hop, w.ch, 2 * kHop, hp * 0.25f);
      if (found - onset >= 60 * kRate / 1000 && found > 0) {
        if (slices < kMaxSlices) slice[slices++] = found;
        onset = found;
      }
    }
    before_e = ef;
    if (hists < 8) {
      hist[hists++] = ef;
    } else {
      memmove(hist, hist + 1, sizeof hist - sizeof hist[0]);
      hist[7] = ef;
    }
    memcpy(hop, here, kHop * ch * sizeof(float));
  }
}

constexpr uint32_t kNear = kRate / 1000;
void Take::next_place() { edge = from < slices ? place(from) + kNear < len ? place(from) + kNear : len - 1 : 0; }
// Each place moves to the nearest zero crossing within a ms: of two as near, the first
void Take::crossings(const float* x, uint32_t n) {
  const uint32_t t0 = at - start;
  for (uint32_t i = 0; i < n; ++i) {
    const uint32_t t = t0 + i;            // q's frame; p is the one before
    const float p = held, q = mono(x, w.ch, i);
    held = q;
    while (from < slices && t > edge) ++from, next_place();
    if (from == slices) return;
    if (!t || !((p <= 0 && q > 0) || (p >= 0 && q < 0))) continue;
    for (int k = from; k < slices; ++k) {
      const uint32_t c = place(k), d = t > c ? t - c : c - t;
      if (t - 1 < (c > kNear ? c - kNear : 0)) break;
      if (d < near[k]) near[k] = d, slice[k] = t;
    }
  }
}

void Take::feed(const float* x, uint32_t n, uint8_t* out) {
  if (n > end - at) n = end - at;
  const uint32_t ch = (uint32_t)w.ch;
  if (pass == kFloor) {
    double s = sum;
    for (uint32_t i = 0; i < n * ch; ++i) s += (double)x[i] * x[i];
    sum = s;
  } else if (pass == kScan) {
    scan(x, n);
  } else if (pass == kWrite) {
    if (w.slices == core::samp::kTransients) onsets(x, n);
    else if (w.slices == core::samp::kGrid) crossings(x, n);
    for (uint32_t i = 0; i < n; ++i) {
      const uint32_t t = at - start + i;
      float g = gain;
      if (t < fade_in) g *= (float)t / (float)fade_in;
      if (t >= len - fade_out) g *= (float)(len - t) / (float)fade_out;
      for (uint32_t c = 0; c < ch; ++c, out += 3) core::samp::put24(out, x[i * ch + c] * g);
    }
  }
  at += n;
  if (at == end && pass < kOver) next();
}

}  // namespace takedsp
