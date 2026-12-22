// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/fill_draw.cpp - draws the FILL page with upstream's own code (../../upstream/core/ui/page_fill.cpp,
// unchanged) from the Picture the step handed over (page.h). In draw() only: of that code nothing but fill_draw runs here.
#include <string.h>

#include "lib/pools.h"
#include "lib/srclib.h"
#include "machines.h"
#include "page.h"
#include "pool/pcache.h"
#include "pool/pool.h"
#include "seq/filltargets.h"
#include "seq/lockfill.h"
#include "seq/patwrite.h"
#include "seq/rytm_dump.h"
#include "ui/extra.h"
#include "ui/remote.h"
#include "ui/widgets.h"

namespace core {
namespace patwrite {
static bool drawn_busy() { return true; }    // (a job's end is the step's to see)
}
namespace rytm_dump {
static const uint8_t* drawn_record(int*, uint32_t*) { return page::front().fill.read ? (const uint8_t*)"" : nullptr; }
}
namespace lockfill {
static int drawn_slots(const uint8_t*, int, const Target&) { return page::front().fill.slots; }
static int drawn_steps(const uint8_t*, int, const Target&, const Options&, uint8_t*) { return page::front().fill.trigs; }
}  // namespace lockfill
namespace filltargets {
static const char* drawn_name(const Def&, int i, char* b, int cap) {
  const page::FillPicture& p = page::front().fill;
  return sniprintf(b, (size_t)cap, "%s", i == p.from ? p.from_name : p.to_name), b;
}
}  // namespace filltargets
namespace ui {
extern const ExtraPage kFillDrawn;
}
}  // namespace core

#define busy drawn_busy
#define record drawn_record
#define slots_after drawn_slots
#define steps_for drawn_steps
#define name drawn_name
#define kFillPage kFillDrawn
#define fill_page_open drawn_page_open
#define fill_page_reset drawn_page_reset
#define fill_page_view drawn_page_view
#define fill_command drawn_command
#include "ui/page_fill.cpp"
#undef name

namespace core {
namespace page {
void draw_fill(ui::Canvas& c, uint32_t ms) {
  using namespace ui;
  const FillPicture& p = front().fill;
  P.track = p.track, P.nd = p.nd, P.cur = p.cur, P.func = p.func, P.o = p.o;
  P.defs[p.cur] = p.def, P.from[p.cur] = p.from, P.to[p.cur] = p.to, P.order[p.cur] = p.o.order;
  P.turn_e = p.turned, P.turn_ms = ms;       // (the step says whether they still show)
  P.note_stick = p.noted, P.note_new = false, P.note_ms = 0;
  memcpy(P.note, p.note, sizeof P.note);
  fill_draw(c, 0, 1, ms);
}
}  // namespace page
}  // namespace core
