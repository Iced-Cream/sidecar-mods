// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/wavetable/wavetable.h - of upstream core/wavetable/wavetable.h (sidecar-firmware ace19d7) what the
// sample editor takes (../../sedit_live.cpp). An entry is a row of the WAVETABLES list, its code.
#pragma once

namespace core {
namespace wt {
inline bool forced(int) { return false; }
const char* entry_path(int e);                // its file, "" none
int src_entry(int vi, float p1);
bool pick(int vi, int e);                     // the voice's TBL
}  // namespace wt
}  // namespace core
