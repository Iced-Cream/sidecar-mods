// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/rec_page.h - the REC page on the box's screen (pages.h): upstream's page (../../upstream/core/ui/
// page_rec.cpp, unchanged) with the recorder of recorder.h behind it.
//
//   to RECORDER:  'R' 'M'               the page shows: once a second; it answers with 'R' 'I' (../common/rec_msg.h)
#pragma once
#include <stdint.h>

#include "pages.h"
#include "recorder.h"

namespace rec_page {
extern const pages::Page kPage;
void meters(uint64_t now);                                           // each step while a page with levels shows: RECORDER sends them
void opened();                                                       // ... as it opens
void begin(recorder::Recorder* r);                                   // the instance's first step
bool msg(uint16_t who, const uint8_t* d, uint32_t n);                // true: it was the page's
void touch_peaks(uint16_t out[12]);                                  // since the last time, for the touchscreen's page: IN 0..11, 32767 full scale
}  // namespace rec_page
