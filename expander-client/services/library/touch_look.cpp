// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/touch_look.cpp - see touch_look.h.
#include "touch_look.h"

#include "machines.h"
#include "voices.h"

namespace touch_look {
namespace {
constexpr uint32_t kAskUs = 1000000;
constexpr int kWhole = 2;                    // every how many asks a whole answer is due
constexpr uint32_t kWake = 60000;            // a voice that has not answered by then rests
constexpr uint32_t kGone = 400000;           // ... and what it said before no longer holds
}  // namespace
Ear machine, voice;

void begin() { machine.machine = voice.machine = -1, machine.forget(), voice.forget(); }
void hear(uint16_t who, const uint8_t* d, uint32_t n) {
  if (n < 3 || d[0] != 'V') return;
  machine.hear(who, d, n), voice.hear(who, d, n);
}

void Ear::forget() {
  inst0 = -1, insts = 0, asked = whole = 0, owes = 0, asks = 0, woken = false, wide = 0;
  for (auto& c : cloud) c.forget();
  tabl.any = tabl.drawn = false, tabl.got = -1, tabl.frames = 0;
  memset(key, 0, sizeof key);
}
void Ear::follow(int m, int t, int first, bool current, uint64_t now) {
  int n = 0;
  for (int k = 0; first >= 0 && k < voices::kParts; ++k) {
    int f, c;
    if (exb_part(t, k, &f, &c) == 0 && c > 0 && f == first) n = c < kInsts ? c : kInsts;
  }
  if (m != machine || t != track || (first != inst0 || n != insts) || (asked && now - asked > 3 * kAskUs)) forget(), machine = m, track = t, inst0 = first, insts = n;
  if (inst0 < 0) return;
  for (int k = 0; k < insts && whole && now - whole >= kGone; ++k)
    if (owes >> k & 1) cloud[k].c.n = 0, memset(key[k], 0, sizeof key[k]);
  // An outline is the same whichever of a track's notes tells it: one does, that has the source
  if (machine == core::kGranMachine && !cloud[wide].any)
    if (const int k = first_cloud(); k >= 0 && k != wide) wide = k, asked = 0, asks = 0;
  // The machine was chosen and has not been played since: as in src_page.cpp step()
  if (!woken && current && owes & 1 && now - whole >= kWake && (machine == core::kWaveMachine ? !tabl.any : machine == core::kGranMachine && first_cloud() < 0))
    woken = exb_select(inst0) == 0;
  if (asked && now - asked < kAskUs) return;
  const bool all = asks++ % kWhole == 0;
  asked = now;
  if (all) whole = now;
  for (int k = 0; k < insts; ++k) {          // (what a resting one is sent waits in its queue: no more than one of them)
    const uint8_t q[3] = {'V', 'L', (uint8_t)(look::kTouch | (all ? look::kAll : 0) | (k == wide ? look::kOutline : 0))};
    if (!(owes >> k & 1) && exb_send(inst0 + k, EXB_EV_MSG, 0, 0, q, sizeof q, 0) == 0 && all) owes |= 1u << k;
  }
}
void Ear::hear(uint16_t who, const uint8_t* d, uint32_t n) {
  if (inst0 < 0 || who < inst0 || who >= inst0 + insts) return;
  const int k = who - inst0;
  owes &= ~(1u << k);
  switch (d[1]) {
    case 'K':
      if (n >= 18) memcpy(key[k], d + 2, 16);
      return;
    case 'F':                                // (the track's first voice's, where upstream has one POS a track)
      if (k || n < 12) return;
      tabl.tag = d[2], tabl.got = 0, tabl.frames_in = words::r16(d + 4), tabl.table_in = words::r16(d + 6), tabl.pos_in = words::rf(d + 8);
      if (tabl.any && (tabl.table != tabl.table_in || tabl.frames != tabl.frames_in)) tabl.drawn = false;
      tabl.frames = tabl.frames_in, tabl.table = tabl.table_in, tabl.pos = tabl.pos_in, tabl.any = true;
      return;
    case 'D':
      if (k || n < 4 || d[2] != tabl.tag || tabl.got != d[3]) return;
      for (uint32_t i = 4; i + 2 <= n && tabl.got < look::kWtTouch; i += 2) tabl.in[tabl.got++] = (int16_t)words::r16(d + i);
      if (tabl.got == look::kWtTouch) memcpy(tabl.c, tabl.in, sizeof tabl.c), tabl.drawn = true, tabl.got = -1;
      return;
    case 'S': case 'G': case 'W': case 'E': return cloud[k].msg(d, n);
    default: return;
  }
}
int Ear::first_cloud() const {
  for (int k = 0; k < insts; ++k)
    if (cloud[k].any && cloud[k].c.flags & look::kGrSource) return k;
  return -1;
}
void Ear::keys(uint8_t out[16]) const {
  memset(out, 0, 16);
  for (int k = 0; k < insts; ++k)
    for (int i = 0; i < 16; ++i) out[i] |= key[k][i];
}
}  // namespace touch_look
