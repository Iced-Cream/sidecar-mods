// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/rec_page.h - the REC page on the box's screen, through SCREEN (docs/BLOBS.md "SCREEN pages" of
// expander-runtime): upstream's page (../../upstream/core/ui/page_rec.cpp, unchanged) with the recorder of recorder.h behind
// it. Upstream's page takes its state and gives its requests across two cores, so its draw() may run beside step() as it is.
// It keeps them in the blob's globals: LIBRARY is loaded once a box and has one instance.
//
//   from the mod: 'P' 'O' code          a page by its number, upstream's (ui/page_keys.h): 7 REC, UP + T7
//                 63 01 ...             the Rytm's font (../common/rytm_font.h)
//   to the mod:   34 01 on, 16 colours  the trig keys' LEDs while the page shows (as Play's)
//   to RECORDER:  'R' 'M'               the page shows: once a second; it answers with 'R' 'I' (../common/rec_msg.h)
#pragma once
#include <stdint.h>

#include "exb.h"
#include "recorder.h"

namespace rec_page {
void begin();                                                        // the instance's first step
bool event(const struct exb_event& e);                               // true: it was the page's
bool msg(uint16_t who, const uint8_t* d, uint32_t n, const recorder::Recorder& r);
void step(uint64_t now, recorder::Recorder& r);                      // before the recorder's own
uint32_t due(uint64_t now);
void draw(const struct exb_canvas* c);
}  // namespace rec_page
