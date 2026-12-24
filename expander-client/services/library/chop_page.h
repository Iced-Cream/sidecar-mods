// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/chop_page.h - CHOP's slice editor on the box's screen (pages.h): upstream's page (../../upstream/core/ui/
// page_chop.cpp, unchanged) with slices.h behind it. Upstream's calls name one of its eight voices; here they name the track.
//
//   from the mod:    'P' 'O' 34 track          the editor, for that track's CHOP, 0..11 (../common/page_codes.h)
//   to the mod:      'P' 'W' track, p, u14 value     P(p + 1) of the track is to be this, 0..16383, as if its knob was turned: RSET
//   to and from the voice: 'C' 'O', 'C' 'H'    the sample's outline and the playheads (../chop/chop_svc.cpp)
//
// A control service cannot read the box pool, so the outline is worked out by the voice, which has the sample: once 256 frames
// a bin over all of it, which is kept as long as it is the same sample, and for a closer view its columns, each time the view is
// another. Until they are here the page has the columns of the view before.
#pragma once
#include "pages.h"
#include "slices.h"

namespace chop_page {
extern const pages::Page kPage;
void begin(slices::Slices* s);               // the instance's first step
bool msg(uint16_t who, const uint8_t* d, uint32_t n);   // true: it was the page's
}  // namespace chop_page
