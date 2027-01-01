// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/msamp/msamp.h - of upstream core/msamp/msamp.h (sidecar-firmware ace19d7), what the AUTO page asks:
// the row the auto sampler's instrument has, and a note of it on a MULTISAMPLE track. ../../samp_page.cpp has them.
#pragma once
#include <stdint.h>

namespace core {
namespace msamp {
constexpr int kList = 1024;
constexpr uint64_t kAutoRam = 8u << 20;      // instruments up to this size are whole in memory (../../instruments.cpp too)
const char* list_path(int k);                // "" for every row but the auto sampler's last instrument's
void report(int vi, int note, int vel, const float* p);   // the voice plays p[0]'s row; p otherwise as MULTISAMPLE begins
void note_off(int vi);
// The list as the picture over the SRC page shows it (../../src_page.cpp): an entry is a row's code
int entries();
const char* entry_name(int e);
const char* entry_group(int e);
int entry_lib(int e);
const char* entry_note(int e, char* b, int cap);
uint32_t list_gen();
int src_entry(int vi, int v);
}  // namespace msamp
}  // namespace core
