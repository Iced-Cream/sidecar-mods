// SPDX-License-Identifier: GPL-3.0-or-later
// tests/library/slices_check.cpp - LIBRARY's slice maps (services/library/slicefile.cpp): text read and written in pieces, and
// GRID, snaps and TRANSIENT from windows of a sample, against upstream's own functions on the whole. With "time" also
// how long a step's piece takes. `make check-slices` in services/. "edits WAV SAMPLE NAME EDIT.." prints the file upstream's
// functions make of the edits, for ../pool/test_slices.py.
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <string>
#include <vector>

#include "../../services/library/slicefile.h"
#include "../../upstream/core/wavetable/wav_read.h"

using namespace core::chop;

extern "C" int sniprintf(char* out, size_t cap, const char* f, ...) {
  va_list ap;
  va_start(ap, f);
  const int n = vsnprintf(out, cap, f, ap);
  va_end(ap);
  return n;
}
static double now_us() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1e6 + t.tv_nsec * 1e-3;
}
static int rnd(int n) { return rand() % n; }
static int fail(const char* what) { return printf("differs: %s\n", what), 1; }

static Map random_map(int n) {
  Map m;
  map_clear(&m);
  m.rate = 44100, m.ch = 2, m.frames = 4000000, m.size = 1234567, m.has_sha = rnd(2);
  for (uint8_t& b : m.sha) b = (uint8_t)rnd(256);
  snprintf(m.name, sizeof m.name, "a %d name", rnd(1000));
  if (rnd(5)) snprintf(m.sample, sizeof m.sample, "/Samples/kit %d/a b.wav", rnd(100));
  m.n = n, m.nalt = rnd(kMaxAlts + 1);
  for (int k = 0; k < m.nalt; ++k) snprintf(m.alt[k], kPathLen, "/Samples/alt %d.wav", k);
  uint32_t at = 0;
  for (int k = 0; k < n; ++k) {
    at += (uint32_t)(rnd(3) ? 0 : rnd(1000));
    const uint32_t end = at + 64 + (uint32_t)rnd(60000);
    slice_defaults(&m.s[k], at, end), at = end;
    for (int f = 0; f < kFields; ++f) {
      int lo, hi;
      field_range(f, &lo, &hi);
      if (rnd(2)) field_set(&m.s[k], f, lo + rnd(hi - lo + 1));
    }
    if (m.nalt && !rnd(6)) m.s[k].alt = (int8_t)rnd(m.nalt);
  }
  return m;
}
// upstream: fmt::load() with its chain, then read()
static bool whole(const std::string& t, const char* dir, Map* m, bool* up) {
  static char out[slicefile::kText + 1];
  char why[96];
  uint32_t n = 0;
  uint16_t mr = 0;
  const int v = version_of(t.data(), (uint32_t)t.size(), &mr);
  *up = v == 1;
  if (!v || memchr(t.data(), 0, t.size())) return false;
  if (v != 1) return read(t.data(), (uint32_t)t.size(), m, why, sizeof why, dir);
  return upgrade_v1(t.data(), (uint32_t)t.size(), out, slicefile::kText, &n) && read(out, n, m, why, sizeof why, "") &&
         read(out, n, m, why, sizeof why, dir);
}
static double worst = 0;
template <class F>
static int least(F f, int runs = 20) {   // the longest step of f(step times), the least of some runs
  double best = 1e9;
  for (int r = 0; r < runs; ++r) {
    double w = 0;
    f([&](auto&& step) { const double t = now_us(); const int x = step(); w = std::max(w, now_us() - t); return x; });
    best = std::min(best, w);
  }
  return worst = std::max(worst, best), (int)(best * 10 + .5);
}

// upstream's edits (chop.cpp), each on the whole sample: "grid:8" "trans:100" "add:F" "del:K" "split:K:F" "set:K:pitch:3" ..
static int edits(int argc, char** argv) {
  static uint8_t file[1 << 24];
  static char text[slicefile::kText + 1];
  FILE* f = fopen(argv[2], "rb");
  const uint32_t size = f ? (uint32_t)fread(file, 1, sizeof file, f) : 0;
  core::wavread::Info a;
  if (!core::wavread::parse(file, size, &a)) return 1;
  const int ch = a.ch > 1 ? 2 : 1;
  std::vector<int16_t> pcm((a.frames + 1) * (uint32_t)ch);
  for (uint32_t i = 0; i < a.frames; ++i)
    for (int c = 0; c < ch; ++c)
      pcm[i * (uint32_t)ch + (uint32_t)c] = (int16_t)std::max(-32768.f, std::min(32767.f, 32768.f * core::wavread::sample(a, file + a.data_off + i * core::wavread::frame_bytes(a) + (uint32_t)c * a.bits / 8)));
  Map m, undo;
  map_clear(&m);
  m.frames = a.frames, m.rate = a.rate, m.ch = (uint8_t)ch, m.size = size, m.has_sha = true;
  snprintf(m.sample, sizeof m.sample, "%s", argv[3]), snprintf(m.name, sizeof m.name, "%s", argv[4]);
  for (int k = 0; k < 32; ++k) sscanf(argv[5] + 2 * k, "%2hhx", &m.sha[k]);
  grid(&m, kDefaultGrid, pcm.data(), ch), undo = m;
  const auto near = [&](int at) { return snap(pcm.data(), ch, a.frames, (uint32_t)at); };
  for (int i = 6; i < argc; ++i) {
    char w[16] = "", field[16] = "";
    int x = 0, y = 0;
    if (sscanf(argv[i], "set:%d:%15[a-z]:%d", &x, field, &y) == 3) strcpy(w, "set");
    else sscanf(argv[i], "%15[a-z]:%d:%d", w, &x, &y);
    const Map was = m;
    const std::string s = w;
    bool ok = true;
    if (s == "grid") grid(&m, x, pcm.data(), ch);
    else if (s == "trans") {
      Onsets o;
      onsets_begin(&o, x), onsets_feed(&o, pcm.data(), ch, a.frames, a.frames), onsets_apply(o, &m, pcm.data(), ch);
    } else if (s == "add") ok = add_marker(&m, near(x));
    else if (s == "del") ok = m.n > 1 && del(&m, x - 1);
    else if (s == "merge") ok = merge(&m, x - 1);
    else if (s == "split") ok = x >= 1 && x <= m.n && split(&m, x - 1, near(y ? y : (int)(m.s[x - 1].start + (m.s[x - 1].end - m.s[x - 1].start) / 2)));
    else if (s == "start") ok = move_start(&m, x - 1, y);
    else if (s == "end") ok = move_end(&m, x - 1, y);
    else if (s == "undo") m = undo;
    else if (s == "set") {
      for (int k = x ? x - 1 : 0; k < (x ? x : m.n); ++k) field_set(&m.s[k], field_of(field), y);
    }
    if (ok) undo = was;
    fprintf(stderr, "%s\n", ok ? "ok" : "refused");
  }
  const int n = write(m, text, sizeof text);
  return fwrite(text, 1, (size_t)n, stdout) == (size_t)n ? 0 : 1;
}

int main(int argc, char** argv) {
  if (argc > 5 && !strcmp(argv[1], "edits")) return edits(argc, argv);
  static char out[slicefile::kText + 1], want[slicefile::kText + 1], up[slicefile::kText + 1];
  static slicefile::Save save;
  static slicefile::Load load;
  srand(1);
  int good = 0, refused = 0, resampled = 0;
  for (int i = 0; i < 12000; ++i) {
    Map m = random_map(1 + rnd(i & 1 ? 64 : 4));
    save.start(m);
    int r;
    while ((r = save.step(m, out)) > 0) {}
    const int n = write(m, want, sizeof want);
    if (r || save.n != n || memcmp(out, want, (size_t)n + 1)) return fail("a map written");
    std::string t(want, (size_t)n);
    if (i % 3 == 0) {                      // the sampler's v1: no header, relative paths, a region on lines of its own
      t.clear();
      for (int k = 0; k < m.n; ++k)
        t += "<region> sample=kick 1.wav key=" + std::to_string(36 + k) + (rnd(4) ? " " : "\n") + "offset=" +
             std::to_string(m.s[k].start) + " end=" + std::to_string(m.s[k].end - 1) + (rnd(2) ? " loop_mode=one_shot\n" : "\n");
    }
    const int damage = rnd(4);
    const bool whole_text = !damage;
    for (int k = damage; k > 0; --k) {     // damage, and what an editor may add
      static const char* add[] = {"/* a\n<region> */", "// c /* d\n", "<group> volume=3\n", "\n<region> end=-1\n", "/*", "<", "=", "#", "\\", "\n<control>\n", "*/", " min=2"};
      const size_t at = t.empty() ? 0 : (size_t)rnd((int)t.size());
      if (rnd(2)) t.insert(at, add[rnd(12)]);
      else if (!t.empty()) rnd(9) ? t.erase(at, (size_t)rnd(12)) : t.insert(at, 1, 0);
    }
    Map a, b;
    bool a_up, b_ok, a_ok = whole(t, "/Samples/kit", &a, &a_up);
    load.start(t.data(), (uint32_t)t.size(), "/Samples/kit", &b, up);
    while ((r = load.step()) > 0) {}
    b_ok = !r;
    if (load.again && !a_ok) {             // (upstream refuses its own map when the first slice has its own sample)
      if (whole_text && m.sample[0] && (!b_ok || write(b, out, sizeof out) != (int)t.size() || t != out)) return fail("a map with its first slice resampled");
      ++resampled;
      continue;
    }
    if (a_ok != b_ok) return printf("%s\n%d %d %s\n", t.c_str(), a_ok, b_ok, load.why), fail("whether a map is read");
    if (a_ok && (memcmp(&a, &b, sizeof a) || a_up != load.upgraded)) return fail("a map read");
    ++(a_ok ? good : refused);
  }
  printf("%d maps read as upstream does, %d refused as it does, %d read that it refuses\n", good, refused, resampled);

  std::vector<int16_t> pcm(2 * 300000);
  for (int ch = 1; ch <= 2; ++ch)
    for (int i = 0; i < 400; ++i) {
      const uint32_t frames = (uint32_t)(i < 50 ? 100 + rnd(3000) : 3000 + rnd(290000)), rate = (uint32_t)(rnd(2) ? 48000 : 22050 * (1 + rnd(8)));
      for (uint32_t k = 0, gap = 1; k < frames; ++k) {
        gap = rnd(9000) ? gap + 1 : 0;
        for (int c = 0; c < ch; ++c)
          pcm[k * (uint32_t)ch + (uint32_t)c] = (int16_t)(20000 * exp(-(double)gap / 2000) * sin(k * 0.03 + c) + (rnd(3) ? 0 : rnd(40) - 20));
      }
      Map m = random_map(3), g;
      m.frames = frames, m.rate = rate, m.ch = (uint8_t)ch, g = m;
      int n = 2 + rnd(63);
      grid(&m, n, pcm.data(), ch);
      uint32_t at[kMaxSlices];
      slicefile::grid_points(frames, &n, at);
      std::vector<int16_t> win;            // only what is read, so that a sanitizer sees anything else
      const uint32_t reach = slicefile::reach(rate);
      const auto window = [&](uint32_t from, uint32_t end) {
        win.assign(pcm.begin() + from * (uint32_t)ch, pcm.begin() + end * (uint32_t)ch);
        return slicefile::whole(win.data(), from, ch);
      };
      const auto around = [&](uint32_t x, uint32_t r) { return window(x > r + 1 ? x - r - 1 : 0, std::min(frames, x + r + 1)); };
      for (int k = 1; k < n; ++k) at[k] = snap(around(at[k], reach), ch, frames, at[k], reach);
      slicefile::grid(&g, n, at);
      if (memcmp(&m, &g, sizeof m)) return fail("GRID");
      Onsets a, b;
      const int sens = rnd(128);
      onsets_begin(&a, sens), onsets_begin(&b, sens);
      onsets_feed(&a, pcm.data(), ch, frames, frames);
      while (b.pos + 256 <= frames) {
        const uint32_t to = std::min(frames, b.pos + 1024);
        const uint32_t from = b.pos > 256 ? b.pos - 256 : 0;
        onsets_feed(&b, window(from, to), ch, frames, to);
      }
      if (memcmp(&a, &b, sizeof a)) return fail("TRANSIENT");
    }
  puts("GRID, its snaps and TRANSIENT from windows of a sample: as upstream's on the whole");
  if (argc < 2) return 0;

  Map m, b;
  char why[64];
  do m = random_map(64);
  while (!read(want, (uint32_t)write(m, want, sizeof want), &b, why, sizeof why, "") || b.n < 64);
  printf("writing 64 slices, the longest step: %.1f us", least([&](auto step) { save.start(m); while (step([&] { return save.step(m, out); }) > 0) {} }) / 10.0);
  double t = 1e9;
  for (int k = 0; k < 20; ++k) { const double s = now_us(); write(m, want, sizeof want); t = std::min(t, now_us() - s); }
  printf(" (upstream's in one: %.1f)\n", t);
  printf("reading them (%d bytes): %.1f us", save.n, least([&](auto step) { load.start(out, (uint32_t)save.n, "", &b, up); while (step([&] { return load.step(); }) > 0) {} }) / 10.0);
  t = 1e9;
  for (int k = 0; k < 20; ++k) { const double s = now_us(); read(out, (uint32_t)save.n, &b, why, sizeof why, ""); t = std::min(t, now_us() - s); }
  printf(" (upstream's in one: %.1f)\n", t);
  Onsets o;
  onsets_begin(&o, 100);
  printf("TRANSIENT, 1024 stereo frames: %.1f us\n", least([&](auto step) {
    onsets_begin(&o, 100);
    while (step([&] { onsets_feed(&o, pcm.data(), 2, 290000, o.pos + 1024); return o.pos + 256 <= 290000; }) > 0) {}
  }) / 10.0);
  return 0;
}
