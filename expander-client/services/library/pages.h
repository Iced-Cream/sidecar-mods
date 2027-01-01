// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/pages.h - LIBRARY's pages on the box's screen, through SCREEN (docs/BLOBS.md "SCREEN pages" of
// expander-runtime), and which of them shows. An instance has one page on the box, so the pages are views of it, as they are
// of upstream's one remote page: this is in place of sidecar-firmware ace19d7 core/ui/remote.cpp, whose keys, catch mask, LEDs
// and ways between the pages it follows. The pages themselves are upstream's ExtraPages (shim/ui/extra.h).
//
//   from the mod: 'P' 'O' code          a page by its number, upstream's (ui/page_keys.h): 7 REC, 9 SCOPE, 10 SIDECAR, 11 SAMPLE, 12 PROJECT, 13 POOL. The one that shows: it closes,
//                                       but SAMPLE: AUTO
//                 'P' 'M' on            UP is held alone: the map of the shortcuts, over the Rytm's screen or the page that shows, until it is let go
//                 63 01 ...             the Rytm's font (../common/rytm_font.h)
//   to the mod:   'P' 'O' code          a page of Play's or Modulation's (../common/page_codes.h), asked for from the MENU: it goes over this one, and
//                                       SIDECAR shows again as it closes
//                 34 01 on, 16 colours  the trig keys' LEDs while a page has some (as Play's)
//
// Upstream's page code draws and takes keys in one thread, and so it does here: a page is drawn in the step, which for
// upstream's Canvas is a kilobyte of lines and boxes and the words beside it, and only if something may have changed. draw(),
// which runs beside the steps, gets a whole canvas and sets its words in the Rytm's font. It is asked for only if the canvas
// is another than the last.
//
// MODULATION's pages are shown by this code too, with a table of its own (../modulation/mod_pages.h).
//
// SAMPLE EDIT closes itself and goes back to where it was opened from: Page::leaves.
//
// A new page: its ExtraPage and a Page of its own file, and a line in pages.cpp's kPages. The pages' state is in the blob's
// globals: both services are loaded once a box and have one instance.
#pragma once
#include <stdint.h>

#include "exb.h"
#include "ui/extra.h"
#include "ui/remote.h"                       // remote_show_page and the others are here too

namespace pages {
struct Page {
  const core::ui::ExtraPage* x;
  uint8_t code;                              // 'P' 'O', 0 none: only the other pages lead to it
  uint32_t frame;                            // us between two pictures while nothing is pressed
  // Any of them may be null
  void (*opened)();                          // it shows now, and did not
  void (*left)();                            // and no longer
  void (*step)(uint64_t now);                // each step while it shows, after the events
  bool (*leaves)();                          // asked each step while it shows. true: it closes. A page that has this goes back to
                                             // the one it was opened over, also at NO and when a key left it with nothing to show
  void (*turn)(int dir);                     // of a page whose neighbours are another service's: a LEFT or RIGHT it has no use for
};

void begin();                                // the instance's first step
bool event(const struct exb_event& e);       // true: it was the pages'
bool msg(uint16_t who, const uint8_t* d, uint32_t n);
void step(uint64_t now);
uint32_t due(uint64_t now);
void draw(const struct exb_canvas* c);

void placed(int page, int n);                // where such a page stands, for its title bar
const char* name_of(uint8_t code);           // LIBRARY's: of PLAY's and MODULATION's pages, by page_codes.h; "SEQ" for the rest
void changed();                              // what the page shows is another: drawn soon, not at its next frame
bool is_at(const char* title);               // it is that page's turn, covered or not
const Page* shown();                         // null: none is on the box's screen
}  // namespace pages
