// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/touch_zones.h - a MULTISAMPLE's key zones for the touchscreen: the machine view and VOICE show the same.
#pragma once
#include "instruments.h"

namespace touch {
// Row c of INSTRUMENTS into a view's ms_* fields: each key range once, its velocity layers counted. A part of it a call, from
// `at` (0 the first time); true: that is all of them
template <class V>
bool zones(const inst::Instruments& ins, V* o, int c, int* at) {
  constexpr int kBite = 64;
  constexpr int kMost = (int)sizeof o->ms_lo;
  if (!*at) o->ms_nz = 0;
  const int s = c > 0 ? ins.set_of(c) : -1;
  o->ms_ready = s >= 0 && ins.set[s].st == inst::Set::kReady;
  if (!o->ms_ready) return o->ms_nz = 0, true;
  const inst::Set& q = ins.set[s];
  for (const int to = *at + kBite; *at < q.nregions && *at < to; ++*at) {
    const uint8_t lo = q.region[*at][2], hi = q.region[*at][3], root = q.region[*at][4];   // (instruments.cpp encode())
    if (lo > hi || hi > 127) continue;
    int z = 0;
    while (z < o->ms_nz && !(o->ms_lo[z] == lo && o->ms_hi[z] == hi)) ++z;
    if (z == o->ms_nz) {
      if (z >= kMost) continue;
      o->ms_lo[z] = lo, o->ms_hi[z] = hi, o->ms_root[z] = root > 127 ? lo : root, o->ms_vel[z] = 0, ++o->ms_nz;
    }
    if (o->ms_vel[z] < 255) ++o->ms_vel[z];
  }
  return *at >= q.nregions;
}
}  // namespace touch
