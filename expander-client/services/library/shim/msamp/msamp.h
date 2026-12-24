// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/msamp/msamp.h - of upstream core/msamp/msamp.h (sidecar-firmware ace19d7), what the AUTO page asks:
// the row the auto sampler's instrument has, and a note of it on a MULTISAMPLE track. ../../samp_page.cpp has them.
#pragma once
#include <stdint.h>

namespace core {
namespace msamp {
constexpr int kList = 1024;
constexpr uint64_t kAutoRam = ~0ull;         // instruments up to this size are whole in memory: here all are, nothing streams yet
const char* list_path(int k);                // "" for every row but the auto sampler's last instrument's
void report(int vi, int note, int vel, const float* p);   // the voice plays p[0]'s row; p otherwise as MULTISAMPLE begins
void note_off(int vi);
}  // namespace msamp
}  // namespace core
