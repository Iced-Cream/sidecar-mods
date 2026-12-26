// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/mfx_page.cpp - the MASTER page on the box's screen (nothing opens it yet: its MENU row comes with the box's MASTER): upstream's, unedited,
// over shim/fx/. Four slots; RIGHT the POST EQ, DOWN there the SIDECHAIN; YES bypasses the chain.
#define CORE_POLY 1
#include "../../upstream/core/ui/page_mfx.cpp"

#include "mod_pages.h"

namespace core {
namespace ui {
namespace {
void left() { ins::sc_mon_off_all(); }
bool key_up(int) { return false; }              // (with one, a held DOWN does not go back and forth)
ExtraPage page = {"MASTER", nullptr, mfx_draw, mfx_enc, mfx_key, 0xFF, false, nullptr, mfx_trigs, mfx_leds, true, key_up, nullptr, false};
void step(uint64_t) { page.updown = mp.eq || mp.sc; }   // DOWN is the page's there, else the Rytm's
}  // namespace
}  // namespace ui
}  // namespace core

namespace mod_pages {
pages::Page master = {&core::ui::page, page_codes::kMaster, kStill, nullptr, core::ui::left, core::ui::step};
}  // namespace mod_pages
