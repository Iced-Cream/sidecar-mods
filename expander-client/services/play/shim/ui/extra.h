// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/shim/ui/extra.h - upstream core/ui/extra.h: what the pages (../../../../upstream/core/ui/page_*.cpp) take
// from it.
#pragma once
#include "ui/ui.h"

namespace core {
namespace ui {
// The trig keys' LEDs a page sets: the Rytm's palette
enum : uint8_t { kLedOff = 0, kLedBlueDim = 43, kLedBlue = 47, kLedOrange = 52, kLedA = kLedBlue, kLedB = kLedOrange };
struct ExtraPage {   // (each page fills it by position)
  const char* title;
  bool (*shown)();
  void (*draw)(Canvas& c, int page, int npages, uint32_t ms);
  void (*enc)(int e, int delta, bool func);
  bool (*key)(int code);
  uint8_t encs;
  bool tap;
  uint8_t (*encs_now)();
  uint16_t (*trigs_now)();
  bool (*leds_now)(uint8_t c[16]);
  bool off_ring;
  bool (*key_up)(int code);
  uint16_t (*enc_tid)(int e);
  bool updown;
};
extern const ExtraPage kSeqPage, kSongPage, kFillPage, kArpPage, kPolyPage;
// The FILL page: opened on a track (-1 the one selected on the box), forgotten, and its state
void fill_page_open(int track);
void fill_page_reset();
struct FillView { bool on; int track, target, ntargets, from, to, order, trigs, every, offset, seed; bool undo; const char* note; };
FillView fill_page_view();
bool fill_command(const char* p, char* out, int cap);          // (upstream's console line: not taken here)
bool fill_batch(int t, int kind, int* first, int* last);       // the rows of the track's last quick load, if known
// The POLY CONFIG page: opened on a track (-1 the one selected on the box), by the box's track menu or the MENU; left
void poly_page_open(int track, bool from_menu);
void poly_page_closed();
int poly_page_track();
// NOTE EDIT's roll: the first lane shown (of n) for `visible` lanes, from w0 (the frame before), and the last frame's
int ne_window(int w0, int visible, int n, int focus, int margin = 1);
struct NeRoll {
  int lanes, visible, lo, hi, focus_y;
  bool more_below, more_above;
};
NeRoll ne_roll_shown();
const char* voice_label(int vi, int k, char* b, int cap);
const char* machine_label(int machine, int k);
}  // namespace ui
}  // namespace core
