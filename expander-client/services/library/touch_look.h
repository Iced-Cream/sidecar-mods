// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/touch_look.h - what a track's voices say of themselves (../common/look.h) for the touchscreen: GRANULAR's outline,
// head and grains, WAVETABLE's place in its table and a built-in one's frame, the keys that sound on a MULTISAMPLE.
//
// An Ear listens to one track's machine as long as it is told to at least every second and a half: a view that is no longer made asks nobody, and
// nobody answers. Costs: a message an instance a second from here; the voices' are in look.h.
#pragma once
#include "voice_words.h"

namespace touch_look {
struct Ear {
  static constexpr int kInsts = 16;          // the notes a track's machine may have
  int machine, track, inst0, insts;          // what it listens to; inst0 -1: nothing
  uint64_t asked, whole;                     // the last ask, and the last for a whole answer
  uint32_t owes;                             // those that have not said anything since that one
  int asks;
  bool woken;

  words::CloudIn<look::kGrTouch, 'W'> cloud[kInsts];
  int wide;                                  // whose outline it asks for
  struct { uint8_t tag; int got; uint16_t frames, frames_in, table, table_in; float pos, pos_in; int16_t c[look::kWtTouch], in[look::kWtTouch]; bool any, drawn; } tabl;
  uint8_t key[kInsts][16];

  void forget();
  // The track's machine, and its first instance. `current`: it is what the track plays now, so that one that has not played yet may
  // be woken. Asks as it is due
  void follow(int machine, int track, int inst0, bool current, uint64_t now);
  void hear(uint16_t who, const uint8_t* d, uint32_t n);

  // Upstream's core::gr::viz(): every note of a track is a voice of its own here, with grains of its own. -1: none has a source
  int first_cloud() const;
  void keys(uint8_t out[16]) const;
};
extern Ear machine, voice;                   // the machine view's, and VOICE's (the web page's too)
void begin();
void hear(uint16_t who, const uint8_t* d, uint32_t n);   // any voice's 'V': also others' (src_page.h)
}  // namespace touch_look
