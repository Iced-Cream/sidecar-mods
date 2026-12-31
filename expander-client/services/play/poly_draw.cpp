// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/poly_draw.cpp - draws the POLY CONFIG page with upstream's own code (../../upstream/core/ui/page_poly.cpp,
// unchanged) from the Picture the step handed over (page.h). In draw() only: of that code nothing but poly_draw runs here.
#include "inst.h"
#include "inst_alloc.h"
#include "machines.h"
#include "page.h"
#include "seq/seq.h"
#include "ui/extra.h"
#include "ui/remote.h"

namespace core {
namespace seq {
static bool drawn_owns(int) { return page::front().poly.poly; }
static PolyCfg drawn_cfg(int) { return page::front().poly.cfg; }
}  // namespace seq
namespace inst {
static bool drawn_resolve(int, const seq::PolyCfg&, Resolved* r, int*) { return *r = page::front().poly.notes, page::front().poly.resolved; }
}
namespace ui {
static int drawn_track(uint32_t*) { return page::front().poly.track; }
static int drawn_machine(int) { return page::front().poly.machine; }
extern const ExtraPage kPolyDrawn;
}  // namespace ui
}  // namespace core

#define command edit
#define owns_track drawn_owns
#define poly_of drawn_cfg
#define resolve_for drawn_resolve
#define remote_selected_track drawn_track
#define remote_track_machine drawn_machine
#define kPolyPage kPolyDrawn
#define poly_page_open drawn_page_open
#define poly_page_closed drawn_page_closed
#define poly_page_track drawn_page_track
#include "ui/page_poly.cpp"

namespace core {
namespace page {
void draw_poly(ui::Canvas& c, uint32_t ms) {
  ui::pp.touched = front().poly.touched;
  ui::poly_draw(c, 0, 1, ms);
}
}  // namespace page
}  // namespace core
