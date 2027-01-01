// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/granular/granular.h - of upstream core/granular/granular.h (sidecar-firmware ace19d7) what the picture
// over the SRC page takes (../../src_page.cpp): the SAMPLES list as SRC picks from it, and the grains the track's voices say they play.
#pragma once
#include <stdint.h>

namespace core {
namespace gr {
constexpr int kMaxGrains = 64;
struct Viz {
  int entry;
  bool live, frozen;
  float head, anim;
  int n;
  float pos[kMaxGrains], amp[kMaxGrains];
  uint8_t rev[kMaxGrains];
};
bool viz(int vi, Viz* o);
int viz_wave(int vi, int cols, float* mn, float* mx);
int entries();
const char* entry_name(int e);
const char* entry_group(int e);
int entry_lib(int e);
const char* entry_note(int e, char* b, int cap);
uint32_t list_gen();
int src_entry(int vi, int v);
inline void preview(int, int) {}              // (the port's GRANULAR plays no entry as the list rests on it)
}  // namespace gr
}  // namespace core
