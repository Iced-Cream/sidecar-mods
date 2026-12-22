// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/shim/fx/send_fx.h - upstream core/fx/send_fx.h, for the SEQ page's lock pages: Play does not know what the
// send FX are set to (they are services of their own), so their knobs show as those of a slot that is off.
#pragma once
namespace core {
namespace fx {
constexpr int kSlots = 2;
struct KnobLabels {
  const char* label[4];
};
struct Control {
  int knob[kSlots][8];
};
constexpr Control control = {};
inline const KnobLabels* labels(int) { return nullptr; }
}  // namespace fx
}  // namespace core
