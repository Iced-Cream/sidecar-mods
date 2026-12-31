// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/arp_draw.cpp - draws the ARP page with upstream's own code (../../upstream/core/ui/page_arp.cpp, unchanged)
// from the Picture the step handed over (page.h). In draw() only: of that code nothing but arp_draw runs here.
#include "arp/arp.h"
#include "machines.h"
#include "page.h"
#include "ui/extra.h"
#include "ui/remote.h"

namespace core {
namespace arp {
static Cfg drawn_cfg(int) { return page::front().arp.cfg; }
}
namespace ui {
static int drawn_track(uint32_t*) { return page::front().arp.track; }
static int drawn_machine(int) { return page::front().arp.machine; }
extern const ExtraPage kArpDrawn;
}  // namespace ui
}  // namespace core

#define get drawn_cfg
#define remote_selected_track drawn_track
#define remote_track_machine drawn_machine
#define kArpPage kArpDrawn
#include "ui/page_arp.cpp"

namespace core {
namespace page {
void draw_arp(ui::Canvas& c, uint32_t ms) {
  ui::touched = front().arp.touched;
  ui::arp_draw(c, 0, 1, ms);
}
}  // namespace page
}  // namespace core
