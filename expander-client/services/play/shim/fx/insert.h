// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/shim/fx/insert.h - upstream core/fx/insert.h, for the SEQ page's lock pages: the INSERTs as if off, as
// send_fx.h.
#pragma once
namespace core {
namespace ins {
constexpr int kVoices = 8;
struct KnobLabels {
  char label[4][5];
};
struct Control {
  int type[kVoices][2];
};
constexpr Control control = {};
constexpr KnobLabels kOff = {};
inline const KnobLabels& labels(int) { return kOff; }
inline int param(int, int, int) { return 0; }
}  // namespace ins
}  // namespace core
