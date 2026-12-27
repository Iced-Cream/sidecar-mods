// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/sedit_live.h - the sample editor in LIBRARY: upstream's own state and edits (../../upstream/core/samp/sedit.h,
// included by sedit_engine.cpp), and here what it stands on: its memory, the voices that play the edit, the tracks and the rows.
//
//   memory   the editor's part of the service's sample block, after the tables' (tables.h): the edit, the one before it, two
//            copies the voices can play, and a table. Without it a sample cannot be opened ("NO RAM")
//   voices   DSP SAMPLE and SAMPLER read that part beside the box pool (exb_pool_also). A copy is a pool slot of this
//            instance while it can be played, and is written only when no voice plays it: as in upstream a note goes on with
//            what it began with, and the next trig has the edit
//   steps    upstream's pieces are made small (patches/sedit-pieces.patch); a step of the service does as many as fit in kShare
//
//   to a voice (7-bit bytes; u14 and n5 as library_svc.cpp has them):
//     'S' 'E' u14 row, u14 slot, n5 frames, whole     trigs of that row play this slot of the second pool, 0x3FFF: none does;
//                                                     whole: all of it, else the track's STA..END
//     'S' 'H' n5 a, n5 b                              its frames a..b once, now
#pragma once
#include "exb.h"
#include "index.h"
#include "pools.h"
#include "sidecar_sedit.h"
#include "text.h"
#include "voices.h"

namespace sedit_live {
constexpr uint32_t kMemory = 2 * (32u << 20) + 2 * ((16u << 20) + 64) + (2u << 20);   // for the longest there may be, 2^22 stereo frames

struct Parts {
  pools::Pools* lists;
  card::Index* idx;
  voices::Voices* vs;
  void (*came)(void* ctx, const char* path, bool there);   // a file for the card's index
  void* ctx;
  uint32_t sample_bytes;                      // of the instance
};
void begin(const Parts& p);                   // the instance's first step
bool done(const struct exb_event& e);         // EXB_EV_DONE: false: not its job
void heard(uint16_t who, const uint8_t* d, uint32_t n);   // a voice that asks for a row: it may be a new one
void step(uint64_t now);
uint32_t due();                               // microseconds until step() has work, ~0u: with its next event
bool command(const char* line, txt::Out* o);  // "sedit" and "sedit=..", upstream's words
void view(sidecar_sedit_view_t* o);
void project_changed();
}  // namespace sedit_live
