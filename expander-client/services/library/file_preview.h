// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/file_preview.h - a file of the card heard from the browser of the list on knob A (bank_list.h), and what it is.
// Replaces sidecar-firmware ace19d7 core/samp/preview.cpp behind its own calls (shim/samp/preview.h): up to ten seconds of any file the
// pool reads, beside everything else on the pair for the box's MAIN, with no voice, effect or row of a pool; one at a time, 5 ms in
// and out; its level a setting of the box, not of a project.
//
//   memory   the last kBytes of the service's sample block, pool slot kSlot. The runtime reads the file into it, whole up to the ten
//            seconds, and then it starts (upstream: as soon as 8192 frames are there). Without that memory: NO PREVIEW
//   sound    RECORDER plays it from there (exb_pool_from; 'R' 'B' in ../common/rec_msg.h), at the file's rate by way of linear
//            interpolation, as upstream. It costs nothing while none plays
//   setting  the box's record 0x33: version, decibels below full scale
#pragma once
#include <stdint.h>

#include "exb.h"

namespace file_preview {
constexpr uint32_t kFrames = 10 * 48000, kBytes = ((kFrames + 1) * 4 + 63) & ~63u;   // (upstream's: of a faster stereo file it is less than 10 s)
constexpr int kSlot = 40;
void begin(uint32_t sample_bytes, uint32_t before);   // the instance's first step: of its block, and what the rest has of it
bool done(const struct exb_event& e);            // EXB_EV_DONE: false: not its job
void step(uint64_t now);
uint32_t due(uint64_t now);                      // microseconds until step() has work, ~0u: with its next event
}  // namespace file_preview
