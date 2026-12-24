// SPDX-License-Identifier: GPL-3.0-or-later
// tests/library/samp_check.cpp - LIBRARY's work on a take (services/library/takedsp.cpp), given it in pieces of any length,
// against upstream's own functions on the whole (upstream/core/samp/dsp.cpp, in the order of its sampler.cpp and out.cpp).
// And the loop it finds in a sustained sound (loopfind.cpp) against find_loop(). `make check-samp` in services/. With "time" also how long a step's piece takes.
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <vector>

#include "../../services/library/loopfind.h"
#include "../../services/library/takedsp.h"
#include "../../upstream/core/samp/sampler.h"

using namespace core::samp;

extern "C" int sniprintf(char* out, size_t cap, const char* f, ...) {
  va_list ap;
  va_start(ap, f);
  const int n = vsnprintf(out, cap, f, ap);
  va_end(ap);
  return n;
}
static int rnd(int n) { return rand() % n; }
static float unit() { return (float)rand() / (float)RAND_MAX * 2 - 1; }
static double now_us() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1e6 + t.tv_nsec * 1e-3;
}

struct Made {
  bool sound = true;
  uint32_t start = 0, len = 0;
  float gain = 1;
  std::vector<uint32_t> slices;
  std::vector<uint8_t> data;
};
// sampler.cpp process_step() kPAnalyse, then WavWriter::step()
static Made upstream(const std::vector<float>& x, const takedsp::Work& w) {
  Made m;
  m.len = w.frames;
  if (w.trim) {
    Trim t;
    if (!trim(x.data(), w.ch, w.frames, w.before, &t, w.least_db)) return m.sound = false, m;
    m.start = t.start, m.len = t.end - t.start;
  }
  const float* s = x.data() + (size_t)m.start * w.ch;
  const float p = peak(s, w.ch, m.len);
  if (w.normalise && p > 1e-5f) m.gain = std::min(0.891f / p, 100.0f);
  uint32_t at[takedsp::kMaxSlices];
  const int n = w.slices == kTransients ? transients(s, w.ch, m.len, at, takedsp::kMaxSlices, w.sens)
              : w.slices == kGrid ? grid(s, w.ch, m.len, std::min(w.grid, takedsp::kMaxSlices), at) : 0;
  m.slices.assign(at, at + n);
  const uint32_t fin = w.trim ? std::min(kRate / 1000, m.len / 2) : 0, fout = w.trim ? std::min(kRate / 100, m.len / 2) : 0;
  m.data.resize((size_t)m.len * w.ch * 3);
  uint8_t* o = m.data.data();
  for (uint32_t t = 0; t < m.len; ++t) {
    float g = m.gain;
    if (t < fin) g *= (float)t / fin;
    if (t >= m.len - fout) g *= (float)(m.len - t) / fout;
    for (int c = 0; c < w.ch; ++c, o += 3) put24(o, s[(size_t)t * w.ch + c] * g);
  }
  return m;
}
static Made pieces(const std::vector<float>& x, const takedsp::Work& w, int most) {
  static takedsp::Take t;
  Made m;
  t.begin(w);
  while (t.pass < takedsp::kOver) {
    const bool writes = t.pass == takedsp::kWrite;
    const uint32_t n = std::min<uint32_t>(1 + (uint32_t)rnd(most), t.end - t.at), at = t.at;
    const size_t had = m.data.size();
    if (writes) m.start = t.start, m.data.resize(had + (size_t)n * w.ch * 3);
    t.feed(x.data() + (size_t)at * w.ch, n, writes ? m.data.data() + had : nullptr);
  }
  m.sound = t.pass != takedsp::kSilent, m.len = t.len, m.gain = t.gain;
  m.slices.assign(t.slice, t.slice + t.slices);
  return m;
}
// Hits that ring out over some noise, or a tone, or nothing
static std::vector<float> sound(int ch, uint32_t n, uint32_t before) {
  std::vector<float> x((size_t)n * ch);
  const float noise = rnd(3) ? powf(10, -(float)(40 + rnd(60)) / 20) : 0;
  const int kind = rnd(8);
  float env = 0, f = 0.01f + 0.2f * fabsf(unit());
  uint32_t next = before + (uint32_t)rnd(3000);
  for (uint32_t i = 0; i < n; ++i) {
    if (kind && i == next) env = 0.02f + 0.9f * fabsf(unit()), next += 200 + (uint32_t)rnd(kind < 4 ? 6000 : 30000);
    env *= kind < 6 ? 0.9995f : 0.99999f;
    for (int c = 0; c < ch; ++c) x[(size_t)i * ch + c] = noise * unit() + env * sinf((float)i * f + (float)c);
  }
  return x;
}

// The auto sampler's loops: upstream's, but where two ends are as good to a float's last bits
static int loops(bool time) {
  static loopfind::Finder f;
  int found = 0, held = 0, other = 0;
  std::vector<double> us;
  for (int k = 0; k < 250; ++k) {
    const uint32_t n = 3000 + (uint32_t)rnd(k % 20 ? 60000 : 400000);
    std::vector<float> x(n);
    const double hz = 25 * pow(100, rnd(1000) / 1000.0), beat = rnd(3) ? 0 : 1 + rnd(5), fall = rnd(3) ? 0 : rnd(200) / 1e7;
    const float noise = rnd(4) ? 0.0f : 0.02f * (float)rnd(20), level = 0.002f + 0.5f * (float)rnd(100) / 100;
    for (uint32_t i = 0; i < n; ++i) {
      const double t = 6.283185307 * hz * i / kRate;
      x[i] = level * (float)(exp(-fall * i) * (sin(t) + 0.4 * sin(2.0 * t + 1) + 0.2 * sin(3 * t + beat * i / kRate))) + level * noise * unit();
    }
    f.clear();
    for (uint32_t i = 0; i < n;) {
      const uint32_t c = std::min(n - i, 1 + (uint32_t)rnd(5000));
      f.feed(x.data() + i, 1, c), i += c;
    }
    const bool was = sustained(x.data(), 0, n);
    if (was != f.sustained()) return printf("%d: sustained %d\n", k, !was), 1;
    held += was;
    const float most = rnd(2) ? 0.3f : 0.02f;
    const Loop a = find_loop(x.data(), 0, n, 100, most);
    f.begin(100, most);
    for (bool over = false; !over;) {
      const double from = now_us();
      over = f.step();
      us.push_back(now_us() - from);
    }
    const Loop& b = f.loop;
    if (a.ok != b.ok || a.period != b.period) return printf("%d: ok %d period %g, not %d %g\n", k, b.ok, b.period, a.ok, a.period), 1;
    if (!a.ok) continue;
    ++found;
    if (a.s == b.s && a.e == b.e) continue;
    ++other;
    if (fabsf(a.score - b.score) > 1e-6f) return printf("%d: %u..%u score %g, not %u..%u %g\n", k, b.s, b.e, b.score, a.s, a.e, a.score), 1;
  }
  printf("250 sounds: %d sustained, %d loops as upstream's, %d of them another end as good\n", held, found, other);
  std::sort(us.begin(), us.end());
  if (time) printf("a step of the loop finder, us: median %.0f, 999 of 1000 under %.0f\n", us[us.size() / 2], us[us.size() * 999 / 1000]);
  return found < 100 || held < 100;
}

int main(int argc, char** argv) {
  srand(1);
  if (loops(argc > 1)) return 1;
  int silent = 0, cut = 0;
  for (int k = 0; k < 1500; ++k) {
    takedsp::Work w;
    w.ch = 1 + rnd(2), w.frames = 1 + (uint32_t)rnd(k % 10 ? 40000 : 3), w.before = rnd(3) ? (uint32_t)rnd(3000) : 0;
    w.trim = rnd(4), w.normalise = rnd(4), w.least_db = rnd(2) ? -50.0f : -(float)rnd(60) - 12;
    w.slices = rnd(3), w.grid = 1 + rnd(120), w.sens = 1.5f + (float)rnd(65) / 10;
    const std::vector<float> x = sound(w.ch, w.frames, w.before);
    const Made a = upstream(x, w), b = pieces(x, w, rnd(2) ? 5000 : 300);
    if (a.sound != b.sound) return printf("%d: sound %d, not %d\n", k, b.sound, a.sound), 1;
    if (!a.sound) { ++silent; continue; }
    cut += a.len < w.frames;
    if (a.start != b.start || a.len != b.len || a.gain != b.gain) return printf("%d: %u + %u x %g, not %u + %u x %g\n", k, b.start, b.len, b.gain, a.start, a.len, a.gain), 1;
    if (a.slices != b.slices) return printf("%d: the slices differ (%d, %zu and %zu)\n", k, w.slices, b.slices.size(), a.slices.size()), 1;
    if (a.data != b.data) return printf("%d: the samples differ\n", k), 1;
  }
  printf("1500 takes as upstream's: %d silent, %d trimmed\n", silent, cut);
  if (silent < 10 || cut < 300) return printf("too few of a kind\n"), 1;
  if (argc > 1 && !strcmp(argv[1], "time")) {
    constexpr uint32_t kBite = 1024;      // sampler.cpp's
    for (int slices : {kNoSlices, kTransients, kGrid}) {
      const takedsp::Work w = {2, 480000, 2400, true, true, -50.0f, slices, 92, 2.5f};
      const std::vector<float> x = sound(2, w.frames, w.before);
      static uint8_t out[kBite * 6];
      static takedsp::Take t;
      std::vector<double> us[3];
      for (t.begin(w); t.pass < takedsp::kOver;) {
        const int pass = t.pass;
        const uint32_t at = t.at;
        const double from = now_us();
        t.feed(x.data() + (size_t)at * 2, kBite, out);
        us[pass].push_back(now_us() - from);
      }
      for (std::vector<double>& v : us) std::sort(v.begin(), v.end());
      const auto mid = [](const std::vector<double>& v) { return v.empty() ? 0 : v[v.size() / 2]; };
      printf("slices %d, us for %u stereo frames, median: floor %.1f, scan %.1f, write %.1f\n", slices, kBite, mid(us[0]), mid(us[1]), mid(us[2]));
    }
  }
  return 0;
}
