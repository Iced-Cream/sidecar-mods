// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/mfx_page.cpp - the MASTER page on the box's screen (the MENU's row): upstream's, unedited,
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
}  // namespace
}  // namespace ui
}  // namespace core

namespace mod_pages {
library_link::Link library;
static void turn(int dir) { library.turn(dir); }
pages::Page master = {&core::ui::page, page_codes::kMaster, kStill, nullptr, core::ui::left, nullptr, nullptr, turn};
bool from_library(int who, const uint8_t* d, uint32_t n) {
  if (!library.is(who) || n < 3 || d[0] != 'P' || d[1] != 'R') return false;
  if (d[2] == library_link::kPlace && n >= 5) pages::placed(d[3], d[4]);
  if (d[2] == library_link::kOpen) core::ui::remote_show_page("MASTER");
  if (d[2] == library_link::kClose && pages::is_at("MASTER")) exb_page(0);   // (it may be under LIBRARY's already)
  return true;
}
}  // namespace mod_pages
