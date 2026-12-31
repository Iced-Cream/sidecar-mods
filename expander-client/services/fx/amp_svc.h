// SPDX-License-Identifier: GPL-3.0-or-later
// services/fx/amp_svc.h - AMP (INSERT TYPE 9) in the effect services: replaces core/fx/amp.cpp of sidecar-firmware ace19d7.
// The sound is upstream's to the bit: GAIN, TONE3000's A2-Lite engine (upstream/third_party/nam, with patches/nam-part.patch), the capture's
// output for silence taken off, a 10 ms crossfade between captures, the DC block, TONE and LEV.
//
// What differs is where a capture comes from. Upstream's control core lists /NAM/, reads and parses a file and warms an
// engine up, then hands it over. Here the files are the control service's: it sends the 1,871 weights (upstream's
// parse_namb / JsonScan order) in pieces, and this side packs them and runs the engine's 6,347 samples of silence, a
// block's worth a block, before the capture may play. So a capture plays about 0.13 s after its last piece.
//
// Messages (EXB_EV_MSG, little endian), slot the service's own slot number (INSERT 0..1, MASTER 0..3):
//   02 00 <first weight, u16> <float32 ...>   weights, any order, up to 1024 bytes a message
//   03 <slot>                                 all of them are in: this capture on that slot
//   04 <slot>                                 the slot has no capture: dry
// Answers to Modulation, which sends the captures (../modulation/captures.h): 03 <slot> <0 it plays | 1 weights missing or
// not finite | 2 the cap | 3 this build has no AMP (chain.h)>. Until one of them has come, no other capture's weights
#pragma once
#include <stdint.h>

#ifndef NAM_A2LITE_MAX_BUFFER_SIZE
#define NAM_A2LITE_MAX_BUFFER_SIZE 16   // ins::kChunk: the largest piece Engine::Run passes
#endif
extern "C" {
#include "nam_a2lite.h"
}

namespace fxs {

constexpr int kWeights = 1871;        // A2-Lite's
constexpr int kXfade = 480;           // 10 ms
constexpr int kAmpSlots = 4;          // the most slots a service has

struct AmpInst {
  nam_a2lite_weights_t w;
  nam_a2lite_t e;
  nam_a2lite_state_t st;
  float dc0;                          // its output for silence once warm: silence in, silence out
  int warm;                           // samples of silence run so far; kReady: it may play
  bool used;
  static constexpr int kReady = NAM_A2LITE_PREWARM_SAMPLES + 1;
};

struct Amp {
  struct Row {                        // a slot, or the R side of a slot that is an L/R pair (kAmpSlots + slot)
    int8_t cur = -1, from = -1;       // the capture playing, the one fading out; -1 dry
    int8_t next = -1;                 // the one getting warm
    int16_t fade = 0;
    bool ran = false;                 // it ran in the last call
    bool played = false;              // `cur` has heard sound since it was warmed up
    float lp = 0, dcx = 0, dcy = 0;
  } row[2 * kAmpSlots];
  AmpInst* pool = nullptr;            // `n` of them: `cap` may play, one more makes a change
  int n = 0, cap = 0;
  float w[kWeights];                  // the capture arriving
  uint8_t got[(kWeights + 7) / 8];
  int8_t todo[2 * kAmpSlots];         // rows still to get the capture that has arrived, in order; ntodo of them
  int ntodo = 0;

  void init(AmpInst* p, int count, int playing) { pool = p, n = count, cap = playing; }
  void msg(const uint8_t* d, int len, const uint8_t* pairs);   // pairs[slot]: the slot is an L/R pair
  void begin();                       // before a call, after its messages (upstream's amp::service)
  void step(int frames);              // after it: the warm-up, `frames` samples of it
  bool busy() const;                  // a capture is on its way to playing: do not skip this instance
  void ready_all(uint32_t seed);      // stress(): synthetic captures playing on `cap` slots, one more warming up

  void drop(Row& r);
  int take_inst();
  bool start(int row);
  void one(int row, const float* p, const float* u, float* y, int m);
};

// Upstream's test capture (amp.cpp synthetic_weights): small random weights, not an amp
void synthetic_weights(float* w, uint32_t seed);

}  // namespace fxs
