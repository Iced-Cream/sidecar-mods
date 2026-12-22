// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/fill_page.cpp - the FILL page's half in the step: upstream's page code (../../upstream/core/ui/
// page_fill.cpp, unchanged) for its keys, turns, targets and jobs, and the picture that fill_draw.cpp draws. Its jobs go
// through the pattern writer that fill.cpp feeds, one at a time with those the mod asks for (65); each side has its own undo,
// which finds out by itself when the other has changed the target since.
#include <string.h>

#include "page.h"

#include "ui/page_fill.cpp"

namespace core {
namespace ui {
bool fill_batch(int, int, int*, int*) { return false; }   // (the last quick load on the Rytm: not known here)
int remote_track_src14(int t) {                           // the pool row track t's sound has, two bytes in one number
  return voice::held(t, remote_track_machine(t) == kDspSample ? 10 : 0);
}
}  // namespace ui

namespace page {
static bool late;                            // the page opened before the pool's rows were in: its targets once they are

void open_fill() {
  pools::ask_again();
  const bool was = ui::P.on;
  const int track = ui::P.track;
  ui::fill_page_open(-1);
  if (!was || track != ui::P.track) late = !pools::ready();
}
void fill_reset() { ui::fill_page_reset(), late = false; }
void fill_poll() { ui::poll(); }

bool fill_picture(uint32_t ms, bool all) {
  using namespace ui;
  static FillPicture last, now;
  // Counting on the pattern as read only when what it is counted from is another
  struct From {
    uint32_t rec;
    int track, target;
    lockfill::Target g;
    lockfill::Options o;
  };
  static From from;
  static int slots, trigs;
  if (late && pools::ready()) late = false, load_targets();
  memset((void*)&now, 0, sizeof now);
  const ft::Def* d = def();
  now.track = P.track, now.nd = P.nd, now.cur = P.cur, now.func = P.func;
  if (P.note_new) P.note_new = false, P.note_ms = ms | 1;
  now.noted = P.note_stick || (P.note_ms && ms - P.note_ms < kNoteMs) || P.job;
  if (now.noted) memcpy(now.note, P.note, strlen(P.note));
  now.turned = -1;
  if (d) {
    now.def = *d, now.from = P.from[P.cur], now.to = P.to[P.cur], now.o = P.o, now.o.order = P.order[P.cur];
    if (P.turn_e >= 0 && turn_live(ms, P.turn_ms, kTurnMs)) now.turned = P.turn_e;
    ft::name(*d, now.from, now.from_name, sizeof now.from_name), ft::name(*d, now.to, now.to_name, sizeof now.to_name);
    From f;
    memset((void*)&f, 0, sizeof f);
    const uint8_t* rec = rytm_dump::record(nullptr, &f.rec);
    if (rec) {
      f.track = P.track, f.target = P.cur, f.g = d->g, f.o = now.o;
      if (memcmp(&f, &from, sizeof f)) {
        uint8_t steps[lf::kSteps];
        from = f, slots = lf::slots_after(rec, P.track, d->g), trigs = lf::steps_for(rec, P.track, d->g, now.o, steps);
      }
      now.read = true, now.slots = slots, now.trigs = trigs;
    }
  }
  if (!all && !memcmp(&now, &last, sizeof now)) return false;
  memcpy((void*)&last, &now, sizeof now);
  Picture& p = back();
  p.which = kFill, p.fill = now;
  return true;
}
}  // namespace page
}  // namespace core
