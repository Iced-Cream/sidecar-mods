// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/morph_page.cpp - the MORPH page on the box's screen (UP + T14, or the MENU's row): upstream's over shim/mod/,
// with one hint less (../../upstream/patches/morph-page-hint.patch): PAGE + T15 or T16 held on another page is not in the port.
#include "mod_pages.h"

#include "../../upstream/core/ui/page_morph.cpp"

namespace mod_pages {
pages::Page morph = {&core::ui::kMorphPage, kMorphCode, kStill, nullptr, core::ui::morph_page_reset, nullptr};
}  // namespace mod_pages
