// SPDX-License-Identifier: GPL-3.0-or-later
// tests/play/lanes_check.cpp - SONG's lanes in pieces (../../services/play/song_lanes.h) against upstream's build_lanes, on
// random takes, also one that grows while they are made.
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "song_lanes.h"

using namespace core::song;

extern "C" int vsniprintf(char* out, size_t cap, const char* fmt, va_list ap) { return vsnprintf(out, cap, fmt, ap); }
extern "C" int sniprintf(char* out, size_t cap, const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  const int n = vsnprintf(out, cap, fmt, ap);
  va_end(ap);
  return n;
}

// (field by field: the padding between them is nobody's)
static bool same(const Block* a, const Block* b, int n) {
  for (int i = 0; i < n; ++i)
    if (a[i].t0 != b[i].t0 || a[i].t1 != b[i].t1 || a[i].v != b[i].v) return false;
  return true;
}
static bool same(const Point* a, const Point* b, int n) {
  for (int i = 0; i < n; ++i)
    if (a[i].t != b[i].t || a[i].v != b[i].v) return false;
  return true;
}
static bool same(const Lanes& a, const Lanes& b) {
  if (memcmp(&a, &b, offsetof(Lanes, blocks)) || memcmp(a.marks, b.marks, sizeof a.marks)) return false;
  bool ok = same(a.blocks, b.blocks, a.nblocks) && same(a.mutes, b.mutes, a.nmutes) && same(a.scenes, b.scenes, a.nscenes) &&
            same(a.perf, b.perf, a.nperf) && same(a.tempo, b.tempo, a.ntempo);
  for (int k = 0; k < a.nlanes; ++k)
    ok = ok && !strcmp(a.lane[k].label, b.lane[k].label) && a.lane[k].sidecar == b.lane[k].sidecar && a.lane[k].n == b.lane[k].n &&
         same(a.lane[k].p, b.lane[k].p, a.lane[k].n);
  return ok;
}

int main() {
  int wrong = 0;
  static Lanes want;
  static LaneBuilder got;
  for (int seed = 1; seed <= 400; ++seed) {
    srand((unsigned)seed);
    const auto r = [](int n) { return rand() % n; };
    static Take t;
    const int n = seed % 50 == 0 ? 65536 : seed < 4 ? seed - 1 : 1 + r(3000), keys = 1 + r(90), more = r(200);
    std::vector<Ev> ev((size_t)(n + more));
    uint32_t at = 0;
    for (Ev& e : ev) {
      static const uint8_t moved[] = {kParam, kParam, kCc, kSc, kSrc, kPerf}, other[] = {kSw, kMute, kScene, kTempo, kMark, kPlay};
      const int k = r(keys) * r(keys) / keys;
      e = {};
      e.t = at += (uint32_t)r(40);
      e.type = r(12) ? moved[k % 6] : other[r(6)];
      e.a = (uint8_t)(e.type == kScene ? r(13) : e.type == kParam && r(9) == 0 ? 0x40 : k % 13);
      e.b = (uint16_t)(e.type == kSw ? r(128) : k * 5);
      e.v = (uint32_t)(e.type == kMute ? r(4096) : e.type == kTempo ? 3600 + r(30000) : r(e.type == kParam ? 16384 : 140));
    }
    t.ev = ev.data(), t.n = n, t.end = r(2) ? at + 100 : 0, t.pattern = r(129) - 1, t.mutes = (uint32_t)r(4096), t.scene = r(13);
    build_lanes(t, &want);
    got.begin(t);
    t.n += more;
    int pieces = 1;
    for (; !got.piece(t, 64); ++pieces) {}
    if (!same(want, got.o) || pieces > 2 * (n / 64 + 1)) ++wrong, printf("take %d (%d events): not the same lanes\n", seed, n);
  }
  printf("%s 400 takes' lanes, %d wrong\n", wrong ? "FAIL" : "ok  ", wrong);
  return wrong != 0;
}
