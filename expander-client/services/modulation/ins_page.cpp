// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/ins_page.cpp - the INSERT page on the box's screen (UP + FX, or YES on the Rytm's INSERT OUT page):
// upstream's, unedited, over shim/fx/. The selected track's voice, then with YES the buses' chains; RIGHT the POST EQ, DOWN
// there the SIDECHAIN.
//
// Different from upstream: YES after the buses goes to the Rytm's own INSERT OUT page (box/trackout.c), which has the voice's
// OUT values, in place of the OUT view here. H of a voice's view is "-", and G only picks the bus YES
// shows: the voices' levels into the buses have nothing that plays them yet, and bus 3, which has no other input, says so.
#define CORE_POLY 1
#include "../../upstream/core/ui/page_ins.cpp"

#include "../common/box_keys.h"
#include "exb.h"
#include "mod_pages.h"

namespace core {
namespace out { Control control; }
namespace fx { Control control; }
namespace ins {
bool sc_status(int c, char* why, int cap) {     // (the stems and AUDIO IN are always there: the expander's own link)
  const bool off = sc_on(c) && c >= kBus0 && c < kBus0 + 2 && fx::control.knob[c - kBus0][0] == fx::kOff;
  sniprintf(why, cap, "%s", off ? "SEND FX OFF" : "OK");
  return !off;
}
}  // namespace ins
namespace ui {
void send_fx_is(int slot, int type, bool post) { fx::control.knob[slot][0] = (uint8_t)type, fx::control.knob[slot][1] = post ? 127 : 0; }

namespace {
bool chain_view() { return !ip.eq && !ip.sc; }
void draw(Canvas& c, int page, int npages, uint32_t ms) {
  for (int v = 0; v < 8; ++v) out::control.route[v] = (uint8_t)out_route(v);
  ins_draw(c, page, npages, ms);
  if (chain_view() && !ip.bus) {
    const int x = 3 * kCellW + kCellW / 2;
    c.put_text(kSlotLabels + 7, kRSmall, x, kRow1, "-", kAlignCentre);
    c.put_text(kSlotCells + 7, kRSmall, x, kRow1 + 6, "-", kAlignCentre);
  }
  if (ip.bus && ip.busel == 2 && !ip.sc && (ip.touched < 0 || ip.touched > 3)) footer(c, "NOTHING SENDS TO BUS 3 YET");
}
void enc(int e, int d, bool func) {
  if (e == 7 && chain_view() && !ip.bus) return;
  ins_enc(e, d, func);
}
bool key(int code) {
  if (code != box_keys::kNo - 1 || !ip.bus || !chain_view()) return ins_key(code);
  static const uint8_t m[2] = {'I', 'O'};       // YES: the Rytm's page, and this one is on its voice's view again
  ip.bus = false, ip.touched = -1;
  exb_tell(m, sizeof m);
  return true;
}
void left() { ins::sc_mon_off_all(); }
bool key_up(int) { return false; }              // (with one, a held DOWN does not go back and forth)
ExtraPage page = {"INSERT", nullptr, draw, enc, key, 0xFF, false, nullptr, ins_trigs, ins_leds, true, key_up, nullptr, false};
void step(uint64_t) { page.updown = ins_wants_updown(); }   // DOWN is the page's on two views, else the Rytm's
}  // namespace
}  // namespace ui
}  // namespace core

namespace mod_pages {
pages::Page insert = {&core::ui::page, page_codes::kInsert, kStill, nullptr, core::ui::left, core::ui::step};
}  // namespace mod_pages
