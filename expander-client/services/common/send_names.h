// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/send_names.h - the names of the send FX's TYPEs: upstream core/fx/send_fx.cpp's kBuiltins (sidecar-firmware
// ace19d7).
#pragma once

namespace send_names {
constexpr int kFirstUser = 64;
inline const char* builtin(int t) {   // null: a user slot's, or none
  static const char* const k[] = {"OFF",       "CHORUS", "COMB",  "DELAY", "PINGPONG", "SPACE",   "RINGS",  "S4 RESO", "CLOUDSEED", "PLASMA",
                                  "PLATE",     "HALL",   "SHIMMER", "FLANGER", "PHASER", "STUTTER", "CRUSH", "RINGMOD", "HALO"};
  return t >= 0 && t < (int)(sizeof k / sizeof k[0]) ? k[t] : nullptr;
}
}  // namespace send_names
