// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/rytm.h - the Rytm's own sound parameters, scene and PERF macros, moved from here (port plan WP3.2b).
// Replaces sidecar-firmware ace19d7 core/mod/rytm_param.cpp and rytm_out.cpp: what goes to the Rytm, when and in what
// order is theirs, and so are the messages, which the client mod's box/params.c plays (0026's part of it).
//
// The Rytm has each parameter's base, so what goes out is an offset on it (MIDI learn, the XY pad) or, from MORPH, the
// two scenes' values, between which the Rytm goes by itself: a sweep of the fader sends the fader alone. A list (a filter
// type, a sample) takes a side's value whole, as an override. In a message (5A 01, then):
//   04 OFFSET   kit ramp n {t w v(2)} x n        1/64 step, 14-bit two's complement
//   05 OVERRIDE kit ramp n {t w v(2) mix} x n    1/128 step; mix 127 all of it, 0 lets go
//   06 CLEAR    kit ramp mask(2)                 all of these tracks' parameters
//   09 MORPH    kit n {t w flags a(2) b(2)} x n  1/128 step; flags 1 A, 2 B; 0 ends it
//   0A FADER    kit f(2) ramp
//   02 SCENE    n 0..12        03 PERF  macro 1..12, value        08 LINE  n text, for the header (scene_edit.h)
// with t the track (12 the FX track), w the word, a number of two bytes its upper 7 bits first, kit the Rytm's kit as it
// last said (it drops what is meant for another) and ramp the way there in its audio blocks.
//   - An 04, 05, 09 and 0A at most every 5 ms each, with what changed (what lets go first, then the oldest).
//   - All of it again every 100 ms (09: a second): the Rytm lets go of everything after 250 ms without a word.
//   - At most 16 KB a second; past that the 5 ms stretch, and only what lets go does not wait.
//   - A ramp lasts until its parameter's next change, so that a moving value is a line.
// Not here: a sequencer's step locks (upstream's rp_lock), which are Play's own (box/play.c), and the fall back to CCs and
// to 05 for MORPH, which an older mod needs: the client mod comes with this service.
//
// The client mod says what it needs to know (5A 01 20 new kit m0..m11): new 1 when it holds nothing of ours, the kit, and
// each track's own machine, 7F where the Sidecar plays: there words 9..24 are the Sidecar's P1..P16.
#pragma once
#include <stdint.h>
#include <string.h>

#include "../common/stock_machines.h"
#include "targets.h"

namespace modsvc {

constexpr int kRytmParams = 128, kRytmMsgMax = 2 + 4 + 7 * 20;
constexpr uint8_t kRytmMsg = 0x5A;
enum : uint8_t { kOpScene = 2, kOpPerf = 3, kOpOffset = 4, kOpOverride = 5, kOpClear = 6, kOpMorph = 9, kOpFader = 10, kOpLine = 8, kOpBox = 0x20 };
constexpr int kMostOffsets = 28, kMostOverrides = 22, kMostMorphs = 20;
constexpr uint32_t kGridUs = 5000, kRefreshMs = 100, kMorphRefreshMs = 1000, kKitWaitMs = 100, kSpacingMs = 5;
constexpr uint32_t kBytesPerS = 16384;
constexpr int kLeastOffset = 4;                 // in 1/64 steps: a smaller change waits
constexpr uint8_t kNoMachine = 0x7F;

struct Rytm {
  static constexpr int16_t kNone = INT16_MIN;
  struct Param {
    uint8_t t1, w;                              // the track + 1, 0 free
    bool rel;                                   // no source has it any more: its 0 goes first
    bool morph, part, upper;                    // MORPH has it; part: as an 09, else (a list) a side's value whole
    uint8_t mix, flags;                         // the override and the 09 wanted
    int8_t flags_sent;                          // -1 none
    int16_t mix_sent, off_sent;                 // -1 none, kNone none
    int32_t ovr_sent;                           // -1 none
    uint16_t ovr, a, b, a_sent, b_sent;
    float off;                                  // in steps
    uint32_t off_ms, chg_ms, chg_gap, ovr_ms, m_ms;   // when each went; an offset's last change and the time between two
  };
  Param p[kRytmParams];
  int top;                                      // one past the highest in use
  bool on;                                      // the client mod has said what it has
  uint8_t machine[12];
  int kit;                                      // -1 not known
  uint16_t clear;                               // tracks owed an 06
  bool started, ovr_first;
  bool hold, waits;                             // another kit: nothing goes out until its settings are in; not in yet
  uint32_t last_us, off_us, ovr_us, fad_us, mph_us, ms;   // ms: the service's, at this tick
  uint32_t kit_ms, live_ms;                     // when the box said another kit, and when this service went over to one
  float credit;
  uint16_t fader;
  int32_t fader_sent;
  uint32_t fader_ms, fader_chg_ms, fader_gap;
  struct { int16_t sent, want; uint32_t at; } out[13];   // the scene, then the macros

  void init() {
    memset(this, 0, sizeof *this);
    kit = -1, fader_sent = -1;
    memset(machine, kNoMachine, sizeof machine);
    forget_out();
  }
  void forget_out() {
    for (auto& x : out) x.sent = x.want = -1;
  }

  // ---- the parameters in use
  Param* find(int t, int w) {
    for (int i = 0; i < top; ++i)
      if (p[i].t1 == t + 1 && p[i].w == w) return &p[i];
    return nullptr;
  }
  Param* get(int t, int w) {
    if (Param* x = find(t, w)) return x;
    for (int i = 0; i < kRytmParams; ++i)
      if (!p[i].t1) {
        p[i] = Param{};
        p[i].t1 = (uint8_t)(t + 1), p[i].w = (uint8_t)w;
        p[i].off_sent = kNone, p[i].ovr_sent = p[i].mix_sent = p[i].flags_sent = -1;
        if (i >= top) top = i + 1;
        return &p[i];
      }
    return nullptr;                             // full, as the Rytm's own table is by then
  }
  void maybe_free(Param& x) {
    if (!x.t1 || x.off != 0 || x.morph) return;
    if ((x.off_sent != kNone && x.off_sent != 0) || x.mix_sent > 0 || x.flags_sent > 0) return;
    x.t1 = 0;
    while (top && !p[top - 1].t1) --top;
  }
  bool active(int t, int w) const {             // it is heard there now: not under the Sidecar's sound, nor an empty place
    if (t == 12 || w < 9 || w > 24) return true;
    if (machine[t] == kNoMachine) return false;
    return w > 16 || machine[t] >= stock_machines::kCount || stock_machines::labels()[machine[t]][w - 9][0];
  }
  bool active(const Param& x) const { return active(x.t1 - 1, x.w); }

  // ---- the layer's side
  static uint16_t q128(float steps) {
    const int v = (int)(steps * 128.0f + 0.5f);
    return (uint16_t)(v < 0 ? 0 : v > 16383 ? 16383 : v);
  }
  void offset(Tid t, float steps) {
    int tr, w;
    if (!rytm_word(t, &tr, &w)) return;
    if (override_only(t)) steps = 0;
    Param* x = steps != 0 ? get(tr, w) : find(tr, w);
    if (!x) return;
    x->off = steps;
    if (steps != 0) x->rel = false;
    maybe_free(*x);
  }
  // Both scenes' values, -1 where one does not lock it (x 128)
  void morph(Tid t, int a, int b, bool upper) {
    int tr, w;
    if (!rytm_word(t, &tr, &w) || (w >= 48 && w <= 55)) return;      // (VM1..AT4 take offsets only)
    Param* x = get(tr, w);
    if (!x) return;
    x->morph = true, x->part = !override_only(t), x->flags = 0;
    if (x->part) {
      x->a = a >= 0 ? (uint16_t)a : 0, x->b = b >= 0 ? (uint16_t)b : 0, x->mix = 0;
      x->flags = (uint8_t)((a >= 0 ? 1 : 0) | (b >= 0 ? 2 : 0));
    } else {
      const int side = upper ? b : a;
      x->ovr = (uint16_t)(a >= 0 && b >= 0 ? side : a >= 0 ? a : b), x->mix = side >= 0 ? 127 : 0;
    }
  }
  void let_go(Tid t, bool all) {                // MORPH moves t no more, or nothing does
    int tr, w;
    if (!rytm_word(t, &tr, &w)) return;
    Param* x = find(tr, w);
    if (!x) return;
    if (all) x->off = 0, x->rel = true;
    x->morph = x->part = false, x->mix = 0, x->flags = 0;
    maybe_free(*x);
  }
  // The scene (0) and the macros (1..12): at once, or 5 ms after the last
  template <class F> void set(int i, int v, uint32_t now, F tell) {
    auto& x = out[i];
    if (v == (x.want >= 0 ? x.want : x.sent)) return;
    if (x.want >= 0 && v == x.sent) return void(x.want = -1);
    x.want = (int16_t)v;
    if (x.sent < 0 || now - x.at >= kSpacingMs) send_out(i, now, tell);
  }
  template <class F> void send_out(int i, uint32_t now, F tell) {
    auto& x = out[i];
    const uint8_t b[5] = {kRytmMsg, 1, i ? kOpPerf : kOpScene, (uint8_t)(i ? i : x.want), (uint8_t)x.want};
    if (tell(b, i ? 5 : 4)) x.sent = x.want, x.want = -1, x.at = now;
  }
  void forget(int i) { out[i].sent = out[i].want = -1; }   // the Rytm may change it meanwhile
  template <class F> void out_tick(uint32_t now, F tell) {
    for (int i = 0; i < 13; ++i)
      if (out[i].want >= 0 && now - out[i].at >= kSpacingMs) send_out(i, now, tell);
  }

  // ---- the box
  void forget_sent() {
    for (int i = top - 1; i >= 0; --i) {
      if (!p[i].t1) continue;
      p[i].off_sent = kNone, p[i].ovr_sent = p[i].mix_sent = p[i].flags_sent = -1;
      maybe_free(p[i]);
    }
    fader_sent = -1;
  }
  void box(const uint8_t* d, int n, uint32_t now) {   // what follows 5A 01 20
    if (n < 14 || d[1] > 127) return;
    memcpy(machine, d + 2, sizeof machine);
    if (d[0] || !on) on = true, clear = 0, forget_sent(), forget_out();
    if (d[1] == kit) return;
    const bool had = kit >= 0;
    kit = d[1];
    if (!had) return;
    // Nothing of the old kit's goes out under the new one's number: it waits for this service's own change of kit, which
    // the core tells it of on its own (LIVE), a little before or after
    clear = 0x1FFF, forget_sent();
    kit_ms = now, hold = true, waits = !live_ms || now - live_ms > kKitWaitMs;
  }
  void went_over(uint32_t now) { live_ms = now ? now : 1, waits = false; }   // this service has another kit's settings
  void project(uint32_t now) { clear = 0x1FFF, forget_sent(), kit_ms = now, hold = true, waits = false; }   // all of it anew
  void layer_done() { hold = hold && waits; }   // and has played them for a tick
  bool ready() const { return on && kit >= 0; }
  bool busy() const {
    for (const auto& x : out)
      if (x.want >= 0) return true;
    return top || (clear && ready());
  }

  // ---- what goes out
  int want_off(const Param& x) const {
    if (!active(x)) return 0;
    const float v = x.off * 64.0f;
    const int i = (int)(v + (v < 0 ? -0.5f : 0.5f));
    return i < -8192 ? -8192 : i > 8191 ? 8191 : i;
  }
  int want_mix(const Param& x) const { return active(x) ? x.mix : 0; }
  int want_flags(const Param& x) const { return x.morph && x.part && active(x) ? x.flags : 0; }
  // a record's turn, 0 none: 1 it lets go, 2 it changed, 3 once more
  int off_turn(const Param& x) const {
    const int v = want_off(x);
    if (x.off_sent == kNone) return v ? 2 : 0;
    if (!v && x.off_sent) return x.rel ? 1 : 2;
    const int d = v - x.off_sent;
    if (d >= kLeastOffset || d <= -kLeastOffset) return 2;
    return x.off_sent && ms - x.off_ms >= kRefreshMs ? 3 : 0;
  }
  int ovr_turn(const Param& x) const {
    if (want_flags(x) || x.flags_sent > 0) return 0;                  // the 09 has it
    const int mix = want_mix(x);
    if (mix != x.mix_sent) return mix ? 2 : x.mix_sent > 0 ? 1 : 0;
    if (mix && x.ovr != x.ovr_sent) return 2;
    return x.mix_sent > 0 && ms - x.ovr_ms >= kRefreshMs ? 3 : 0;
  }
  int mph_turn(const Param& x) const {
    const int f = want_flags(x);
    if (!f) return x.flags_sent > 0 ? 1 : 0;
    if (f != x.flags_sent || x.a != x.a_sent || x.b != x.b_sent) return 2;
    return ms - x.m_ms >= kMorphRefreshMs ? 3 : 0;
  }
  // at most n of them, the first turn first, the oldest first within one; *changed how many are more than a repeat
  template <class T> int choose(Param** to, int n, T turn, uint32_t Param::*at, bool only_first, int* changed) {
    struct { Param* x; uint8_t turn; uint32_t at; } c[kRytmParams];
    int m = 0, ch = 0, k = 0;
    for (int i = 0; i < top; ++i) {
      const int r = p[i].t1 ? turn(p[i]) : 0;
      if (!r || (only_first && r != 1)) continue;
      c[m].x = &p[i], c[m].turn = (uint8_t)r, c[m++].at = p[i].*at;
      ch += r < 3;
    }
    for (; k < n && k < m; ++k) {
      int b = k;
      for (int i = k + 1; i < m; ++i)
        if (c[i].turn < c[b].turn || (c[i].turn == c[b].turn && (int32_t)(c[i].at - c[b].at) < 0)) b = i;
      const auto x = c[k];
      c[k] = c[b], c[b] = x;
      to[k] = c[k].x;
    }
    *changed = ch;
    return k;
  }
  static uint8_t hi(int v) { return (uint8_t)(v >> 7 & 0x7F); }
  static uint8_t lo(int v) { return (uint8_t)(v & 0x7F); }
  static int blocks(uint32_t us) {              // of 32 frames
    const int b = (int)((us * 3u + 1000u) / 2000u);
    return b < 1 ? 1 : b > 127 ? 127 : b;
  }
  template <class F> bool send(uint8_t* b, int n, F tell) {   // b[0..2) is this service's to fill
    b[0] = kRytmMsg, b[1] = 1;
    if (!tell(b, n)) return false;
    credit -= (float)(n + 5);                   // as upstream counts it: F0 7D 52 54 and F7 too
    const float least = -(float)kBytesPerS / 10.0f;
    if (credit < least) credit = least;
    return true;
  }
  // until the next message with this parameter: the 5 ms, or the wait for the bytes, as often as the changed ones need
  int ramp(int bytes, int rounds, uint32_t own_us) const {
    const float wait = ((float)bytes - credit) * (1e6f / (float)kBytesPerS);
    const uint32_t r = (wait > (float)kGridUs ? (uint32_t)wait : kGridUs) * (uint32_t)(rounds < 1 ? 1 : rounds);
    return blocks(own_us > r ? own_us : r);
  }
  template <class F> bool send_offsets(uint32_t us, bool only_first, F tell) {
    Param* r[kMostOffsets];
    int changed;
    const int n = choose(r, kMostOffsets, [this](const Param& x) { return off_turn(x); }, &Param::off_ms, only_first, &changed);
    if (!n) return false;
    uint32_t own = 0;                           // the shortest time between two changes among those that go on moving
    bool any = false;
    for (int i = 0; i < n; ++i) {
      const Param& x = *r[i];
      const int v = want_off(x);
      if (x.off_sent == kNone || v == x.off_sent || !v || !x.chg_gap || ms - x.chg_ms >= kRefreshMs) continue;
      const uint32_t d = (ms - x.chg_ms < x.chg_gap ? ms - x.chg_ms : x.chg_gap) * 1000u;
      if (!any || d < own) own = d, any = true;
    }
    uint8_t b[kRytmMsgMax];
    b[2] = kOpOffset, b[3] = (uint8_t)kit, b[5] = (uint8_t)n;
    b[4] = (uint8_t)ramp(11 + 4 * n, (changed + kMostOffsets - 1) / kMostOffsets, own);
    for (int i = 0; i < n; ++i) {
      const int v = want_off(*r[i]) & 0x3FFF;
      uint8_t* q = b + 6 + 4 * i;
      q[0] = (uint8_t)(r[i]->t1 - 1), q[1] = r[i]->w, q[2] = hi(v), q[3] = lo(v);
    }
    off_us = us;
    if (!send(b, 6 + 4 * n, tell)) return false;
    for (int i = 0; i < n; ++i) {
      Param& x = *r[i];
      const int v = want_off(x);
      if (v != x.off_sent) x.chg_gap = x.off_sent != kNone && ms - x.chg_ms < kRefreshMs ? ms - x.chg_ms : 0, x.chg_ms = ms;
      x.off_sent = (int16_t)v, x.off_ms = ms;
    }
    for (int i = 0; i < n; ++i) maybe_free(*r[i]);
    return true;
  }
  template <class F> bool send_overrides(uint32_t us, bool only_first, F tell) {
    Param* r[kMostOverrides];
    int changed;
    const int n = choose(r, kMostOverrides, [this](const Param& x) { return ovr_turn(x); }, &Param::ovr_ms, only_first, &changed);
    if (!n) return false;
    uint8_t b[kRytmMsgMax];
    b[2] = kOpOverride, b[3] = (uint8_t)kit, b[5] = (uint8_t)n;
    b[4] = (uint8_t)ramp(11 + 5 * n, (changed + kMostOverrides - 1) / kMostOverrides, 0);
    for (int i = 0; i < n; ++i) {
      const Param& x = *r[i];
      uint8_t* q = b + 6 + 5 * i;
      q[0] = (uint8_t)(x.t1 - 1), q[1] = x.w, q[2] = hi(x.ovr), q[3] = lo(x.ovr), q[4] = (uint8_t)want_mix(x);
    }
    ovr_us = us;
    if (!send(b, 6 + 5 * n, tell)) return false;
    for (int i = 0; i < n; ++i) r[i]->ovr_sent = r[i]->ovr, r[i]->mix_sent = (int16_t)want_mix(*r[i]), r[i]->ovr_ms = ms;
    for (int i = 0; i < n; ++i) maybe_free(*r[i]);
    return true;
  }
  template <class F> void send_morph(uint32_t us, F tell) {   // the fader first, then the scenes' values it goes between
    bool live = false;
    for (int i = 0; i < top && !live; ++i) live = p[i].t1 && (want_flags(p[i]) || p[i].flags_sent > 0);
    if (!live) return;
    if (us - fad_us >= kGridUs && (fader != fader_sent || ms - fader_ms >= kRefreshMs)) {
      const bool move = fader != fader_sent;
      const uint32_t gap = ms - fader_chg_ms;
      const bool going = move && fader_sent >= 0 && gap < kRefreshMs;
      uint8_t b[7] = {0, 0, kOpFader, (uint8_t)kit, hi(fader), lo(fader),
                      (uint8_t)(going ? blocks((gap > fader_gap && fader_gap ? fader_gap : gap) * 1000u) : 1)};
      fad_us = us;
      if (send(b, 7, tell)) {
        if (move) fader_gap = going ? gap : 0, fader_chg_ms = ms;
        fader_sent = fader, fader_ms = ms;
      }
    }
    if (us - mph_us < kGridUs || fader_sent < 0) return;
    Param* r[kMostMorphs];
    int changed;
    const int n = choose(r, kMostMorphs, [this](const Param& x) { return mph_turn(x); }, &Param::m_ms, credit < 0, &changed);
    if (!n) return;
    uint8_t b[kRytmMsgMax];
    b[2] = kOpMorph, b[3] = (uint8_t)kit, b[4] = (uint8_t)n;
    for (int i = 0; i < n; ++i) {
      const Param& x = *r[i];
      const int f = want_flags(x), a = f ? x.a : 0, v = f ? x.b : 0;
      uint8_t* q = b + 5 + 7 * i;
      q[0] = (uint8_t)(x.t1 - 1), q[1] = x.w, q[2] = (uint8_t)f, q[3] = hi(a), q[4] = lo(a), q[5] = hi(v), q[6] = lo(v);
    }
    mph_us = us;
    if (!send(b, 5 + 7 * n, tell)) return;
    for (int i = 0; i < n; ++i) {
      Param& x = *r[i];
      const int f = want_flags(x);
      if (!f && x.flags_sent > 0) x.mix_sent = 0, x.ovr_sent = -1;
      x.flags_sent = (int8_t)f, x.a_sent = x.a, x.b_sent = x.b, x.m_ms = ms;
    }
    for (int i = 0; i < n; ++i) maybe_free(*r[i]);
  }
  // Before the sources of a millisecond and after them, as upstream. tell(bytes, n): false, it could not be sent
  template <class F> void tick(uint32_t us, uint32_t now, F tell) {
    if (!started) started = true, last_us = us, off_us = ovr_us = us - 2 * kGridUs;
    const uint32_t d = us - last_us;
    last_us = us, ms = now;
    credit += (float)d * ((float)kBytesPerS * 1e-6f);
    if (credit > (float)kBytesPerS / 10.0f) credit = (float)kBytesPerS / 10.0f;
    if (!ready() || !(top || clear)) return;
    if (clear) {
      uint8_t b[7] = {0, 0, kOpClear, (uint8_t)kit, 0, lo(clear), (uint8_t)(clear >> 7 & 0x3F)};
      if (!send(b, 7, tell)) return;
      clear = 0;
    }
    if (hold && ms - kit_ms < kKitWaitMs) return;
    hold = waits = false;
    send_morph(us, tell);
    bool off_due = us - off_us >= kGridUs, ovr_due = us - ovr_us >= kGridUs;
    if (ovr_due && credit < 0 && send_overrides(us, true, tell)) ovr_due = false, ovr_first = false;
    if (off_due && credit < 0 && send_offsets(us, true, tell)) off_due = false, ovr_first = true;
    const bool first = ovr_first;
    for (int i = 0; i < 2 && credit >= 0; ++i) {
      const bool ovr = (i == 0) == first;
      if (ovr ? ovr_due && send_overrides(us, false, tell) : off_due && send_offsets(us, false, tell)) ovr_first = !ovr;
    }
  }

  // ---- its names
  void param_label(Tid t, Text& o) const {      // P1..P8 as the track's machine calls them: "TUN"
    int tr, w;
    if (rytm_word(t, &tr, &w) && tr < 12 && w >= 9 && w <= 16 && machine[tr] < stock_machines::kCount && stock_machines::labels()[machine[tr]][w - 9][0])
      o.s(stock_machines::labels()[machine[tr]][w - 9]);
    else param_name(t, o);
  }
};

}  // namespace modsvc
