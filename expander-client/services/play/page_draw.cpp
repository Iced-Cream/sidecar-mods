// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/page_draw.cpp - draws the SEQ page, and hands the others their turn, with upstream's own code (../../upstream/core/ui, unchanged) from the
// Picture the step handed over (page.h). Everything here runs in draw(), but for back() and publish().
//
// The words are in the Rytm's own font once the mod has sent it (common/rytm_font.h), at upstream's places. Until then they
// are upstream's preview of them, in the 3x5 font of sidecar-firmware (CC0).
#include <string.h>

#include "arp/arp.h"
#include "exb.h"
#include "fx/insert.h"
#include "fx/send_fx.h"
#include "inst.h"
#include "machines.h"
#include "page.h"
#include "poly.h"
#include "rytm_font.h"
#include "seq/rng.h"
#include "seq/seq.h"
#include "ui/extra.h"
#include "ui/page.h"
#include "ui/page_keys.h"
#include "ui/remote.h"
#include "ui/widgets.h"

namespace core {
namespace page {
namespace {
constexpr uint8_t kFresh = 4;                // on `middle`: handed over and not drawn yet
Picture pictures[3];
uint8_t at_back = 0, at_front = 1, middle = 2;
}  // namespace
Picture& back() { return pictures[at_back]; }
void publish() { at_back = __atomic_exchange_n(&middle, (uint8_t)(at_back | kFresh), __ATOMIC_ACQ_REL) & 3; }
const Picture& front() { return pictures[at_front]; }
static void take() {
  if (__atomic_load_n(&middle, __ATOMIC_ACQUIRE) & kFresh) at_front = __atomic_exchange_n(&middle, at_front, __ATOMIC_ACQ_REL) & 3;
}
}  // namespace page

// What upstream's page asks the sequencer, answered from the picture
namespace seq {
static View drawn_view() {
  const page::Picture& p = page::front();
  View w = p.w;
  w.t = p.has_track ? &p.track : nullptr, w.msg = p.has_msg ? p.msg : nullptr;
  return w;
}
static NoteEdit drawn_note_edit() { return page::front().ne; }
static bool drawn_note_selected(int idx, int pitch) {
  return idx >= 0 && idx < kMaxSteps && pitch >= 0 && pitch < 128 && (page::front().ne_sel[idx][pitch >> 5] >> (pitch & 31) & 1);
}
static bool drawn_range(int e, int* lo, int* hi) {
  const page::Range& r = page::front().range[e];
  return *lo = r.lo, *hi = r.hi, r.on;
}
static int drawn_lock_param(int, int e) { return e >= 0 && e < 8 ? page::front().lock[e].param : -1; }
static const page::Lock* drawn_lock(int param) {
  for (const page::Lock& l : page::front().lock)
    if (l.param == param) return &l;
  return nullptr;
}
static int drawn_held_lock(int param) { return drawn_lock(param) ? drawn_lock(param)->value : -1; }
static int drawn_lock_base(int param) { return drawn_lock(param) ? drawn_lock(param)->base : 0; }
static int drawn_lock_cond(int param, bool* slide) {
  const page::Lock* l = drawn_lock(param);
  return *slide = l && l->slide, l ? l->cond : -1;
}
static void drawn_scale(int* key, int* scale, int* qnt) {
  const page::Picture& p = page::front();
  *key = p.key, *scale = p.scale, *qnt = p.qnt;
}
static bool drawn_seed(int* seed) { return *seed = page::front().seed, page::front().seed_fixed; }
static int drawn_seed_offset(int) { return page::front().seed_offset; }
static PolyCfg drawn_poly(int) { return PolyCfg{}; }
static Stats drawn_stats() {
  Stats s = {};
  s.loads = page::front().loads;
  return s;
}
}  // namespace seq
namespace inst {
static bool drawn_resolve(int, const seq::PolyCfg&, Resolved* r, int*) { return *r = page::front().notes, page::front().resolved; }
}  // namespace inst
namespace ui {
static int drawn_machine(int r) { return r >= 0 && r < seq::kRytmTracks ? page::front().machine[r] : -1; }
static int drawn_voice(int r) { return r >= 0 && r < seq::kRytmTracks ? page::front().voice[r] : -1; }
// The SRC lock page's names where the Rytm's SRC view has others than P1..P8's: SAMPLER's, whose knobs are other
// parameters, and DSP SAMPLE's knob A, called SMP there (0.5.3 says so on this page too, though the lock is P1's, ENG)
static const Page* drawn_page(int r) {
  static const Page sampler = {"", kSmplMachine, 0, nullptr, {}, {"SMP", "STRT", "END", "PLAY", "TUNE", "FINE", "LOOP", "LEV"}};
  static const Page grain = {"", kSmplMachine, 0, nullptr, {}, {"SMP", "POS", "SIZE", "PLAY", "TUNE", "FINE", "DENS", "LEV"}};
  static const Page dsps = {"", kDspSample, 0, nullptr, {}, {"SMP"}};
  const page::Picture& p = page::front();
  return drawn_machine(r) != kDspSample ? nullptr : !p.sampler ? &dsps : p.grain ? &grain : &sampler;
}
static const char* drawn_label(int, int k, char* b, int cap) { return sniprintf(b, (size_t)cap, "%s", page::front().label[k & 15]), b; }
}  // namespace ui
}  // namespace core

#define view drawn_view
#define note_edit drawn_note_edit
#define note_selected drawn_note_selected
#define note_edit_range drawn_range
#define lock_param drawn_lock_param
#define held_lock drawn_held_lock
#define lock_base drawn_lock_base
#define held_lock_cond drawn_lock_cond
#define pattern_scale drawn_scale
#define pattern_seed drawn_seed
#define seed_offset drawn_seed_offset
#define poly_of drawn_poly
#define stats drawn_stats
#define resolve_for drawn_resolve
#define remote_track_machine drawn_machine
#define remote_track_voice drawn_voice
#define remote_track_page drawn_page
#define voice_label drawn_label
#include "ui/page_seq.cpp"
#undef view

namespace core {
namespace page {
void draw(const struct exb_canvas* c) {
  if (c->width != ui::kW || c->height != ui::kH || c->format != EXB_PIX_BITS(1)) return;   // (a page for this screen only)
  static ui::Canvas page;
  static uint8_t seen[ui::kBytes];
  static uint32_t ms = 0;
  take();
  // Its own limit on how often the playhead moves has been kept by the step already
  // (and so on every page: a second goes by between two pictures)
  ms += 1000;
  if (front().which == kSong) draw_song(page, ms);
  else if (front().which == kFill) draw_fill(page, ms);
  else ui::seq_draw(page, 0, 1, ms);
  rytm_font::preview(page, seen);
  uint8_t* rows = (uint8_t*)c->pixels;
  for (int y = 0; y < ui::kH; ++y)
    for (int x = 0; x < ui::kW; x += 8) {
      uint8_t b = 0;
      for (int k = 0; k < 8; ++k) b = (uint8_t)(b << 1 | (seen[(7 - (y >> 3)) + 8 * (x + k)] >> (y & 7) & 1));
      rows[y * c->stride + x / 8] = b;
    }
}
}  // namespace page
}  // namespace core
