// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/page_svc.cpp - the pages' place on the box: which one shows, its keys and encoders, when it is drawn. In
// place of upstream core/ui/remote.cpp (sidecar-firmware ace19d7), whose keys, catch mask and page requests it follows.
#include <string.h>

#include "box_keys.h"
#include "exb.h"
#include "library_link.h"
#include "page.h"
#include "page_codes.h"
#include "rytm_font.h"
#include "ui/extra.h"
#include "ui/remote.h"

using namespace core;

namespace {
using box_keys::kDown;
using box_keys::kFunc;
using box_keys::kKeys;
using box_keys::kNo;
using box_keys::kPage;
using box_keys::kRight;
using box_keys::kUp;
constexpr uint8_t kTrigLeds = 0x34;          // to the mod: the trig keys' LEDs
constexpr int kPolyOf = 0x20;                // 30 <20 + track>: POLY CONFIG, from the box's track menu (upstream's kPagePoly)

box_keys::Table keys;
bool open_ = false, all = false, func = false, up = false;
const ui::ExtraPage* over = nullptr;         // the page that shows, or is asked for; null the SEQ page, whose keys are seq's
uint8_t lit[16];                             // the LEDs a page other than SEQ has set
bool lit_on = false;
uint32_t ticks = 0;
int selected = -1;                           // the track selected on the box, as it said last
uint32_t moves = 0;                          // and how often that has changed
library_link::Link library;
int place_page = 0, place_n = 1;             // SONG's, as LIBRARY said
int wanted = -1;                             // what the last key mask was made from

// The keys the page takes now. YES, UP and DOWN are the box's own but while the page asks for them (seq.h); so are the
// trig keys and DATA on a track that is no poly track. FUNC works on both sides. Another page names its trig keys, and
// has the rest: of the encoders' pushes those it turns (all nine if it says none), FUNC only if it is FILL or POLY CONFIG, and
// neither UP nor DOWN if it stands alone and does not ask for them
bool takes(int code) {
  if (code == kFunc) return over == &ui::kFillPage || over == &ui::kPolyPage;
  return (code != kUp && code != kDown) || !over->off_ring || over->updown;
}
bool turns(int e) { return !over->encs || over->encs >> e & 1; }
void mask() {
  if (over) {
    const int t = over->trigs_now ? over->trigs_now() : 0;
    if (wanted == (t | 1 << 16)) return;
    uint8_t m[kKeys / 8] = {};
    for (int k = 0; k < kKeys; ++k) {
      const int c = keys.code[k];
      if (c != 0xFF && (c < 0x10 ? t >> c & 1 : c >= 0x70 && c <= 0x78 ? turns(c - 0x70) : takes(c))) m[k >> 3] |= (uint8_t)(1u << (k & 7));
    }
    if (exb_keys(m, sizeof m, 1) == 0) wanted = t | 1 << 16;
    return;
  }
  const bool data = seq::data_wanted(), yes = seq::yes_wanted(), updown = seq::updown_wanted(), trigs = seq::shown_poly();
  const int want = data | yes << 1 | updown << 2 | trigs << 3;
  if (want == wanted) return;
  uint8_t m[kKeys / 8] = {};
  for (int k = 0; k < kKeys; ++k) {
    const int c = keys.code[k];
    const bool on = c == 0xFF ? false : c < 0x10 ? trigs : c == 0x44 ? yes : c == 0x42 || c == 0x43 ? updown : c == 0x78 ? data : true;
    if (on) m[k >> 3] |= (uint8_t)(1u << (k & 7));
  }
  if (exb_keys(m, sizeof m, 1) == 0) wanted = want;
}

void leds_off() {
  const uint8_t b[] = {kTrigLeds, 1, 0};
  if (lit_on) tell(b, sizeof b);
  lit_on = false;
}
void show(const ui::ExtraPage* x) {
  if (x != over) {
    if (func) func = false, seq::ui_key(kFunc, false, false);   // (its release may not come to the next page)
    leds_off(), over = x, wanted = -1, all = true;
    if (x != &ui::kPolyPage) ui::poly_page_closed();
  }
  ui::remote_request(true);
}
void open_poly(int track, bool from_menu) {   // -1: the one selected on the box
  show(&ui::kPolyPage);
  ui::poly_page_open(track, from_menu);
}
// UP + RIGHT on an open page is FILL, as it is on the box's own screen (49 01 16). FILL's own closes it: it is told of UP,
// which may have gone down before it opened
bool up_right() {
  if (!up) return false;
  if (over == &ui::kFillPage) return over->key(kUp), false;
  return page::open_fill(), true;
}
void leds() {
  uint8_t b[3 + 16] = {kTrigLeds, 1, 1};
  if (!over->leds_now || !over->leds_now(b + 3) || (lit_on && !memcmp(lit, b + 3, 16))) return;
  tell(b, sizeof b), memcpy(lit, b + 3, 16), lit_on = true;
}

bool picture(uint32_t ms) {                  // a new one is ready, of the page that shows
  if (!over) return seq::picture(ms, all);
  if (over == &ui::kFillPage) return page::fill_picture(ms, all);
  if (over == &ui::kArpPage) return page::arp_picture(all);
  if (over == &ui::kPolyPage) return page::poly_picture(all);
  page::back().song_page = place_page, page::back().song_pages = place_n;
  return page::song_picture(ms, all);
}

void key(int code, bool down) {
  if (code == kFunc) func = down;
  if (open_ && code == kUp) up = down;
  if (open_ && down && code == kRight && up_right()) return;
  const ui::ExtraPage* x = open_ ? over : nullptr;
  const bool own = x && down && code < 16 && x->trigs_now && (x->trigs_now() >> code & 1);
  if (!own && seq::ui_key(code, down, open_ && !x)) return;
  if (x && !down && x->key_up) x->key_up(code);
  if (x && down && x->key(code)) return;
  if (x == &ui::kSongPage && down && (code == kRight || code == kRight - 1 || code == kDown || code == kPage)) return library.turn(code == kRight - 1 ? -1 : 1);
  if (open_ && down && code == kNo) ui::remote_request(false);   // NO that the page has no use for: out
}
}  // namespace

namespace core {
namespace ui {
bool remote_open() { return open_; }
bool remote_seq() { return open_ && !over; }
void remote_show_seq() { show(nullptr); }
void remote_show_page(const char*) { show(&kFillPage); }
int remote_selected_track(uint32_t* gen) {
  if (gen) *gen = moves;
  return selected;
}
void remote_request(bool open) {
  if (open != open_) exb_page(open);
}
}  // namespace ui

namespace page {
void begin() {
  open_ = func = up = lit_on = false, over = nullptr, wanted = selected = -1;
  keys.reset();
  place_page = 0, place_n = 1, library.begin(page_codes::kSong);
  fill_reset();
}
bool event(const struct exb_event& e) {
  switch (e.type) {
    case EXB_EV_PAGE:
      if (e.b && !open_) open_ = all = true;
      if (!e.b && open_) open_ = func = up = false, leds_off(), seq::page_closed(), ui::poly_page_closed();   // covered or closed: what is held is let go
      return true;
    case EXB_EV_KEY:
      if (open_ && e.a < kKeys && keys.code[e.a] != 0xFF) key(keys.code[e.a], e.b != 0);
      return true;
    case EXB_EV_ENCODER:
      if (open_ && !seq::ui_enc(e.a, (int)(int32_t)e.b, func, !over) && over && turns(e.a)) over->enc(e.a, (int)(int32_t)e.b, func);
      return true;
    default:
      return false;
  }
}
// Upstream's messages: 30 <10 + track> the SEQ page of a track, 30 <20 + track> its POLY CONFIG, 49 01 <page> another page (ARP and
// POLY CONFIG by numbers of the port's, common/page_codes.h), 49 02 <track> the track
// selected on the box (one that says the same again changes nothing), and in seq mode with the page closed 31 <key, two bytes> <down> and 32 <encoder> <turn + 64> <FUNC held>
bool from_mod(int op, const uint8_t* b, int n) {
  switch (op) {
    case 0x30:
      if (n >= 1 && b[0] >= 0x10 && b[0] < 0x10 + seq::kRytmTracks) seq::view_request(b[0] - 0x10), ui::remote_show_seq();
      if (n >= 1 && b[0] >= kPolyOf && b[0] < kPolyOf + seq::kRytmTracks) open_poly(b[0] - kPolyOf, true);
      return true;
    case 0x49:
      if (n >= 2 && b[0] == 1 && b[1] == page_codes::kSong) song::show(), show(&ui::kSongPage);
      if (n >= 2 && b[0] == 1 && b[1] == page_codes::kFill) open_fill();
      if (n >= 2 && b[0] == 1 && b[1] == page_codes::kArp) show(&ui::kArpPage);
      if (n >= 2 && b[0] == 1 && b[1] == page_codes::kPoly) open_poly(-1, false);
      if (n >= 2 && b[0] == 2 && b[1] < seq::kRytmTracks && b[1] != selected) ++moves, seq::selected_track(selected = b[1]);
      if (n >= 2 && b[0] == 3) kbd::mode(b[1] != 0);
      return true;
    case 0x31:
      if (n < 3) return true;
      if (open_ && (b[0] << 7 | b[1]) == kUp) up = b[2] != 0;   // held, for UP + RIGHT: the page's own UP comes as its key
      else key(b[0] << 7 | b[1], b[2] != 0);
      return true;
    case 0x32:
      if (n >= 3) seq::ui_enc(b[0], (int)b[1] - 64, b[2] != 0, open_ && !over);
      return true;
    case rytm_font::kOp:
      if (rytm_font::take(b, n)) all = true;     // the page again, in it
      return true;
    default:
      return false;
  }
}
uint32_t steps() { return ticks; }
void grants() { library.grants(); }
void key_played(int track, bool here) { library.key(track, here); }
bool from_library(int who, const uint8_t* d, int n) {
  if (!library.is(who) || n < 2 || d[0] != 'P') return false;
  if (d[1] == 'I') {
    uint8_t m[2 + seq::kRytmTracks] = {'K', 'I'};
    for (int r = 0; r < seq::kRytmTracks; ++r) m[2 + r] = (uint8_t)voice::sounds(r);
    return library.send(m, sizeof m), true;
  }
  if (d[1] != 'R' || n < 3) return false;
  if (d[2] == library_link::kPlace && n >= 5) {
    if (d[3] != place_page || d[4] != place_n) all = true;
    place_page = d[3], place_n = d[4];
  }
  if (d[2] == library_link::kOpen) song::show(), show(&ui::kSongPage);
  if (d[2] == library_link::kClose && over == &ui::kSongPage) exb_page(0);   // (it may be under LIBRARY's already)
  return true;
}
void hello() { lit_on = false; }
int selected_track() { return selected; }
void tick(uint32_t ms) {
  ++ticks;
  if (keys.reading()) keys.read(), wanted = -1;
  else mask();
  library.shown(song::page_shown()), library.step();
  if (open_ && over) leds();
  if (!open_ || !picture(ms)) return;
  all = false;
  publish();
  exb_page_dirty();
}
bool busy() { return keys.reading() || library.owes() || wanted < 0 || (open_ && over) || seq::page_busy(); }
}  // namespace page
}  // namespace core
