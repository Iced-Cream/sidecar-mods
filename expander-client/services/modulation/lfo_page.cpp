// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/lfo_page.cpp - the LFO page on the box's screen (UP + LFO, or the MENU's row): upstream's, unedited, over
// shim/lfo.h. It shows the two LFOs of the selected track.
#include "mod_pages.h"

// (machine_label's strings and voice_label are upstream's machines'; the service has the names from the machines themselves)
#include "../../upstream/core/ui/page_lfo.cpp"

namespace mod_pages {
pages::Page lfo = {&core::ui::kLfoPage, kLfoCode, kStill, nullptr, core::ui::lfo_page_reset, nullptr};
}  // namespace mod_pages
