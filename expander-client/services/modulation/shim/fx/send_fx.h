// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/shim/fx/send_fx.h - of upstream core/fx/send_fx.h (sidecar-firmware ace19d7), what the INSERT page asks of
// the two send FX: their TYPE and ROUTE, which are kit values of the Rytm (box/sendfx.c tells them).
#pragma once
#include <stdint.h>

namespace core {
namespace fx {
constexpr int kOff = 0;
enum Route : uint8_t { kRouteSlot = 0, kRouteFx = 1, kRouteMain = 2 };
struct Control {
  uint8_t knob[2][2];                          // TYPE, ROUTE (from 64: POST)
  static constexpr uint8_t route = kRouteSlot;
};
extern Control control;
}  // namespace fx
}  // namespace core
