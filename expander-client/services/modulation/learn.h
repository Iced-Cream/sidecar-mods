// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/learn.h - MIDI learn: a controller of the Rytm's own MIDI or of a USB-A device moves the scenes'
// fader, picks scene A or B, or adds an offset to any modulation target. Replaces sidecar-firmware ace19d7
// core/mod/learn.cpp: arming, the routes, 14-bit controllers, the rule for taking the fader from another source, the
// console's lines. A box setting, not a kit's. Not here: the file (a record, modulation_svc.cpp) and where the
// messages come from (the client mod's two note routes).
#pragma once
#include <stdint.h>
#include <string.h>

#include "scene.h"
#include "targets.h"

namespace modsvc {

constexpr int kRoutes = 32, kPorts = 126;       // port 0 the Rytm, then the USB-A devices in the runtime's numbers
enum What : uint8_t { kFader, kA, kB, kTarget };

struct Route {                                  // as the record holds it
  uint8_t port, ch, cc, what;
  Tid t;                                        // kTarget: the target, and the offset at the controller's ends
  int8_t depth;
  uint8_t reserved;
};
static_assert(sizeof(Route) == 8, "the record's layout");

struct Learn {
  Route r[kRoutes];
  struct Heard {
    float v;                                    // 0..127.99, -1 none came yet
    uint8_t msb, lsb;
    bool fine;                                  // its low half (controller n + 32) was heard: 14 bits
  } h[kRoutes];
  int n;
  Route arm;                                    // what the next controller is learned for
  bool waiting, only;                           // only: it replaces every other route of its What
  int last;                                     // the route the last learn made, -1 none
  bool dirty;

  void init() { n = 0, last = -1, waiting = only = dirty = false; }

  int find(int port, int ch, int cc) const {
    for (int i = 0; i < n; ++i)
      if (r[i].port == port && r[i].ch == ch && r[i].cc == cc) return i;
    return -1;
  }
  bool add(const Route& x) {                    // in place of one on the same port, channel and controller
    int i = find(x.port, x.ch, x.cc);
    if (i < 0) {
      if (n >= kRoutes) return false;
      i = n++;
    }
    r[i] = x, h[i] = Heard{-1, 0, 0, false}, last = i;
    return dirty = true;
  }
  bool clear(int i) {
    if (i < 0 || i >= n) return false;
    --n;
    for (int k = i; k < n; ++k) r[k] = r[k + 1], h[k] = h[k + 1];
    last = last == i ? -1 : last > i ? last - 1 : last;
    return dirty = true;
  }
  static bool ok(const Route& x) {              // a route as a record may hold it
    return x.port < kPorts && x.ch < 16 && x.cc < 128 && x.what <= kTarget && (x.what != kTarget || valid(x.t)) &&
           x.depth >= -64 && x.depth <= 63;
  }

  // What a controller message comes to: which route it moved (-1 none) and to what value. False: it is nobody's.
  bool midi(int port, uint8_t st, uint8_t d1, uint8_t d2, int* route, float* v) {
    *route = -1;
    if ((st & 0xF0) != 0xB0 || port < 0 || port >= kPorts) return false;
    const int ch = st & 15;
    d1 &= 127, d2 &= 127;
    if (waiting) {
      waiting = false;
      Route x = arm;
      x.port = (uint8_t)port, x.ch = (uint8_t)ch, x.cc = d1;
      if (!add(x)) return last = -1, true;      // no room
      for (int j = n - 1; only && j >= 0; --j)
        if (j != last && r[j].what == x.what && (x.what != kTarget || r[j].t == x.t)) clear(j);
    }
    int i = find(port, ch, d1);
    if (i >= 0) {
      // the high half of 14 bits: with the last low half while it stays, else with the end nearest the old value, so
      // that it does not shoot past the low half that follows
      Heard& x = h[i];
      x.lsb = d2 == x.msb ? x.lsb : d2 > x.msb ? 0 : 127, x.msb = d2;
      return *route = i, *v = x.fine ? (float)(d2 << 7 | x.lsb) / 128.0f : (float)d2, true;
    }
    if (d1 >= 32 && d1 < 64 && (i = find(port, ch, d1 - 32)) >= 0) {
      h[i].fine = true, h[i].lsb = d2;
      return *route = i, *v = (float)(h[i].msb << 7 | d2) / 128.0f, true;
    }
    return false;
  }
  // Whether that value counts. While another source has the fader, or a held edit plays (`away`), a fader route takes it
  // only two steps from the value it acted on last: a pot's flicker neither steals the fader nor lets the edit go.
  bool take(int i, float v, bool away) {
    if (r[i].what == kFader && h[i].v >= 0 && away && (v > h[i].v ? v - h[i].v : h[i].v - v) < 2.0f) return false;
    h[i].v = v;
    return true;
  }
  int fader(int i) const { return (int)(h[i].fine ? h[i].v * 128.0f : h[i].v * 129.0f); }
  bool moves() const {                          // a target route has a value: it offsets its target on every tick
    for (int i = 0; i < n; ++i)
      if (r[i].what == kTarget && h[i].v >= 0) return true;
    return false;
  }
  float offset(int i) const {                   // 0 when it is no such route
    if (r[i].what != kTarget || h[i].v < 0) return 0;
    const float w = (h[i].v - 63.5f) / 63.5f;
    return (float)r[i].depth * (w > 1 ? 1 : w < -1 ? -1 : w);
  }

  // ---- the console's lines
  static bool parse_what(const char* s, int len, Route* o) {   // fader | a | b | NAME[:DEPTH]
    static const char* const k[] = {"FADER", "A", "B"};
    *o = Route{};
    for (int i = 0; i < 3; ++i)
      if (len == (int)strlen(k[i]) && small(s, k[i], len)) return o->what = (uint8_t)i, true;
    int c = 0;
    while (c < len && s[c] != ':') ++c;
    int d = c + 1;
    while (d < len && s[d] != ':') ++d;
    int depth = 32;
    if (d < len && !number(s + d + 1, len - d - 1, -64, 63, &depth)) return false;
    o->what = kTarget, o->depth = (int8_t)depth;
    return parse(s, d < len ? d : len, &o->t);
  }
  static bool small(const char* s, const char* caps, int len) {   // (these three words are written small, as upstream)
    for (int i = 0; i < len; ++i)
      if (s[i] != caps[i] + 32) return false;
    return true;
  }
  bool arm_for(const char* s, int len, bool only_) {
    Route x;
    if (!parse_what(s, len, &x)) return false;
    return arm = x, only = only_, waiting = true;
  }
  void what_name(int i, Text& o) const {
    static const char* const k[] = {"fader", "a", "b"};
    if (r[i].what < kTarget) o.s(k[r[i].what]);
    else name(r[i].t, o);
  }
  void line(int i, Text& o) const {             // "1: port 0 ch 1 CC 7 -> V3:P5 +32"
    o.d(i + 1).s(": port ").d(r[i].port).s(" ch ").d(r[i].ch + 1).s(" CC ").d(r[i].cc).s(" -> ");
    what_name(i, o);
    if (r[i].what == kTarget) o.c(' ').sign(r[i].depth);
  }
  bool command(const char* a, int len) {        // what follows "learn="; false: it cannot
    if (len == 3 && !memcmp(a, "off", 3)) return waiting = false, true;
    int k;
    if (len > 6 && !memcmp(a, "clear:", 6)) return number(a + 6, len - 6, 1, kRoutes, &k) && clear(k - 1);
    return arm_for(a, len, false);
  }
};

}  // namespace modsvc
