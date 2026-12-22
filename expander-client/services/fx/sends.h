// SPDX-License-Identifier: GPL-3.0-or-later
// services/fx/sends.h - the send FX's TYPEs as inserts (TYPE 11 CHORUS .. 16 HALO on a slot): replaces core/fx/master.cpp's
// send_run and its bookings (sidecar-firmware ace19d7). The effects are upstream's fx::SendFx, unchanged; each slot plays
// the (L + R) / 2 of its input, and its MIX crossfades to the return. Upstream books at most four of these for the whole
// core; here a service has one for each of its slots and the runtime's admission is the limit.
#pragma once
#include "fx/insert.h"
#include "fx/send_fx.h"

namespace fxs {

struct Sends {
  static constexpr int kUnits = 2;     // SendFx objects at most: two slots each
  core::fx::SendFx* u[kUnits];
  core::fx::Control ctl[kUnits];       // their knobs, kill and clock
  const core::ins::Engine* e;
  const core::ins::Control* k;
  const uint8_t* mix;                  // the slots' MIX, 0..127
  float g[2 * kUnits];                 // the MIX as it plays
  bool set[2 * kUnits], run[2 * kUnits];
  uint8_t kill;
  uint32_t clock;

  bool init(const core::ins::Engine* e, const core::ins::Control* k, const uint8_t* mix, int slots);   // make() only
  void insert(int c, int s, const float* p, const float* x, const float* r, float* y0, float* y1, int m);
};

}  // namespace fxs
