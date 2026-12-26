// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/touch.h - the touchscreen's pages that show what LIBRARY has: the machine lists and POOL, PRESETS, CHOP, REC,
// LOOP and PROJECT. Their views go to Display (../display/, ../common/display_feed.h), and the lines of their keys come back.
// After sidecar-firmware ace19d7 pi/engine/{wgview,preset,chopview,rec,loopview,bundle}_pi.cpp.
//
//   from Display:  60 01 line         a key's console line; its answer goes to the log, as a web page's
//                  74 01 Wants        which views it wants, and of what
//   from the mod:  'L' 'K' track      the track selected on the Rytm (12 the FX track), as MODULATION is told (../common/learn_msg.h)
//   to the mod:    'P' 'W' track, p, u14     a row picked for a voice: its P(p + 1), as if the knob was turned (chop_page.h)
//
// Upstream fills a view in one go on a core with time to spare. Here it is filled a part a step, beside the service's work, and
// goes out as it is whole.
//
// What a view does not have, because no control service can know it: GRANULAR's outline, its grains and a live source's ring,
// WAVETABLE's place in its table as its envelope and LFOs move it (the knob's is shown), the keys that sound on a MULTISAMPLE. A
// take's meters are the box's channels while none is made, and all its sources while one is. The card's free space is not known.
// The port has no SAMPLE EDIT and no looper: LOOP says so, and their lines do nothing.
#pragma once
#include "instruments.h"
#include "pools.h"
#include "presets.h"
#include "recorder.h"
#include "sidecar_wgview.h"
#include "slices.h"
#include "tables.h"
#include "voices.h"

namespace touch {
struct Parts {
  pools::Pools* lists;
  card::Index* idx;
  voices::Voices* vs;
  const tables::Tables* tabs;
  const inst::Instruments* ins;
  slices::Slices* cut;
  presets::Presets* pre;
  recorder::Recorder* rec;
};
void begin(const Parts& p);                  // the instance's first step
bool msg(uint16_t who, const uint8_t* d, uint32_t n);   // Wants, and the selected track. true: it was one of them
// A line of Display's: false: it is done, or nobody's here. true: the Library's, to be run as it is now: CHOP's have upstream's
// voice, 0..7, where slices.h has a track
bool line(char* l, uint32_t cap);
void refused(const char* line, const char* why);   // it was not done: for the page that shows it
bool done(const struct exb_event& e);        // EXB_EV_DONE: false: not its job
void step(uint64_t now, bool playing);
uint32_t due(uint64_t now);                  // microseconds until step() has work, ~0u none
}  // namespace touch

// ---- the machine view and the POOL page (touch_lists.cpp)
namespace touch_lists {
struct Ask {
  int voice, selected;                       // the voice a tap picked, -1; the Rytm's track, -1
  int bank, list;                            // list: the POOL page's, if it shows
  bool browser, unused, pool_page;
  bool operator==(const Ask& o) const {
    return voice == o.voice && selected == o.selected && bank == o.bank && list == o.list && browser == o.browser && unused == o.unused && pool_page == o.pool_page;
  }
};
void begin(const touch::Parts& p);
bool fill(sidecar_wg_view_t* o, const Ask& a, bool playing);   // a part of it; true: it is whole
void again();                                // from the start
void step(uint64_t now, bool on);            // the pool's room is asked for while it shows
bool pick(const char* line);                 // "gr=pick:V:ROW", "wt=pick|pickb:..", "msamp=pick:..": false: another
}  // namespace touch_lists
