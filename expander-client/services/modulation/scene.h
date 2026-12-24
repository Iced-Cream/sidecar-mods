// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/scene.h - the twelve scenes of a kit and the MORPH fader between two of them (port plan WP3.2b).
// Replaces sidecar-firmware ace19d7 core/mod/scene.cpp's state, edits, fader (move_fader, tick's smoothing and the
// stepped targets' side) and QUICK PERF rules. Not here: the values (upstream computes a + (base - a) x f from a base it
// keeps; here the runtime holds the base and each lock becomes a scale and an offset, modulation_svc.cpp), the files
// (records) and the pages' EDIT gestures.
#pragma once
#include <stdint.h>

#include "../common/learn_msg.h"
#include "mod/target.h"

namespace modsvc {

using core::mod::Tid;

constexpr int kScenes = 12, kLocks = 64;
constexpr int kFaderMax = 16383;
constexpr uint32_t kSmoothMs = 20, kHandoverMs = 200, kQpSmoothMaxMs = 100;
constexpr int kQpTakeSteps = 2;
enum Source : uint8_t { kPage = 1, kTouch, kWeb, kLearn, kQperf, kConsole };
using learn_msg::QpMode, learn_msg::kQpMutedOnly, learn_msg::kQpOff, learn_msg::kQpAlways;
constexpr uint8_t kQpMoved = 2, kQpMuted = 4;   // the knob's flags: moved since the Rytm booted, its macros muted

struct QpView {                                 // what the MORPH page says of the knob
  int pos;                                      // its last position, -1 none yet
  bool moved, muted;
  uint32_t ignored_ms;                          // when a turn was last not taken, the macros playing (MUTED ONLY); 0 never
};

struct Lock { uint16_t t, v; };                 // a target (target.h) and its value x 128
struct Scene {
  uint8_t n;
  Lock l[kLocks];
};
struct Merged { uint16_t t; int16_t a, b; };    // A's and B's locks, each target once; -1: that side does not lock it

struct Scenes {
  Scene s[kScenes];
  int a, b, sel;                                // -1 none; sel the scene the page shows
  int fader;                                    // as set, 0..16383, A at 0
  // the played fader: from `from` at set_ms to `fader`, smooth_ms later, linearly
  int played, from;
  uint32_t set_ms, smooth_ms;
  int src;                                      // the Source that set it last, 0 none
  bool upper;                                   // the stepped targets play B's side
  bool swapped;                                 // A or B changed since the last tick
  int qp_pos, qp_mode;
  bool qp_seen, qp_muted;
  uint32_t qp_ms;
  QpView qv;
  Merged m[2 * kLocks];
  int mn;
  bool stale;

  static bool ok(int n) { return n >= 0 && n < kScenes; }
  // What a scene may lock: any of upstream's targets but the Rytm's own scene and macros
  static bool target_ok(Tid t) {
    using namespace core::mod;
    static const uint8_t idx[kKinds] = {0, 8, 2, 12, 13, 8, 1, 8, 12, 12, 1, 0, 12, 12, 1};
    static const uint8_t par[kKinds] = {0, 16, 4, 2, 18, 3, 11, 3, 8, 5, 2, 0, 25, 26, 32};
    const Kind k = kind_of(t);
    return k < kKinds && index_of(t) < idx[k] && param_of(t) < par[k];
  }
  static int find(const Scene& x, Tid t) {
    for (int i = 0; i < x.n; ++i)
      if (x.l[i].t == t) return i;
    return -1;
  }
  void init() {
    clear_all();
    fader = played = from = 0, set_ms = 0, smooth_ms = kSmoothMs, src = 0, upper = false;
    qp_pos = -1, qp_mode = kQpMutedOnly, qp_seen = qp_muted = false, qp_ms = 0, qv = QpView{-1, false, false, 0};
  }
  void clear_all() {                            // no locks, no A, no B; the fader stays where it is
    for (Scene& x : s) x.n = 0;
    a = b = -1, sel = 0, mn = 0, stale = swapped = true;
  }

  // ---- edits: true when something changed
  bool lock(int n, Tid t, int v) {              // false too when the scene is full
    if (!ok(n) || !target_ok(t) || v < 0 || v > kFaderMax) return false;
    Scene& x = s[n];
    int i = find(x, t);
    if (i < 0) {
      if (x.n >= kLocks) return false;
      i = x.n++;
    }
    x.l[i] = Lock{t, (uint16_t)v};
    return stale = true;
  }
  bool unlock(int n, Tid t) {
    if (!ok(n)) return false;
    Scene& x = s[n];
    const int i = find(x, t);
    if (i < 0) return false;
    --x.n;
    for (int k = i; k < x.n; ++k) x.l[k] = x.l[k + 1];
    return stale = true;
  }
  bool clear(int n) { return ok(n) ? s[n].n = 0, stale = true : false; }
  bool copy(int from_, int to) { return ok(from_) && ok(to) && from_ != to ? s[to] = s[from_], stale = true : false; }
  bool set_ab(int na, int nb) {
    na = ok(na) ? na : -1, nb = ok(nb) ? nb : -1;
    if (na == a && nb == b) return false;
    a = na, b = nb;
    return stale = swapped = true;
  }
  bool select(int n) { return ok(n) && n != sel ? sel = n, true : false; }

  // ---- the fader: whichever source moved last wins; a change of source glides. True: it moved (the held edits let go)
  bool move(int v, int source, uint32_t smooth, uint32_t ms) {
    v = v < 0 ? 0 : v > kFaderMax ? kFaderMax : v;
    if (v == fader) return false;
    if (src && source != src) smooth = kHandoverMs;
    glide(v, smooth, ms);
    src = source;
    return true;
  }
  void glide(int v, uint32_t smooth, uint32_t ms) { from = played, set_ms = ms, smooth_ms = smooth, fader = v; }
  bool gliding() const { return played != fader; }
  // The Rytm's QUICK PERF knob (0..255) as the fader, upstream's rules: a baseline first, two steps to take the fader
  // from another source or a held edit, smoothed over the interval between its reports
  bool qperf(int pos, uint8_t flags, bool held, uint32_t ms) {
    if (!(flags & kQpMoved) || pos < 0 || pos > 255) return false;
    const bool muted = (flags & kQpMuted) != 0;
    if (muted != qp_muted) qp_muted = muted, qp_rebase();
    const int was = qv.pos;
    qv.pos = pos, qv.moved = true, qv.muted = muted;
    if (qp_mode == kQpOff || (qp_mode == kQpMutedOnly && !muted)) {
      if (qp_mode == kQpMutedOnly && pos != was) qv.ignored_ms = ms | 1;
      return qp_rebase(), false;
    }
    if (qp_pos < 0) return qp_pos = pos, false;
    const int d = pos > qp_pos ? pos - qp_pos : qp_pos - pos;
    if (!d || ((src != kQperf || held) && d < kQpTakeSteps)) return false;
    const uint32_t gap = ms - qp_ms;
    const uint32_t sm = !qp_seen ? kHandoverMs : gap <= kQpSmoothMaxMs ? (gap > kSmoothMs ? gap : kSmoothMs) : kSmoothMs;
    qp_seen = true, qp_pos = pos, qp_ms = ms;
    return move(pos * kFaderMax / 255, kQperf, sm, ms);
  }
  void qp_rebase() { qp_pos = -1, qp_seen = false; }

  // One tick: the played fader 0..1, the stepped targets' side and the merged list
  float tick(uint32_t ms) {
    const uint32_t el = ms - set_ms;
    played = el >= smooth_ms ? fader : from + (fader - from) * (int)el / (int)smooth_ms;
    const float f = (float)played / (float)kFaderMax;
    constexpr float kH = 1.0f / 64.0f;
    if (swapped) swapped = false, upper = f >= 0.5f;
    else if (upper ? f < 0.5f - kH : f >= 0.5f + kH) upper = !upper;
    if (stale) merge();
    return f;
  }
  void merge() {
    mn = 0;
    if (ok(a))
      for (int i = 0; i < s[a].n; ++i) m[mn++] = Merged{s[a].l[i].t, (int16_t)s[a].l[i].v, -1};
    if (ok(b))
      for (int i = 0; i < s[b].n; ++i) {
        int j = 0;
        while (j < mn && m[j].t != s[b].l[i].t) ++j;
        if (j < mn) m[j].b = (int16_t)s[b].l[i].v;
        else m[mn++] = Merged{s[b].l[i].t, -1, (int16_t)s[b].l[i].v};
      }
    stale = false;
  }
};

}  // namespace modsvc
