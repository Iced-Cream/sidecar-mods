// SPDX-License-Identifier: GPL-3.0-or-later
// tests/library/make_check.cpp - LIBRARY's MAKE WT, a bite at a time (services/library/make_table.cpp), against upstream's
// make_table() on the same samples: the same table to the bit, whatever the bites are. With "time" also how long a step takes.
// `make check-make` in services/.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <vector>

#include "../../services/library/make_table.h"

using namespace core::wt::make;

static double now_us() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1e6 + t.tv_nsec * 1e-3;
}

struct Sound { const char* name; uint32_t n, rate; int ch; float hz, noise, glide, gap; };
static const Sound kSounds[] = {
    {"a low saw", 48000, 48000, 1, 55, 0, 0, 0},      {"a glide, stereo", 60000, 44100, 2, 220, 0.02f, 1.5f, 0},
    {"with a hole", 40000, 48000, 1, 330, 0, 0, 0.7f}, {"noise", 30000, 48000, 1, 0, 1, 0, 0},
    {"short noise", 1000, 48000, 2, 0, 1, 0, 0},       {"a cycle and a bit", 900, 48000, 1, 80, 0, 0, 0},
    {"the shortest", 64, 48000, 1, 3000, 0, 0, 0},     {"96 kHz", 96000, 96000, 1, 41, 0.01f, 0.2f, 0},
    {"8 kHz", 9000, 8000, 1, 100, 0, 0.1f, 0},         {"high", 20000, 48000, 1, 4000, 0, 0, 0},
};
static std::vector<float> make_sound(const Sound& s) {
  std::vector<float> x(s.n * s.ch);
  double ph = 0;
  srand(3);
  for (uint32_t i = 0; i < s.n; ++i) {
    const double at = (double)i / s.n;
    ph += s.hz * (1 + s.glide * at) / s.rate;
    double v = s.hz > 0 ? 0.6 * (2 * (ph - floor(ph)) - 1) + 0.2 * sin(6.283185 * 3 * ph) : 0;
    v += s.noise * (rand() / (double)RAND_MAX - 0.5);
    if (s.gap > 0 && at > 0.3 && at < 0.3 + s.gap / 2) v = 0;
    for (int c = 0; c < s.ch; ++c) x[i * s.ch + c] = (float)(c ? 0.8 * v : v);
  }
  return x;
}

int main(int argc, char**) {
  static Maker m;
  int tables = 0;
  for (const Sound& s : kSounds) {
    const std::vector<float> x = make_sound(s);
    for (int nf : {16, 64, 256}) {
      if (nf == 256 && s.n > 50000) continue;
      std::vector<float> want(nf * kFrameLen), got(nf * kFrameLen, 7.0f);
      Method how;
      float period;
      if (make_table(x.data(), s.ch, s.n, s.rate, nf, want.data(), &how, &period)) return printf("upstream makes none: %s\n", s.name), 1;
      for (int bite : {4096, 333, 50000}) {
        if (m.begin(x.data(), s.ch, s.n, s.rate, nf, got.data())) return printf("not begun: %s\n", s.name), 1;
        int r = 1, was = 0;
        while (r > 0) {
          int left = bite;
          r = m.run(&left);
          if (m.progress() < was) return printf("progress goes back: %s\n", s.name), 1;
          was = m.progress();
        }
        ++tables;
        if (r || m.method() != how || m.period() != period || memcmp(want.data(), got.data(), want.size() * 4))
          return printf("differs: %s, %d frames, bites of %d\n", s.name, nf, bite), 1;
      }
      if (nf == 64) printf("%-18s %s, period %.2f\n", s.name, how == kPitched ? "pitched" : "spectral", period);
    }
  }
  const float quiet[100] = {};
  float out[kFrameLen];
  int r = 1;
  if (m.begin(quiet, 1, 63, 48000, 1, out) != kErrShort || m.begin(quiet, 1, 100, 48000, 3, nullptr) != kErrArg || m.begin(quiet, 1, 100, 48000, 1, out)) return puts("not refused"), 1;
  while (r > 0) r = m.step();
  if (r != kErrSilent) return puts("silence makes a table"), 1;
  printf("%d tables are upstream's to the bit\n", tables);
  if (argc < 2) return 0;
  double longest = 0, all = 0;
  for (const Sound& s : kSounds) {         // each step's least time over the runs, then the longest step
    const std::vector<float> x = make_sound(s);
    std::vector<float> got(64 * kFrameLen);
    std::vector<double> least;
    for (int run = 0; run < 5; ++run) {
      m.begin(x.data(), s.ch, s.n, s.rate, 64, got.data());
      size_t k = 0;
      for (int r = 1; r > 0; ++k) {
        const double t = now_us();
        r = m.step();
        const double d = now_us() - t;
        if (!run) least.push_back(d);
        else least[k] = std::min(least[k], d);
      }
    }
    double most = 0, sum = 0;
    for (double d : least) most = std::max(most, d), sum += d;
    printf("%-18s 64 frames: %zu steps, the longest %.1f us, %.1f ms in all\n", s.name, least.size(), most, sum / 1000);
    longest = std::max(longest, most), all += sum;
  }
  return 0;
}
