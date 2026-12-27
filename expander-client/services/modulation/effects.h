// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/effects.h - where the effects' targets are: the parameters of the insert, send FX and master services
// (../fx/chain.h, ../sendfx, ../master) that FX1..FX2, I1..I8, B1..B3, M1..M2 and MFX name. Replaces sidecar-firmware
// ace19d7 core/mod/kinds.cpp's put() and knob_now() for kFx, kIns and kMfx: there a target is a field of the engine's own
// controls, here an instance of a request (../common/requests.h) and a number of its table. The sends too: S1..S12 are the
// levels of expander-core's BOX RETURN, another mod's, which it opens to all (exb_open; decided 2026-12-27), and X1..X8 the
// voices' levels into the buses, in their tracks' TRACK OUT.
//
// These services count in whole steps, 0..127, where a machine's knob has 128 to a step; a user slot's plugin has a
// machine's. tests/modulation/check.py holds every number here against the services' own tables.
#pragma once
#include "../common/requests.h"
#include "mod/target.h"

namespace modsvc {

struct Effects {                                // the instances, -1 none
  int fx[2], plugin[2], insert[req::kTracks], bus3, master, out[req::kTracks], ret;   // out: TRACK OUT, ret: BOX RETURN
};

// The bus chains' HPF and LPF: on the box these are one pair of knobs, BASE and WIDTH, and the send FX's service takes what
// moves the filters themselves as two parameters of their own, 127 nothing
constexpr int kFxSlotsAt = 10, kFxScAt = 24, kFxLowAt = 8, kFxMovedEqAt = 31, kFxBase = 6, kFxWidth = 7, kEqStill = 127;

constexpr int kOutBus = 5;                      // TRACK OUT's BUS 1
constexpr int kRetSend = 2, kRetVersion = 3;    // BOX RETURN's FX1 T1, then FX2 T1, FX1 T2 ..; a level a track since version 3

inline int chain_at(int p) {                    // chain.h's order, from a chain's first parameter
  return p < 8 ? (p >> 2) * 6 + 1 + (p & 3) : p < 12 ? 12 + p - 8 : 18 + p - 12;
}
inline bool moved_eq(core::mod::Tid t) {        // B1 and B2's E1 E2
  using namespace core::mod;
  const int i = index_of(t), p = param_of(t);
  return kind_of(t) == kIns && (i == 8 || i == 9) && (p == 8 || p == 9);
}
// f(instance, parameter, by) for each parameter `t` is now; a step of the target is 1 << by of the parameter's
template <class V, class F>
inline void places(const Effects& e, const V& voice_of, core::mod::Tid t, F f) {
  using namespace core::mod;
  const int i = index_of(t), p = param_of(t);
  auto at = [&](int inst, int q, int by = 0) {
    if (inst >= 0) f(inst, q, by);
  };
  if (kind_of(t) == kFx) {
    at(e.fx[i], 2 + p), at(e.plugin[i], p, 7);
  } else if (kind_of(t) == kSnd) {
    at(e.ret, kRetSend + 2 * i + p);
  } else if (kind_of(t) == kIsnd) {
    for (int k = 0; k < req::kTracks; ++k)
      if (voice_of[k] == i) at(e.out[k], kOutBus + p);
  } else if (kind_of(t) == kIns && i < 8) {     // a voice's: its tracks'
    for (int k = 0; k < req::kTracks; ++k)
      if (voice_of[k] == i) at(e.insert[k], chain_at(p));
  } else if (kind_of(t) == kIns && i < 10) {    // the return of a send FX, which is in its service
    at(e.fx[i - 8], p < 8 ? kFxSlotsAt + chain_at(p) : p < 10 ? kFxMovedEqAt + p - 8 : p < 12 ? kFxLowAt + p - 10 : kFxScAt + p - 12);
  } else if (kind_of(t) == kIns && i == 10) {
    at(e.bus3, chain_at(p));
  } else if (kind_of(t) == kIns) {              // the master's: seven a slot, an EQ for M2 alone, a sidechain each
    const int c = i - 11;
    if (p < 8) at(e.master, 7 * (2 * c + (p >> 2)) + 1 + (p & 3));
    else if (p >= 12) at(e.master, (c ? 43 : 34) + p - 12);
    else if (c) at(e.master, 28 + p - 8);
  } else if (kind_of(t) == kMfx) {              // LEV, the master's slots' MIX, the buses'
    if (p == 0) at(e.master, 52);
    else if (p < 5) at(e.master, 7 * (p - 1) + 5);
    else if (p < 9) at(e.fx[(p - 5) >> 1], kFxSlotsAt + 6 * ((p - 5) & 1) + 5);
    else at(e.bus3, 6 * ((p - 5) & 1) + 5);
  }
}
inline bool is_effect(core::mod::Kind k) {
  using namespace core::mod;
  return k == kFx || k == kSnd || k == kIns || k == kIsnd || k == kMfx;
}

}  // namespace modsvc
