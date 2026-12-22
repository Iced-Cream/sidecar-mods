// SPDX-License-Identifier: GPL-3.0-or-later
// fx/sidechain.h for the effect services: what upstream's fx/insert.h takes from core/fx/sidechain.h (sidecar-firmware
// ace19d7), which this file replaces (first on the include path; insert.h itself is upstream's, unchanged). The modes, the
// sources' ids and the key band's scales are upstream's to the value.
//
// Upstream keeps one key bus for the whole core: a ring per possible source, written by whoever has it, and a trig counter
// per track and voice. Here a chain has one key input port, routed by the box from the source it wants, and its trigs come
// as TRIG events; so the "bus" is the running instance's own (fx/host.h): the port's samples for these frames and a count.
#pragma once
#include <math.h>
#include <stdint.h>

#include "host.h"

namespace core {
namespace sc {

constexpr int kParams = 6;
enum Mode : uint8_t { kOff = 0, kPump, kDuck, kModes };
// SRC 0..11 a Rytm track, 12 AINL 13 AINR 14 AINLR (no trigs: a level onset starts PUMP), 15..22 V1..V8. The box routes the
// source into the key port (AINLR: both sides at half gain; a stereo voice too), so here SRC says only whether trigs come
enum Src : uint8_t { kAinL = 12, kAinR = 13, kAinLR = 14, kV0 = 15, kSrcs = kV0 + 8 };
constexpr int kStale = 1024;
constexpr int key_of(int src) { return src >= 0 && src < kSrcs ? 0 : -1; }
constexpr int trig_of(int src) { return src < 0 || src >= kSrcs || (src >= kAinL && src <= kAinLR) ? -1 : 0; }

struct Bus {
  uint32_t trig[1];
};
inline Bus& bus() { return *reinterpret_cast<Bus*>(&fxs::cur()->trigs); }

// The m frames of the key that belong to this chunk; `late`: the frames of the call after it. As upstream's reader the first
// look at a source reads silence (it only takes the ring's place), the port is there from then on. key 1 is AINLR's other
// side: already in the port
inline bool read(int key, float* out, int m, uint32_t* last_w, uint32_t* since, int late = 0) {
  const fxs::Host* h = fxs::cur();
  if (*last_w == ~0u || key != 0 || !h->key_end) {
    *last_w = 0, *since = (uint32_t)kStale;
    for (int i = 0; i < m; ++i) out[i] = 0.0f;
    return false;
  }
  const float* k = h->key_end - late - m;
  for (int i = 0; i < m; ++i) out[i] = k[i];
  return true;
}

constexpr float kKbasOct = 9.93709f;   // log2(19600 / 20)
inline float kbas_hz(int v) { return v <= 0 ? 0.0f : 20.0f * exp2f(kKbasOct * (float)((v > 127 ? 127 : v) - 1) / 126.0f); }
inline float kwid_oct(int v) { return v <= 0 ? 0.0f : 0.5f + 9.4f * (float)((v > 127 ? 127 : v) - 1) / 126.0f; }

}  // namespace sc
}  // namespace core
