// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/shim/fx/sidechain.h - of upstream core/fx/sidechain.h (sidecar-firmware ace19d7), what the INSERT and
// MASTER pages ask. Behind it is ../../chains.cpp.
#pragma once
#include <stdint.h>

namespace core {
namespace sc {
constexpr int kParams = 6;
enum Mode : uint8_t { kOff = 0, kPump, kDuck, kModes };
// 0..11 a Rytm track, 12 AINL 13 AINR 14 AINLR, 15..22 a Sidecar voice V1..V8
enum Src : uint8_t { kAinL = 12, kAinR = 13, kAinLR = 14, kV0 = 15, kSrcs = kV0 + 8 };
const char* mode_name(int mode);
const char* src_name(int src);
const char* label(int mode, int k);            // "-" unused
uint8_t def(int mode, int k);
}  // namespace sc
}  // namespace core
