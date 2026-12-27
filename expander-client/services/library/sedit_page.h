// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/sedit_page.h - SAMPLE EDIT on the box's screen (pages.h): upstream's own page (../../upstream/core/ui/page_sedit.cpp,
// unchanged) over the editor (sedit_live.h), whose state the touchscreen's page shows too.
//
// A push of B on the SRC page of DSP SAMPLE, SAMPLER or WAVETABLE opens it, POOL's EDIT and the MENU's row. It closes itself when
// there is nothing more to edit, and as in upstream goes back to the page it was opened over.
//
//   from the mod: 'P' 'O' 37 track      with that track's sample, 0..11
#pragma once
#include "pages.h"

namespace sedit_page {
extern const pages::Page kPage;
bool msg(uint16_t who, const uint8_t* d, uint32_t n);
}  // namespace sedit_page
