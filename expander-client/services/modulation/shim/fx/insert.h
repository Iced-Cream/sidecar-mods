// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/shim/fx/insert.h - of upstream core/fx/insert.h (sidecar-firmware ace19d7), what the INSERT and MASTER
// pages ask: the settings, their names and their texts, without the DSP, which is in services of its own (../../../insert,
// ../../../sendfx, ../../../master). Behind it is ../../chains.cpp.
#pragma once
#include <stdint.h>

#include "fx/sidechain.h"

namespace core {
namespace ins {

constexpr int kVoices = 8, kSlots = 2, kParams = 4, kBuses = 3, kMasters = 2, kEqParams = 4;
constexpr int kChains = kVoices + kBuses + kMasters, kBus0 = kVoices, kM0 = kBus0 + kBuses;
enum Type : uint8_t { kOff = 0, kFilter, kCrush, kDrive, kEq, kComp, kDelay, kTrem, kRing, kAmp, kSat, kTypes,
                      kMChorus = kTypes, kMComb, kMSpace, kMRings, kMCloud, kMHalo, kAllTypes };
constexpr uint8_t kEqFlat(int k) { return k >= 2 ? (uint8_t)64 : (uint8_t)0; }

struct Control {
  uint8_t type[kChains][kSlots];
  uint8_t route3;                              // bus 3: 0 PRE, 1 POST
};
extern Control control;

struct Labels {
  const char* name;
  const char* label[kParams];
  uint8_t def[kParams];
};
const Labels& labels(int type);
const Labels& eq_labels();
const char* type_name(int type);
const char* chain_name(int c);
void slot_value_text(int c, int s, int k, int v, char* b, int cap);
void eq_value_text(int k, int v, char* b, int cap);
void sc_value_text(int mode, int k, int v, char* b, int cap);

void set_type(int c, int s, int type);         // with the type's defaults; what the slot cannot take changes nothing
void set_param(int c, int s, int k, int v);
int param(int c, int s, int k);
void set_eq(int c, int k, int v);
int eq_param(int c, int k);
bool eq_on(int c);
void set_route3(int post);
void set_sc_mode(int c, int mode);             // with the mode's defaults
void set_sc_src(int c, int src);
void set_sc_param(int c, int k, int v);
int sc_mode(int c);
int sc_src(int c);
int sc_param(int c, int k);
inline bool sc_on(int c) { return sc_mode(c) != sc::kOff; }
void set_sc_mon(int c, bool on);
bool sc_mon(int c);
void sc_mon_off_all();
bool sc_status(int c, char* why, int cap);
bool any_on();

// The voices' levels into the buses: no service has them yet (../../ins_page.cpp shows none)
inline int send_knob(int, int) { return 0; }
inline void set_send(int, int, int) {}

}  // namespace ins
}  // namespace core
