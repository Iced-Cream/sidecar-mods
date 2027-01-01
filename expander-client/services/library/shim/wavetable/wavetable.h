// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/wavetable/wavetable.h - of upstream core/wavetable/wavetable.h (sidecar-firmware ace19d7) what the
// sample editor takes (../../sedit_live.cpp). An entry is a row of the WAVETABLES list, its code.
#pragma once
#include <stdint.h>

namespace core {
namespace wt {
inline bool forced(int) { return false; }
const char* entry_path(int e);                // its file, "" none
int src_entry(int vi, float p1);
bool pick(int vi, int e);                     // the voice's TBL
// For the picture over the SRC page (../../src_page.cpp): the list, and the table that the track's voice says it plays
int entries();
const char* entry_name(int e);
const char* entry_group(int e);
int entry_lib(int e);
const char* entry_note(int e, char* b, int cap);
uint32_t list_gen();
int src_entry(int vi, int v);
void preview(int vi, int e);                  // ../../bank_list.cpp
int voice_entry(int vi);
float viz_pos(int vi, int* frames);
int viz_frame(int vi, float pos, int cols, float* y);
}  // namespace wt
}  // namespace core
