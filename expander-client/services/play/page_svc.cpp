// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/page_svc.cpp - the pages' place on the box: which one shows, its keys and encoders, when it is drawn. In
// place of upstream core/ui/remote.cpp (sidecar-firmware ace19d7), whose keys, catch mask and page requests it follows.
#include <string.h>

#include "exb.h"
#include "page.h"
#include "rytm_font.h"
#include "ui/extra.h"
#include "ui/remote.h"

using namespace core;

namespace {
constexpr int kKeyEntry = 0x07;              // the profile's KEY entries, a key each: u8 code, then its name (docs/WIRE.md)
constexpr int kKeys = 128;
enum : int { kRight = 0x41, kUp = 0x42, kNo = 0x45, kFunc = 0x80 };   // upstream's codes (the OS's)
constexpr uint8_t kTrigLeds = 0x34;          // to the mod: the trig keys' LEDs
constexpr int kCodeSong = 6;                 // a page by its key's code: UP + T6 (upstream's ui/page_keys.h)

struct Name {
  const char* name;
  uint8_t code;
};
// The keys the page may take, by the profile's names. RECORD, PLAY and STOP stay the box's
const Name kNames[] = {
  {"FX", 0x10}, {"TRIG", 0x30}, {"SRC", 0x31}, {"SMPL", 0x32}, {"FLTR", 0x33}, {"AMP", 0x34}, {"LFO", 0x35},
  {"LEFT", 0x40}, {"RIGHT", 0x41}, {"UP", 0x42}, {"DOWN", 0x43}, {"YES", 0x44}, {"NO", 0x45}, {"PUSH LEVEL", 0x78},
  {"FUNC", 0x80}, {"SONG", 0x81}, {"CHAIN", 0x82}, {"PAGE", 0x84}};

int keys_read = 0;                           // how many of the profile's keys are read, kKeys: all
uint8_t code_of[kKeys];                      // the profile's key -> upstream's code, 0xFF not the page's
bool open_ = false, all = false, func = false, up = false;
const ui::ExtraPage* over = nullptr;         // the page that shows, or is asked for; null the SEQ page, whose keys are seq's
uint8_t lit[16];                             // the LEDs a page other than SEQ has set
bool lit_on = false;
uint32_t ticks = 0;
int selected = -1;                           // the track selected on the box, as it said last
int wanted = -1;                             // what the last key mask was made from

int find(const char* s) {
  auto digits = [](const char* p) {
    int n = 0;
    for (; *p >= '0' && *p <= '9'; ++p) n = n * 10 + (*p - '0');
    return *p ? 0 : n;
  };
  if (s[0] == 'T' && s[1] >= '0' && s[1] <= '9') {
    int n = digits(s + 1);
    return n >= 1 && n <= 16 ? n - 1 : 0xFF;
  }
  if (!memcmp(s, "PUSH ", 5) && s[5] >= 'A' && s[5] <= 'H' && !s[6]) return 0x70 + s[5] - 'A';
  for (const Name& n : kNames) {
    int k = 0;
    while (n.name[k] && n.name[k] == s[k]) ++k;
    if (!n.name[k] && !s[k]) return n.code;
  }
  return 0xFF;
}

// The keys the page takes now. YES, UP and DOWN are the box's own but while the page asks for them (seq.h); so are the
// trig keys and DATA on a track that is no poly track. FUNC works on both sides. Another page names its trig keys, and
// has the rest: of the encoders' pushes those it turns (all nine if it says none), and FUNC only if it is FILL
bool turns(int e) { return !over->encs || over->encs >> e & 1; }
void mask() {
  if (over) {
    const int t = over->trigs_now ? over->trigs_now() : 0;
    if (wanted == (t | 1 << 16)) return;
    uint8_t m[kKeys / 8] = {};
    for (int k = 0; k < kKeys; ++k) {
      const int c = code_of[k];
      if (c != 0xFF && (c < 0x10 ? t >> c & 1 : c >= 0x70 && c <= 0x78 ? turns(c - 0x70) : c != kFunc || over == &ui::kFillPage)) m[k >> 3] |= (uint8_t)(1u << (k & 7));
    }
    if (exb_keys(m, sizeof m, 1) == 0) wanted = t | 1 << 16;
    return;
  }
  const bool data = seq::data_wanted(), yes = seq::yes_wanted(), updown = seq::updown_wanted(), trigs = seq::shown_poly();
  const int want = data | yes << 1 | updown << 2 | trigs << 3;
  if (want == wanted) return;
  uint8_t m[kKeys / 8] = {};
  for (int k = 0; k < kKeys; ++k) {
    const int c = code_of[k];
    const bool on = c == 0xFF ? false : c < 0x10 ? trigs : c == 0x44 ? yes : c == 0x42 || c == 0x43 ? updown : c == 0x78 ? data : true;
    if (on) m[k >> 3] |= (uint8_t)(1u << (k & 7));
  }
  if (exb_keys(m, sizeof m, 1) == 0) wanted = want;
}

// The profile's keys, a few a step
void read_keys() {
  for (int n = 0; n < 8 && keys_read < kKeys; ++n) {
    uint8_t b[1 + 20 + 1] = {};
    if (exb_profile(kKeyEntry, keys_read++, b, sizeof b - 1) < 2) keys_read = kKeys;
    else if (b[0] < kKeys) code_of[b[0]] = (uint8_t)find((const char*)b + 1);
  }
  wanted = -1;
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
  }
  ui::remote_request(true);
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

void key(int code, bool down) {
  if (code == kFunc) func = down;
  if (open_ && code == kUp) up = down;
  if (open_ && down && code == kRight && up_right()) return;
  const ui::ExtraPage* x = open_ ? over : nullptr;
  const bool own = x && down && code < 16 && x->trigs_now && (x->trigs_now() >> code & 1);
  if (!own && seq::ui_key(code, down, open_ && !x)) return;
  if (x && !down && x->key_up) x->key_up(code);
  if (x && down && x->key(code)) return;
  if (open_ && down && code == kNo) ui::remote_request(false);   // NO that the page has no use for: out
}
}  // namespace

namespace core {
namespace ui {
bool remote_open() { return open_; }
bool remote_seq() { return open_ && !over; }
void remote_show_seq() { show(nullptr); }
void remote_show_page(const char*) { show(&kFillPage); }
int remote_selected_track(uint32_t*) { return selected; }
void remote_request(bool open) {
  if (open != open_) exb_page(open);
}
}  // namespace ui

namespace page {
void begin() {
  open_ = func = up = lit_on = false, over = nullptr, wanted = selected = -1;
  memset(code_of, 0xFF, sizeof code_of), keys_read = 0;
  fill_reset();
}
bool event(const struct exb_event& e) {
  switch (e.type) {
    case EXB_EV_PAGE:
      if (e.b && !open_) open_ = all = true;
      if (!e.b && open_) open_ = func = up = false, leds_off(), seq::page_closed();   // covered or closed: what is held is let go
      return true;
    case EXB_EV_KEY:
      if (open_ && e.a < kKeys && code_of[e.a] != 0xFF) key(code_of[e.a], e.b != 0);
      return true;
    case EXB_EV_ENCODER:
      if (open_ && !seq::ui_enc(e.a, (int)(int32_t)e.b, func, !over) && over && turns(e.a)) over->enc(e.a, (int)(int32_t)e.b, func);
      return true;
    default:
      return false;
  }
}
// Upstream's messages: 30 <10 + track> the SEQ page of a track, 49 01 <page> another page, 49 02 <track> the track
// selected on the box (one that says the same again changes nothing), and in seq mode with the page closed 31 <key, two bytes> <down> and 32 <encoder> <turn + 64> <FUNC held>
bool from_mod(int op, const uint8_t* b, int n) {
  switch (op) {
    case 0x30:
      if (n >= 1 && b[0] >= 0x10 && b[0] < 0x10 + seq::kRytmTracks) seq::view_request(b[0] - 0x10), ui::remote_show_seq();
      return true;
    case 0x49:
      if (n >= 2 && b[0] == 1 && b[1] == kCodeSong) song::show(), show(&ui::kSongPage);
      if (n >= 2 && b[0] == 1 && b[1] == ui::kPageFill) open_fill();
      if (n >= 2 && b[0] == 2 && b[1] < seq::kRytmTracks && b[1] != selected) seq::selected_track(selected = b[1]);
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
void hello() { lit_on = false; }
int selected_track() { return selected; }
void tick(uint32_t ms) {
  ++ticks;
  if (keys_read < kKeys) read_keys();
  else mask();
  if (open_ && over) leds();
  if (!open_ || !(!over ? seq::picture(ms, all) : over == &ui::kFillPage ? fill_picture(ms, all) : song_picture(ms, all))) return;
  all = false;
  publish();
  exb_page_dirty();
}
bool busy() { return keys_read < kKeys || wanted < 0 || (open_ && over) || seq::page_busy(); }
}  // namespace page
}  // namespace core
