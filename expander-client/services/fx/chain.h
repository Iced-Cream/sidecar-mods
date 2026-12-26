// SPDX-License-Identifier: GPL-3.0-or-later
// services/fx/chain.h - upstream's insert chain (core/fx/insert.h, sidecar-firmware ace19d7, unchanged) as the effect
// services hold it: one or two chains of ins::Engine, each two insert slots, the SIDECHAIN stage and the POST EQ, with
// their own Control, DELAY lines and key. Replaces the control side of core/fx/insert.cpp: the values arrive as parameters.
//
// A chain's parameters, 0..127 each and as upstream's knobs, from a chain's first one:
//   0 A TYPE  1..4 A P1..P4  5 A MIX   6 B TYPE  7..10 B P1..P4  11 B MIX   (MIX: the send TYPEs only)
//   12 HPF  13 LPF  14 LOW  15 HIGH                                         (0 0 64 64: no POST EQ)
//   16 SC MODE (0 OFF 1 PUMP 2 DUCK)  17 SC SRC  18..23 S1..S6  24 SC MON
// They play as given: an LFO's offset or a lock is the sender's, and so are a TYPE's default knobs.
#pragma once
#include "fx/insert.h"
#include "host.h"

#ifdef SVC_AMP
#include "amp_svc.h"
#endif
#ifdef SVC_SENDS
#include "sends.h"
#endif

namespace fxs {

namespace ins = core::ins;

constexpr int kSlotParams = 6, kEqAt = 2 * kSlotParams, kScAt = kEqAt + ins::kEqParams, kChainParams = kScAt + 9;
constexpr uint8_t kMixDef = 40;        // core/fx/master.h

inline uint8_t knob(uint32_t v) { return (uint8_t)(v > 127 ? 127 : v); }
// what this build's slots take; another TYPE is OFF: the slot passes dry, as upstream's refused AMP
inline uint8_t type_of(uint32_t t) {
#ifndef SVC_AMP
  if (t == ins::kAmp) return ins::kOff;
#endif
#ifdef SVC_SENDS
  return t < ins::kAllTypes ? (uint8_t)t : (uint8_t)ins::kOff;
#else
  return t < ins::kTypes ? (uint8_t)t : (uint8_t)ins::kOff;
#endif
}

template <int kC>
struct Chains {
  static constexpr int kSlots = 2 * kC;
  ins::Engine e;
  ins::Control k;                      // chains 0..kC-1 of it
  uint8_t mix[kSlots], pair[kSlots];
  Host h;
  float lines[4 * kC][ins::kLine];     // DELAY's, by chain, slot and channel, as Engine::Place hands them out
#ifdef SVC_AMP
  Amp amp;
  AmpInst pool[SVC_AMP + 1];           // SVC_AMP may play
#endif
#ifdef SVC_SENDS
  Sends sends;
#endif

  bool init() {                        // make(): false: the declared memory is too small
    new (&e) ins::Engine(48000.0f);
    e.Place(lines);                    // (chains past kC never run)
    memset((void*)&k, 0, sizeof k);
    for (int c = 0; c < kC; ++c)
      for (int s = 0; s < 2; ++s)
        for (int j = 0; j < ins::kParams; ++j) k.play[c][s][j] = 64;
    for (int i = 0; i < kSlots; ++i) mix[i] = kMixDef, pair[i] = 0;
    h.pair = pair;
#ifdef SVC_AMP
    amp.init(pool, SVC_AMP + 1, SVC_AMP);
    h.amp = &amp;
#endif
#ifdef SVC_SENDS
    if (!sends.init(&e, &k, mix, kSlots)) return false;
    h.sends = &sends;
#endif
    return true;
  }
  void reset() {                       // the box's stream came back: no tail of before it. The values stay
    new (&e) ins::Engine(48000.0f);
    memset(lines, 0, sizeof lines);
    e.Place(lines);
  }
  void slot(int c, int s, int j, uint32_t v) {
    if (j == 0) k.type[c][s] = type_of(v);
    else if (j <= ins::kParams) k.play[c][s][j - 1] = knob(v);
    else mix[2 * c + s] = knob(v);
  }
  void eq(int c, int j, uint32_t v) { k.peq[c][j] = (int8_t)ins::eq_store(j, knob(v)); }
  void sc(int c, int j, uint32_t v) {
    if (j == 0) k.scmode[c] = v < core::sc::kModes ? (uint8_t)v : 0;
    else if (j == 1) k.scsrc[c] = knob(v);
    else if (j < 8) k.scp[c][j - 2] = knob(v);
    else k.scmon[c] = v != 0;
  }
  void set(int c, int j, uint32_t v) { // parameter j of chain c, numbered as above
    if (j < kEqAt) slot(c, j / kSlotParams, j % kSlotParams, v);
    else if (j < kScAt) eq(c, j - kEqAt, v);
    else sc(c, j - kScAt, v);
  }
  // Before and after a block's audio
  void begin() {
#ifdef SVC_AMP
    amp.begin();
#endif
  }
  bool end(int frames) {               // true: work goes on whatever the sound does
#ifdef SVC_AMP
    amp.step(frames);
    return amp.busy();
#else
    return false;
#endif
  }
  void msg(const uint8_t* d, int n) {
#ifdef SVC_AMP
    amp.msg(d, n, pair);
#else                                  // a capture for a build without AMP: it is told so (amp_svc.h)
    if (n < 2 || d[0] != 3) return;
    const uint8_t no[3] = {3, d[1], 3};
    exb_send(EXB_CONTROL_OF(req::kModulation), EXB_EV_MSG, 0, 0, no, sizeof no, 0);
#endif
  }
  // stress(): every stage at its dearest. The slots' TYPE is the caller's (stress.py says which costs most)
  void stress_chain(int c, int a, int b) {
    const uint8_t t[2] = {(uint8_t)a, (uint8_t)b};
    for (int s = 0; s < 2; ++s) {
      k.type[c][s] = t[s];
      for (int j = 0; j < ins::kParams; ++j) k.play[c][s][j] = 100;
    }
    for (int j = 0; j < ins::kEqParams; ++j) k.peq[c][j] = (int8_t)ins::eq_store(j, 40);
    k.scmode[c] = core::sc::kDuck, k.scsrc[c] = core::sc::kAinL;
    for (int j = 0; j < core::sc::kParams; ++j) k.scp[c][j] = 60;
    k.scmon[c] = 0;
#ifdef SVC_AMP
    if (a == ins::kAmp) amp.ready_all(1);
#endif
  }
};

// process()'s answer: 0 once nothing has gone in and nothing come out for longer than any tail pauses (SPACE's tape: 2.7 s)
struct Quiet {
  uint32_t frames = 0;
  static constexpr uint32_t kLong = 3 * 48000;
  static bool silent(const float* x, uint32_t n) {
    for (uint32_t i = 0; i < n; ++i)
      if (!(x[i] < 1e-7f && x[i] > -1e-7f)) return false;
    return true;
  }
  int live(bool sounds, uint32_t n) {
    frames = sounds ? 0 : frames < kLong ? frames + n : frames;
    return frames < kLong;
  }
};

// The block cut at its TRIG events (the key's trigs land on their own frame): f(offset, frames) for each piece, trig(note) at
// each event. The other events are taken before the block, as upstream reads its controls a block at a time
template <class T, class F>
inline void pieces(const exb_block* b, T trig, F f) {
  uint32_t at = 0;
  for (uint32_t i = 0; i < b->n_events; ++i) {
    const exb_event& e = b->events[i];
    if (e.type != EXB_EV_TRIG) continue;
    const uint32_t t = e.frame < b->frames ? e.frame : b->frames;
    if (t > at) f(at, t - at), at = t;
    trig(e.a);
  }
  if (at < b->frames) f(at, b->frames - at);
}

}  // namespace fxs

// A chain's entries of a service's parameter table
#define FX_P(n, d, m) {.name = n, .def = d, .mod = m, .lo = 0, .hi = 127}
#define FX_STEP(n, d, last) {.name = n, .def = d, .mod = EXB_MOD_STEP, .steps = (last) + 1, .lo = 0, .hi = last}
#define FX_SLOT(p) FX_STEP(p " TYPE", 0, 16), FX_P(p " P1", 64, EXB_MOD_CONT), FX_P(p " P2", 64, EXB_MOD_CONT), \
                   FX_P(p " P3", 64, EXB_MOD_CONT), FX_P(p " P4", 64, EXB_MOD_CONT), FX_P(p " MIX", 40, EXB_MOD_CONT)
#define FX_EQ(p) FX_P(p "HPF", 0, EXB_MOD_CONT), FX_P(p "LPF", 0, EXB_MOD_CONT), FX_P(p "LOW", 64, EXB_MOD_CONT), \
                 FX_P(p "HIGH", 64, EXB_MOD_CONT)
#define FX_SC(p) FX_STEP(p " MODE", 0, 2), FX_STEP(p " SRC", 0, 22), FX_P(p " S1", 64, EXB_MOD_CONT), \
                 FX_P(p " S2", 64, EXB_MOD_CONT), FX_P(p " S3", 64, EXB_MOD_CONT), FX_P(p " S4", 64, EXB_MOD_CONT), \
                 FX_P(p " S5", 64, EXB_MOD_CONT), FX_P(p " S6", 64, EXB_MOD_CONT), FX_STEP(p " MON", 0, 1)
