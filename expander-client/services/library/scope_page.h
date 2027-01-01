// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/scope_page.h - the SCOPE page on the box's screen (pages.h), on UP + T9, from the MENU and by LEFT and RIGHT: one
// channel's wave, MAIN, a track's or AUDIO IN's, over the meters of all twelve. A SRC, B TIME, C GAIN. Upstream's page (sidecar-firmware
// ace19d7 core/ui/page_scope.cpp), with RECORDER in place of the tap on the USB audio: it hears the channels and gathers the columns.
//
//   to RECORDER:  'R' 'X' tag, ..       once a second while the page shows; the tag's top bit says that it is this page's wave and not
//                                       the touchscreen's (touch_scope.cpp), so both can show one (../common/rec_msg.h)
//                 'R' 'M'               for the meters, as the REC page (rec_page.h)
//
// Every picture makes the Rytm draw its whole screen and sends what changed over its panel's slow link. So there are 15 a second at
// most, 5 while the Rytm plays, and fewer if more than 900 of the screen's tiles (8 x 8 pixels) a second would change: upstream's
// figures. A turn shows at once. Nothing of this runs while the page is not up.
#pragma once
#include "pages.h"
#include "recorder.h"

namespace scope_page {
extern pages::Page kPage;
void begin(recorder::Recorder* r);                                   // the instance's first step
bool msg(uint16_t who, const uint8_t* d, uint32_t n);                // true: it was the page's
void playing(bool on);                                               // each step, before the pages': the box plays
}  // namespace scope_page
