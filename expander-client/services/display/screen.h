// SPDX-License-Identifier: GPL-3.0-or-later
// services/display/screen.h - the pages on the canvas: LVGL, upstream's UI (../../upstream/pi/ui) and what its
// sidecar_display.cpp does around it (sidecar-firmware ace19d7). Everything here runs in draw(), on the drawing lane.
// The step's side is display_svc.cpp; pipe.h is what goes between the two.
#pragma once
#include "exb.h"
#include "pipe.h"

namespace screen {

constexpr int kDotRows = 16, kBandRows = 48, kMaxWide = 1280, kMaxCanvas = 4096;
constexpr uint32_t kPoolBytes = 1024 * 1024;

// The instance's memory for the pages, set aside in make()
struct Mem {
  void* pool;                 // LVGL's own allocator: kPoolBytes
  uint16_t* band;             // what LVGL draws into: kMaxWide x kBandRows
  uint16_t* dots;             // a piece of it with its dots drawn out
  uint16_t* column;           // scaled: a canvas column's UI column
  bool have[dpy::kFeeds];    // the feeds taken, and the page: what another instance's turn at the display leaves
  int page;
  bool up;                    // the pages are built, for this instance
};
bool alloc(Mem* m);

// init(): the blob's writable globals as they were loaded, for every instance after the first to start from
uint32_t image_bytes();
bool save_image(void* to, uint32_t cap);

void draw(Mem* m, pipe::Pipe* p, const void* image, const exb_canvas* c);

}  // namespace screen
