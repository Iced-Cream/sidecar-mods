// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/shim/voice_name.h - upstream's core/voice_name.h (sidecar-firmware ace19d7) for the one box there is: a
// voice by the tracks that play it.
#pragma once
namespace core {
inline const char* voice_name(int v) {
  static const char* const k[8] = {"BD", "BT", "SD", "LT", "CH/OH", "MT/HT", "CY/CB", "RS/CP"};
  return k[v & 7];
}
}  // namespace core
