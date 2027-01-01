// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/bank_list.h - the list that knob A opens on the Rytm's SRC page: the rows a machine picks from, with a cursor, and
// the card's files behind it. Upstream's own list (sidecar-firmware ace19d7 core/ui/page_wavegrain.cpp, from "rui1038: the bank list"
// on, included by src_grain.cpp), and here what it asks of the rest: the mod, the project's presets and the card's, a row heard.
// The mod has the keys, and closes it (../../box/bank_list.c); src_page.cpp draws it in the picture's place.
//
//   GRANULAR, WAVETABLE (TBL and TBLB), MULTISAMPLE, DSP SAMPLE, SAMPLER, CHOP    eight banks of 127 rows (pools.h), and the browser
//                       of the POOL page (lists_page.h). A file there is heard by file_preview.h, a row by the track's own voice
//   JUNO, 6-OP FM       the project's presets, and the card's from their index (presets.h)
//
//   from the mod:   'P' 'B' 0, track, flag, p, hi, lo, why     it opened on P(p + 1), whose 14-bit value is hi.lo. why 1: with the
//                                                  card's files at once. flag: status_page.h's
//                   'P' 'B' 1, yes                 it closed. 1: with YES, and the row goes back as 'P' 'W'
//                   'P' 'B' 2, knob, 64 + turn, func      knob 0 the list's, 7 H (how loud a file is heard)
//                   'P' 'B' 3, key, down           LEFT 0x40 RIGHT UP DOWN YES NO. down 0 let go, 1 pressed, 2 pressed with FUNC
//   to the mod:     'P' 'B' track, on              the files are open: YES and NO are the list's too. 0: not any more
//                   'P' 'W' track, p, lo, hi, 1    the row: on the steps that were held at YES, else in the kit
//
// A row of GRANULAR's or WAVETABLE's that the cursor rests on is played by the track's voice, as upstream does: its P1 is that row
// until the note is over, then the box's again. The Rytm's own P1, its locks and its kit are not touched before YES.
#pragma once
#include "touch.h"

namespace bank_list {
void begin(const touch::Parts& p);               // the instance's first step
bool msg(uint16_t who, const uint8_t* d, uint32_t n);   // true: it was this one's
void leave();                                    // the SRC page is gone, or another track's or machine's
bool browses(int list);                          // the browser shows a folder for this list (pools::List)
void step(uint64_t now);
uint32_t due(uint64_t now);                      // microseconds until step() has work, ~0u none
}  // namespace bank_list
