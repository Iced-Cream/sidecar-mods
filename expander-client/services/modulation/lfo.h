// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/lfo.h - the 26 LFOs, two a track (T1..T12 and FX, A and B), as arithmetic only: settings and a
// clock position in, one wave value each out (port plan WP3.2b). Replaces sidecar-firmware ace19d7 core/lfo.cpp's
// tables, waves(), retrig(), shaped(), design_at(), preset() and sanitize(), expression for expression, so the phases
// and the random waves are upstream's. Not here: the clock itself (upstream counts MIDI clock bytes; the runtime's CLOCK
// service gives the position, modulation_svc.cpp), the targets' values (the runtime's exb_mod_scale), the files (records)
// and the page's names.
#pragma once
#include <stdint.h>

#include "mod/target.h"

namespace modsvc {

using core::mod::Tid;

constexpr int kLfos = 26, kSteps = 16, kDivs = 19, kFreeRates = 128;
constexpr float kWrap = 2304.0f;   // 24 ppqn ticks: every synced cycle divides it
enum Wave : uint8_t { kSine, kTri, kSawUp, kSawDown, kSquare, kSampleHold, kRandom, kDesign, kWaves };
enum Retrig : uint8_t { kFree, kOnTrig, kOnPlay, kRetrigs };
enum StepShape : uint8_t { kHold, kRamp, kSmooth, kShapes };
constexpr int kPresets = 4;        // DESIGN: RAMP TRI STEPS RND

// One LFO as it is kept (the kit's record holds these as they are, little endian: 40 bytes)
struct LfoSet {
  uint16_t t;               // the target (upstream's id, target.h), 0 off
  uint8_t wave, rate;       // rate: free 0..127, synced 0..kDivs-1
  uint8_t sync, retrig;
  int8_t depth;             // -64..63, in parameter steps
  uint8_t reserved;
  int8_t step[kSteps];      // DESIGN: -64..63
  uint8_t shape[kSteps];
};
static_assert(sizeof(LfoSet) == 40, "the record's layout");

inline float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
inline float flo(float x) { int i = (int)x; return (float)(i - (x < (float)i ? 1 : 0)); }
inline float wrap1(float x) { return x - flo(x); }
inline float modp(float x, float d) { return x - d * flo(x / d); }
inline float smooth(float f) { return f * f * (3.0f - 2.0f * f); }
inline uint32_t xorshift(uint32_t& s) { return s ^= s << 13, s ^= s >> 17, s ^= s << 5, s; }
inline float rnd(uint32_t& s) { return (float)(xorshift(s) >> 8) * (2.0f / 16777216.0f) - 1.0f; }
inline float sin2pi(float ph) {      // upstream's: error < 0.001
  float x = 2.0f * wrap1(ph) - 1.0f, a = x < 0 ? -x : x;
  float y = 4.0f * x * (1.0f - a), b = y < 0 ? -y : y;
  return -(0.225f * (y * b - y) + y);
}
inline float exp2p(float x) {        // 2^x for 0 <= x < 16, upstream's
  int n = (int)x;
  float f = x - (float)n;
  return (float)(1u << n) * (1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * 0.0096181f))));
}
inline float rate_hz(int r) { return 0.02f * exp2p(9.9657843f * (float)r / 127.0f); }   // 0.02 Hz x 1000^(r / 127)
inline int div_ticks(int d) {
  static const uint16_t k[kDivs] = {3, 4, 6, 8, 9, 12, 16, 18, 24, 32, 36, 48, 64, 72, 96, 144, 192, 384, 768};
  return k[d < 0 ? 0 : d >= kDivs ? kDivs - 1 : d];
}

inline float design_at(const LfoSet& s, float ph) {
  float x = clampf(ph, 0.0f, 0.99999f) * kSteps;
  int k = (int)x;
  float f = x - (float)k, a = s.step[k] / 64.0f, b = s.step[(k + 1) % kSteps] / 64.0f;
  return s.shape[k] == kRamp ? a + (b - a) * f : s.shape[k] == kSmooth ? a + (b - a) * f * f * (3.0f - 2.0f * f) : a;
}

struct Lfos {
  LfoSet set[kLfos];
  struct Run {
    float ph, anchor, a, b, w;
    uint32_t rng;
    bool retrig, fresh;
  } run[kLfos];

  static void preset(LfoSet* s, int which, uint32_t seed) {
    seed |= 1;
    for (int k = 0; k < kSteps; ++k) {
      int v, sh;
      switch (which) {
        case 0: v = -64 + k * 127 / (kSteps - 1), sh = kRamp; break;
        case 1: v = k < 8 ? -64 + k * 16 : 64 - (k - 8) * 16, sh = kRamp; break;
        case 2: v = -48 + (k & 3) * 32, sh = kHold; break;
        default: v = (int)(rnd(seed) * 63.0f), sh = kSmooth; break;
      }
      s->step[k] = (int8_t)(v < -64 ? -64 : v > 63 ? 63 : v), s->shape[k] = (uint8_t)sh;
    }
  }
  static void defaults(LfoSet* s) {
    *s = LfoSet{};
    s->rate = 64, s->depth = 32;     // ~0.6 Hz
    preset(s, 1, 0);
  }
  // An LFO moves the Sidecar's own sound only: never the Rytm's parameters, its scene and macros, nor a sequencer's,
  // arpeggiator's or the looper's setting (upstream's target list, lfo.h kTVoice..kTIsnd)
  static int params(core::mod::Kind k) {          // how many of a target's parameters, 0 no target of an LFO's
    static const uint8_t par[core::mod::kOut + 1] = {0, 16, 4, 2, 12, 3, 11, 3};
    return k <= core::mod::kOut ? par[k] : 0;
  }
  static bool target_ok(Tid t) {
    using namespace core::mod;
    static const uint8_t idx[kOut + 1] = {0, 8, 2, 12, 13, 8, 1, 8};
    const Kind k = kind_of(t);
    return !t || (k >= kV && k <= kOut && index_of(t) < idx[k] && param_of(t) < params(k));
  }
  static void sanitize(LfoSet* s) {
    if (!target_ok(s->t)) s->t = 0;
    if (s->wave >= kWaves) s->wave = kSine;
    s->sync = s->sync ? 1 : 0;
    if (s->sync && s->rate >= kDivs) s->rate = kDivs - 1;
    if (s->rate >= kFreeRates) s->rate = kFreeRates - 1;
    if (s->retrig >= kRetrigs) s->retrig = kFree;
    if (s->depth < -64) s->depth = -64;
    if (s->depth > 63) s->depth = 63;
    s->reserved = 0;
    for (int k = 0; k < kSteps; ++k) {
      if (s->step[k] < -64) s->step[k] = -64;
      if (s->step[k] > 63) s->step[k] = 63;
      if (s->shape[k] >= kShapes) s->shape[k] = kHold;
    }
  }

  void restart() {                   // a kit's settings came in: every LFO from its start, the random ones from their seeds
    for (int i = 0; i < kLfos; ++i) run[i] = Run{0, 0, 0, 0, 0, 0x9E3779B9u * (uint32_t)(i + 1), false, true};
  }
  void clear() {
    for (LfoSet& s : set) defaults(&s);
    restart();
  }
  void retrig(int i, float tp) {
    if (set[i].sync) run[i].anchor = tp;
    else run[i].ph = 0;
    run[i].fresh = true;
  }
  bool put(int i, LfoSet n, float tp) {   // false: a target an LFO may not have
    if (i < 0 || i >= kLfos || !target_ok(n.t)) return false;
    sanitize(&n);
    const bool turned = set[i].sync != n.sync;
    set[i] = n;
    if (turned) retrig(i, tp);
    return true;
  }
  void played() {                    // the box's Start
    for (int i = 0; i < kLfos; ++i)
      if (set[i].retrig == kOnPlay) run[i].retrig = true;
  }
  // A trig, heard by the LFOs set to TRIG at the next tick: a voice's (0..7) by its own and the send FX's, one of the
  // Rytm's own (voice -1) by the send FX's
  void trigged(int voice) {
    using namespace core::mod;
    for (int i = 0; i < kLfos; ++i)
      if (set[i].retrig == kOnTrig &&
          (kind_of(set[i].t) == kFx || (kind_of(set[i].t) == kV && index_of(set[i].t) == voice)))
        run[i].retrig = true;
  }

  static float shaped(const LfoSet& s, float ph, Run& r, bool cycle) {
    switch (s.wave) {
      case kSine: return sin2pi(ph);
      case kTri: return ph < 0.25f ? 4 * ph : ph < 0.75f ? 2 - 4 * ph : 4 * ph - 4;
      case kSawUp: return 2 * ph - 1;
      case kSawDown: return 1 - 2 * ph;
      case kSquare: return ph < 0.5f ? 1.0f : -1.0f;
      case kSampleHold:
        if (cycle) r.a = rnd(r.rng);
        return r.a;
      case kRandom:
        if (cycle) r.a = r.b, r.b = rnd(r.rng);
        return r.a + (r.b - r.a) * smooth(ph);
      default: return design_at(s, ph);
    }
  }
  // One tick: `tp` the clock position now in 24 ppqn ticks (0..kWrap), `dt` seconds since the last one
  void tick(float tp, float dt) {
    for (int i = 0; i < kLfos; ++i) {
      const LfoSet& s = set[i];
      Run& r = run[i];
      if (r.retrig) r.retrig = false, retrig(i, tp);
      float ph;
      if (s.sync) {
        float d = (float)div_ticks(s.rate), x = s.retrig == kFree ? tp : tp - r.anchor;
        if (x < 0) x += kWrap;
        ph = modp(x, d) / d;
      } else {
        ph = wrap1(r.ph + rate_hz(s.rate) * dt);
      }
      const bool cycle = r.fresh || ph < r.ph;
      r.fresh = false, r.ph = ph;
      r.w = shaped(s, ph, r, cycle);
    }
  }
};

}  // namespace modsvc
