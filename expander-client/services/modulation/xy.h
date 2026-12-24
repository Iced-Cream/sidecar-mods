// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/xy.h - the XY pad: a finger on Display's XY page moves up to four targets an axis, each by its own
// depth, or the MORPH fader. Replaces sidecar-firmware ace19d7 core/mod/xypad.cpp: the slots, the touch, HOLD, the
// fader's way back, a kit change under the finger, the console's lines. Not here: the file (a record of the kit,
// modulation_svc.cpp) and the fader and the targets themselves, which the caller moves as told.
//   a target with a base     the base + depth x position x its range
//   one without (RYTM:, a sequencer's)   from its range's low end, or its high end for a depth below 0
//   MORPH                    the fader's place before the touch + depth x position x its whole way
// Lifted with HOLD off, all of it goes back; a RYTM: target is sent to its end once more, for the Rytm keeps what it had
// last. With HOLD on, all of it stays until the next touch or HOLD off.
#pragma once
#include <stdint.h>
#include <string.h>

#include "scene.h"
#include "targets.h"

namespace modsvc {

constexpr int kAxes = 2, kSlots = 4, kPadMax = 16383;
constexpr Tid kMorphT = 0xFFFF;                 // the fader: no target of target.h's
constexpr uint32_t kSettleMs = 5;               // the shortest time between two values of one RYTM: target

struct Slot { Tid t; int8_t depth; uint8_t reserved; };   // as the record holds it; t 0 none, depth in %
static_assert(sizeof(Slot) == 4, "the record's layout");

struct Pad {
  Slot s[kAxes][kSlots];
  bool hold;
  bool touch, held, stale;                      // stale: a kit change ended the touch, the finger is ignored until it lifts
  int at[kAxes];                                // 0..kPadMax
  int base;                                     // the fader before the touch, -1 none
  struct { Tid t; float v; } settle[kAxes * kSlots];
  int settling, offers;
  uint32_t settle_ms;
  bool dirty;

  void init() { memset(this, 0, sizeof *this), base = -1; }
  void clear_all() { memset(s, 0, sizeof s), hold = false; }

  static bool target_ok(Tid t) { return t == kMorphT || (valid(t) && kind_of(t) != kLoop); }   // (0.5.3 has its looper off)
  bool on() const { return touch || held; }
  bool busy() const { return on() || settling; }
  bool morphs() const {
    for (const auto& a : s)
      for (const Slot& x : a)
        if (x.t == kMorphT) return true;
    return false;
  }

  // ---- edits and the finger. sc: the fader they move; what moved it is kTouch
  void move(Scenes& sc, int v, uint32_t ms) { moved |= sc.move(v, kTouch, kSmoothMs, ms); }
  bool moved;                                   // the fader was moved since the caller looked: held edits let go
  void fader(Scenes& sc, uint32_t ms) {
    if (base < 0 || !morphs()) return;
    int v = base;
    for (int a = 0; a < kAxes; ++a)
      for (const Slot& x : s[a])
        if (x.t == kMorphT) v += x.depth * at[a] / 100;
    move(sc, v, ms);
  }
  void fader_back(Scenes& sc, uint32_t ms) {    // unless another source has moved it since
    if (base >= 0 && sc.src == kTouch) move(sc, base, ms);
    base = -1;
  }
  void let_go(const Slot& x, uint32_t ms) {
    if (!valid(x.t) || kind_of(x.t) != kRytm) return;
    int i = 0;
    while (i < settling && settle[i].t != x.t) ++i;
    if (i == kAxes * kSlots) return;
    if (i == settling) ++settling;
    const Span r = range(x.t);
    settle[i].t = x.t, settle[i].v = x.depth < 0 ? r.hi : r.lo, settle_ms = ms, offers = 0;
  }
  void release(Scenes& sc, uint32_t ms) {
    held = false;
    for (const auto& a : s)
      for (const Slot& x : a) let_go(x, ms);
    fader_back(sc, ms);
  }
  void morph_changed(Scenes& sc, uint32_t ms) {
    if (!on()) return;
    if (morphs()) fader(sc, ms);
    else fader_back(sc, ms);
  }
  bool set(int a, int i, Tid t, int depth, Scenes& sc, uint32_t ms) {
    if (a < 0 || a >= kAxes || i < 0 || i >= kSlots || !target_ok(t) || depth < -100 || depth > 100) return false;
    Slot& x = s[a][i];
    if (t == kMorphT && x.t != kMorphT && on() && base < 0) base = sc.fader;
    if (x.t != t && on()) let_go(x, ms);
    x = Slot{t, (int8_t)depth, 0};
    morph_changed(sc, ms);
    return dirty = true;
  }
  bool clear(int a, int i, Scenes& sc, uint32_t ms) {
    if (a < 0 || a >= kAxes || i < 0 || i >= kSlots) return false;
    if (on()) let_go(s[a][i], ms);
    s[a][i] = Slot{};
    morph_changed(sc, ms);
    return dirty = true;
  }
  void set_hold(bool h, Scenes& sc, uint32_t ms) {
    if (h == hold) return;
    hold = h, dirty = true;
    if (!h && held) release(sc, ms);
  }
  void pos(int x, int y, Scenes& sc, uint32_t ms) {
    if (stale) return;
    if (!touch) {                               // it takes a held state's place; the fader's base stays while the pad has it
      touch = true, held = false;
      if (morphs() && (base < 0 || sc.src != kTouch)) base = sc.fader;
    }
    at[0] = x > kPadMax ? kPadMax : x, at[1] = y > kPadMax ? kPadMax : y;
    fader(sc, ms);
  }
  void up(Scenes& sc, uint32_t ms) {
    if (stale) return void(stale = false);
    if (!touch) return;
    touch = false;
    if (hold) held = true;
    else release(sc, ms);
  }
  // Another kit or project: let go as a lifted finger does, a held state dropped with the fader left where it is. No
  // RYTM: target is sent anywhere: the Rytm has the new kit's macros by now.
  void leave(Scenes& sc, uint32_t ms) {
    if (touch) up(sc, ms), stale = true;
    if (held) held = false, base = -1;
    settling = 0;
  }

  // ---- one tick: put(target, offset in its steps, it plays from nothing) for each
  template <class F> void tick(uint32_t ms, F put) {
    Tid seen[kAxes * kSlots];
    int n = 0;
    auto first = [&](Tid t) {
      for (int i = 0; i < n; ++i)
        if (seen[i] == t) return false;
      return true;
    };
    for (int a = 0; on() && a < kAxes; ++a)
      for (const Slot& x : s[a]) {
        if (!valid(x.t)) continue;
        const Span r = range(x.t);
        const float d = (float)x.depth / 100.0f, w = (float)at[a] / (float)kPadMax;
        if (value_only(kind_of(x.t)) && first(x.t)) seen[n++] = x.t, put(x.t, d < 0 ? r.hi : r.lo, true);
        put(x.t, d * (knob_offset(kind_of(x.t)) ? 127.0f : r.hi - r.lo) * w, false);
      }
    for (int j = 0; j < settling; ++j)
      if (first(settle[j].t)) put(settle[j].t, settle[j].v, true);
    if (settling && ++offers >= 2 && ms - settle_ms > kSettleMs + 1) settling = 0;   // sent by now, the spacing kept
  }

  // ---- the console's lines
  static void target_name(Tid t, Text& o) {
    if (t == kMorphT) o.s("MORPH");
    else name(t, o);
  }
  static bool target(const char* p, int n, Tid* t) { return same(p, n, "MORPH") ? *t = kMorphT, true : parse(p, n, t); }
  void state(Text& o, bool locked) const {
    o.s("xy: hold ").s(hold ? "on" : "off").s(touch ? ", touch " : held ? ", held " : ", idle ").d(at[0]).c(' ').d(at[1]);
    for (int a = 0; a < kAxes; ++a)
      for (int i = 0; i < kSlots; ++i)
        if (s[a][i].t) o.s(a ? ", Y" : ", X").d(i + 1).c(' '), target_name(s[a][i].t, o), o.c(' ').sign(s[a][i].depth);
    if (locked) o.s(" - XY LOCKED (NEWER FILE)");
  }
  enum Said { kBad, kQuiet, kState };           // kQuiet: pos and up, which come every 30 ms while a finger drags
  Said command(const char* p, int n, Scenes& sc, uint32_t ms) {   // what follows "xy="
    const char* f[6];                           // the fields between ':'; the target of a set holds one itself
    int len[6], k = 0;
    for (int i = 0, from = 0; i <= n; ++i)
      if (i == n || p[i] == ':') {
        if (k == 6) return kBad;
        f[k] = p + from, len[k++] = i - from, from = i + 1;
      }
    auto word = [&](const char* w) { return len[0] == (int)strlen(w) && !memcmp(f[0], w, (size_t)len[0]); };
    int a, b;
    if (word("up") && k == 1) return up(sc, ms), kQuiet;
    if (word("pos") && k == 3 && number(f[1], len[1], 0, 1000000, &a, true) && number(f[2], len[2], 0, 1000000, &b, true))
      return pos(a, b, sc, ms), kQuiet;
    if (word("hold") && k == 2 && number(f[1], len[1], 0, 1, &a, true)) return set_hold(a == 1, sc, ms), kState;
    const int axis = k < 3 || len[1] != 1 ? -1 : upper(f[1][0]) == 'X' ? 0 : upper(f[1][0]) == 'Y' ? 1 : -1;
    if (axis < 0 || !number(f[2], len[2], 1, kSlots, &a, true)) return kBad;
    if (word("clear") && k == 3) return clear(axis, a - 1, sc, ms) ? kState : kBad;
    Tid t;
    if (!word("set") || k < 5 || !number(f[k - 1], len[k - 1], -100, 100, &b, true)) return kBad;
    if (!target(f[3], (int)(f[k - 1] - 1 - f[3]), &t)) return kBad;
    return set(axis, a - 1, t, b, sc, ms) ? kState : kBad;
  }
};

}  // namespace modsvc
