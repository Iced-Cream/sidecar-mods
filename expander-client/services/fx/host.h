// SPDX-License-Identifier: GPL-3.0-or-later
// services/fx/host.h - the running effect instance, for upstream code that finds its surroundings through globals (the key
// bus of core/fx/sidechain.h, core/fx/amp.h's slots, core/fx/master.cpp's send TYPE slots, core/fx/send_fx.h's bus hook).
// process() sets cur() to its instance, a pointer per render core (exb_core), so instances share nothing.
#pragma once
#include <new>

#include "svc.h"

namespace fxs {

struct Amp;
struct Sends;
struct Host {
  const float* key_end = nullptr;   // the key's samples: one past the last frame of the call under way; null: no key
  uint32_t trigs = 0;               // the key's trigs so far
  Amp* amp = nullptr;               // AMP's captures (amp_svc.h); null: AMP plays dry
  const uint8_t* pair = nullptr;    // by slot: AMP there is an L/R pair; null: none is
  Sends* sends = nullptr;           // the send TYPEs as inserts (sends.h); null: they play dry
  void* self = nullptr;             // the instance, for `bus`
  void (*bus)(Host*, float (*y)[2], int n) = nullptr;   // the send FX's return chain
  const float* user[2] = {nullptr, nullptr};            // the send FX's user slot: its plugin's return, at the call under way's first frame
};
extern Host* g_cur[EXB_CORES];
extern Host g_none;                 // outside process(): nothing there
inline Host* cur() {
  int c = exb_core();
  return c >= 0 && c < EXB_CORES && g_cur[c] ? g_cur[c] : &g_none;
}
inline void enter(Host* h) {
  int c = exb_core();
  if (c >= 0 && c < EXB_CORES) g_cur[c] = h;
}

}  // namespace fxs
