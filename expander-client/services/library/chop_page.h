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
// The touchscreen's page has 512 columns, asked for 128 at a time, in turns with this page.
#pragma once
#include "pages.h"
#include "sidecar_chop.h"
#include "slices.h"

namespace chop_page {
extern const pages::Page kPage;
void begin(slices::Slices* s);               // the instance's first step
bool msg(uint16_t who, const uint8_t* d, uint32_t n);   // true: it was the page's

// ---- the picture over the Rytm's SRC page (src_page.h), which the editor is never open beside
void src_track(int track);                   // upstream's calls mean this track until they are told -1
void src_step(int track, uint64_t now);      // each step while it shows: the outline and the playheads

// ---- the touchscreen's CHOP page (touch.h), which shows one of upstream's voices, 0..7
int output_of(int track);                    // the Rytm's output a track is on (status_page.h)
int track_of(int voice, int selected);       // the track to show: the one selected on the Rytm, else that (upstream's) voice's, else any; -1 no CHOP
void show(int track);                        // whose sample and playheads view() has, -1 none
bool follow(uint64_t now);                   // each step while it shows; true: the playheads are over
bool view(sidecar_chop_view_t* o, uint32_t a, uint32_t b);   // frames a to b of it. false: call again, there is more
}  // namespace chop_page
