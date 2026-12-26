// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/shim/fx/master.h - of upstream core/fx/master.h (sidecar-firmware ace19d7), what the INSERT and MASTER
// pages ask. Behind it is ../../chains.cpp.
#pragma once
#include "fx/insert.h"

namespace core {
namespace master {

constexpr int kSlots = ins::kMasters * ins::kSlots, kBusSlots = ins::kBuses * ins::kSlots, kAllSlots = kSlots + kBusSlots;
constexpr int kFxSlots = 4;                    // send TYPEs at once, the master's and the buses' together
constexpr int kEqChain = ins::kM0 + ins::kMasters - 1;
constexpr int chain(int i) { return ins::kM0 + i / ins::kSlots; }
constexpr int slot(int i) { return i % ins::kSlots; }
constexpr int slot_index(int c, int s) {       // 0..3 the master's, 4..9 the buses', -1 a voice's
  return c >= ins::kM0 ? (c - ins::kM0) * ins::kSlots + s : c >= ins::kBus0 ? kSlots + (c - ins::kBus0) * ins::kSlots + s : -1;
}
enum Src : uint8_t { kRet = 0, kMix = 1 };
constexpr uint8_t kLevUnity = 100, kMixDef = 40, kTrimDef = 6, kTrimMax = 24;
constexpr int kStems = 8;

struct Control {
  uint8_t byp, src, lev, trim;
  uint8_t mix[kAllSlots];
  uint8_t off_main, known;                     // of the Rytm's report 50: the stems off its main bus, a bit each
};
extern Control control;

bool on();
constexpr bool send_type(int t) { return t >= ins::kTypes && t < ins::kAllTypes; }
int next_type(int i, int t, int d);
bool room(int i);
void set_byp(int on);
void set_src(int src);
void set_lev(int v);
void set_trim(int down);                       // dB down, 0..kTrimMax
void set_mix(int i, int v);
void set_pair(int i, int on);
bool pair(int i);
int stems_on_main();

}  // namespace master
}  // namespace core
