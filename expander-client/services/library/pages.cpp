// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/pages.cpp - see pages.h.
#include "pages.h"

#include <string.h>

#include "../common/box_keys.h"
#include "../common/list_turn.h"
#include "../common/page_codes.h"
#include "../common/rytm_font.h"
#include "../common/library_link.h"
#include "chop_page.h"
#include "lists_page.h"
#include "menu_page.h"
#include "midi_page.h"
#include "msg_box.h"
#include "pair_page.h"
#include "project_page.h"
#include "rec_page.h"
#include "samp_page.h"
#include "scope_page.h"
#include "sedit_page.h"
#include "slots_page.h"
#include "src_page.h"
#include "status_page.h"
#include "ui/page_keys.h"
#ifdef PAGES_LIST
#include PAGES_LIST                          // another service's table in place of kPages (../modulation/page_list.h)
#endif

using namespace core;

namespace {
using pages::Page;

#ifndef PAGES_LIST
// In upstream's order, which LEFT and RIGHT go through. NO goes to the first
const Page* const kPages[] = {&status_page::kSidecar, &status_page::kSystem, &rec_page::kPage, &scope_page::kPage, &samp_page::kSample, &samp_page::kAuto,
                              &slots_page::kPage, &lists_page::kPage, &project_page::kPage, &menu_page::kMenu, &menu_page::kKeys,
                              &pair_page::kPage, &menu_page::kUsb, &midi_page::kPage, &chop_page::kPage, &sedit_page::kPage};
constexpr int kCount = sizeof kPages / sizeof kPages[0];

// Play's and Modulation's pages, which the MENU has a row for
const ui::ExtraPage kPlays[] = {{"SONG"}, {"FILL"}, {"LFO"}, {"MORPH"}, {"INSERT"}, {"MASTER"}, {"ARP"}, {"POLY"}};
constexpr uint8_t kPlaysCode[] = {page_codes::kSong, page_codes::kFill, page_codes::kLfo, page_codes::kMorph,
                                 page_codes::kInsert, page_codes::kMaster, page_codes::kArp, page_codes::kPoly};
constexpr int kPlaysCount = sizeof kPlaysCode;

// Of those, MASTER and SONG have LEFT and RIGHT too, and stand behind USER SLOTS (../common/library_link.h)
constexpr int kAway = 2;
constexpr uint8_t kAwayCode[kAway] = {page_codes::kMaster, page_codes::kSong};
struct Away {
  int inst;                                  // its service, -1 not there
  bool shown;                                // as that said
  int page, n;                               // as it was told
} away[kAway];
#endif

constexpr int kFromMod = 0x3FFF;
constexpr uint8_t kTrigLeds = 0x34;
constexpr uint32_t kRepeatFirst = 400000, kRepeat = 80000, kRepeatEnd = 10000000;   // a key held (upstream's kRepeat*Ms)
constexpr uint32_t kSoonest = 25000;         // between two pictures, whatever is pressed (upstream's kTickMs)

box_keys::Table keys;
uint64_t step_us;
bool open_, func, shortcut;                  // shortcut: a key put the page up, and NO closes it
int over;                                    // the page that one with `leaves` was opened over, -1 none
bool over_shortcut;                          // and its `shortcut`
bool letting_go;                             // the keys held are let go because the page goes
bool leaving;                                // the box was asked to close it: the next time SIDECAR, unless another is asked for
int at;                                      // the page, shown or to be when the box opens it
bool fresh;                                  // it was not the one shown before
bool drawn;                                  // it was, since: drawn_at
uint64_t drawn_at;
bool touched;                                // a key or a turn since the last picture
int masked;                                  // what the last key mask was made from, -1 none
uint8_t lit[16];
bool lit_on;
uint8_t held[32];                            // the keys whose release the page is told of, a bit each
int rep_code;                                // the arrow it was told of that is still down, -1 none
uint64_t rep_since, rep_next;

// ---- the canvas, from the step to draw(): two and the newest whole one, handed over by one exchange a side
ui::Canvas canvas[3];
int back = 0, front = 1;                     // the step's, draw()'s
int middle = 2;                              // the third; kNew: draw() has not had it
constexpr int kNew = 4;
bool any, owed;                              // one was handed over since the page opened; the runtime was not asked for draw() yet
ui::Canvas last;                             // it

const ui::ExtraPage& now_x() { return *kPages[at]->x; }
bool neighbours(const Page& p) { return p.turn != nullptr; }
bool alone(const ui::ExtraPage& x) { return x.off_ring || sc_streq(x.title, "POOL"); }   // (page_keys.h: only its key opens it)
bool here(int i) { return !kPages[i]->x->shown || kPages[i]->x->shown(); }
int find(const char* title) {
  for (int i = 0; i < kCount; ++i)
    if (!strcmp(kPages[i]->x->title, title)) return i;
  return -1;
}
#ifdef PAGES_LIST
int place_page = 0, place_n = 1;
// The title bar's dots: as LIBRARY said, or none
void place(int* page, int* n) {
  *page = 0, *n = 1;
  if (neighbours(*kPages[at])) *page = place_page, *n = place_n;
}
#else
// The ring as it is now, in upstream's order: the numbers of kPages, and kCount + the number of one of kAway's. `cur` counts
// as there. Returns how many, and where cur stands
bool away_here(int k) {
  if (away[k].inst < 0) return false;
  if (away[k].shown || kAwayCode[k] != page_codes::kMaster) return away[k].shown;
  for (int v = 0; v < 8; ++v)                // upstream's: with a machine of Sidecar's on any track, MASTER has something to do
    if (status_page::plays(v)) return true;
  return false;
}
int around(int cur, uint8_t* ring, int* where) {
  int n = 0;
  const auto add = [&](int i) {
    if (i == cur) *where = n;
    ring[n++] = (uint8_t)i;
  };
  for (int i = 0; i < kCount; ++i) {
    if (!alone(*kPages[i]->x) && (i == cur || here(i))) add(i);
    for (int k = 0; k < kAway && kPages[i] == &slots_page::kPage; ++k)
      if (kCount + k == cur || away_here(k)) add(kCount + k);
  }
  return n;
}
// Its place among the ring's pages, and how many those are, for the title bar's dots. A page off the ring has none, as upstream's
void place(int* page, int* n) {
  uint8_t ring[kCount + kAway];
  *page = 0, *n = 1;
  if (!alone(now_x())) *n = around(at, ring, page);
}
#endif

void release() {
  const ui::ExtraPage& x = now_x();
  letting_go = true;                         // (CHOP's editor: UP and a page's key is no tap of UP)
  for (int c = 0; c < 256; ++c)
    if (held[c >> 3] >> (c & 7) & 1 && x.key_up) x.key_up(c);
  letting_go = false;
  memset(held, 0, sizeof held);
  rep_code = -1;
}
void go(int i, bool by_key) {
  shortcut = by_key, leaving = false;
  if (i == at) return;
  if (open_) {
    release();
    if (kPages[at]->left) kPages[at]->left();
  }
  at = i, fresh = open_;
  if (open_ && kPages[at]->opened) kPages[at]->opened();
}
void out() {                                  // NO's way
  if (shortcut || at == 0) ui::remote_request(false);
  else go(0, false);
}
bool back_over() {                           // to the page this one was opened over
  const int i = over;
  over = -1;
  if (!kPages[at]->leaves || i < 0 || !here(i)) return false;
  return go(i, over_shortcut), true;
}
#ifdef PAGES_LIST
void ring(int) {}
#else
bool tell(int k, uint8_t op) {
  const uint8_t m[3] = {'P', 'R', op};
  return away[k].inst >= 0 && exb_send(away[k].inst, EXB_EV_MSG, 0, 0, m, sizeof m, 0) >= 0;
}
int beside(int cur, int dir) {
  uint8_t ring[kCount + kAway];
  int where = 0;
  const int n = around(cur, ring, &where);
  return ring[(where + dir + n) % n];
}
// To MASTER or SONG: it comes up over this one, which then is SIDECAR, for its NO
void ring(int dir) {
  const int i = beside(at, dir);
  if (i < kCount) return go(i, false);
  if (tell(i - kCount, library_link::kOpen)) leaving = true, over = -1;
}
// From one of them: the next page opens first, then that one is closed under it
void ring_from(int k, int dir) {
  const int i = beside(kCount + k, dir);
  if (i == kCount + k) return;
  go(i < kCount ? i : 0, false), over = -1;
  ui::remote_request(true);
  if (i >= kCount) tell(i - kCount, library_link::kOpen), leaving = true;
  tell(k, library_link::kClose);
}
// Once a second, and as they change
void places() {
  for (int k = 0; k < kAway; ++k) {
    int inst, count;
    if (exb_part(k ? req::kPlay : req::kModulation, -1, &inst, &count) != 0) inst = -1;
    if (inst != away[k].inst) away[k] = {inst, false, 0, 0};
    uint8_t ring[kCount + kAway];
    int page = 0;
    const int n = around(kCount + k, ring, &page);
    const uint8_t m[5] = {'P', 'R', library_link::kPlace, (uint8_t)page, (uint8_t)n};
    if (inst >= 0 && (page != away[k].page || n != away[k].n) && exb_send(inst, EXB_EV_MSG, 0, 0, m, sizeof m, 0) >= 0) away[k].page = page, away[k].n = n;
  }
}
#endif

// The keys the page takes: upstream's catch mask (send_mask). FUNC comes too, for a turn's
void mask() {
  const ui::ExtraPage& x = now_x();
  const uint16_t trigs = x.trigs_now ? x.trigs_now() : 0;
  const uint8_t encs = x.encs_now ? x.encs_now() : x.encs;
  const bool updown = !alone(x) || neighbours(*kPages[at]) || x.updown;
  const int want = trigs | encs << 16 | updown << 24;
  if (want == masked) return;
  uint8_t m[box_keys::kKeys / 8] = {};
  for (int k = 0; k < box_keys::kKeys; ++k) {
    const int c = keys.code[k];
    const bool on = c == box_keys::kNone                          ? false
                    : c < 16                                      ? trigs >> c & 1
                    : c >= box_keys::kPush && c <= box_keys::kPush + 8 ? c < box_keys::kPush + 8 && encs >> (c - box_keys::kPush) & 1
                    : c == box_keys::kUp || c == box_keys::kUp + 1 ? updown
                                                                  : true;
    if (on) m[k >> 3] |= (uint8_t)(1u << (k & 7));
  }
  if (exb_keys(m, sizeof m, 1) == 0) masked = want;
}
void leds(bool on) {
  uint8_t b[3 + 16] = {kTrigLeds, 1, 1};
  if (on && now_x().leds_now && now_x().leds_now(b + 3)) {
    if ((!lit_on || memcmp(lit, b + 3, 16)) && exb_tell(b, sizeof b) == 0) memcpy(lit, b + 3, 16), lit_on = true;
  } else if (lit_on) {
    b[2] = 0;
    if (exb_tell(b, 3) == 0) lit_on = false;
  }
}

void press(int code) {
  const int was = at;
  const ui::ExtraPage& x = now_x();
  if (x.key && x.key(code)) {
    if (at != was || !open_) return;
    if (kPages[at]->leaves && !here(at)) return back_over() ? (void)0 : out();
    if (x.key_up) held[code >> 3] |= (uint8_t)(1u << (code & 7));
    const bool arrow = code == box_keys::kUp || code == box_keys::kUp + 1;
    if (code == box_keys::kRight || code == box_keys::kRight - 1 || (arrow && x.updown && !x.key_up)) rep_code = code, rep_since = step_us, rep_next = step_us + kRepeatFirst;
    return;
  }
  const bool next = code == box_keys::kRight || code == box_keys::kUp + 1 || code == box_keys::kPage;   // (UP is Sidecar's key)
  if (next || code == box_keys::kRight - 1) {
    if (neighbours(*kPages[at])) kPages[at]->turn(next ? 1 : -1);
    else if (!alone(x)) ring(next ? 1 : -1);
  } else if (code == box_keys::kNo) {
    if (!back_over()) out();
  }
}
void key(int code, bool down) {
  if (code == box_keys::kFunc) func = down;
  touched = true;
  if (code == rep_code || down) rep_code = -1;
  if (down) return press(code);
  if (held[code >> 3] >> (code & 7) & 1) {
    held[code >> 3] &= (uint8_t)~(1u << (code & 7));
    if (now_x().key_up) now_x().key_up(code);
  }
}
void repeat() {
  if (rep_code < 0 || step_us < rep_next) return;
  const int was = at;
  if (step_us - rep_since >= kRepeatEnd || !now_x().key(rep_code) || at != was) return (void)(rep_code = -1);
  rep_next = step_us + kRepeat, touched = true;
}

void hand_over() {
  const ui::Canvas& c = canvas[back];
  if (!any || memcmp(c.fb, last.fb, sizeof c.fb) || memcmp((const void*)c.txt, (const void*)last.txt, sizeof c.txt)) {
    memcpy(last.fb, c.fb, sizeof c.fb), memcpy((void*)last.txt, (const void*)c.txt, sizeof c.txt);
    back = __atomic_exchange_n(&middle, back | kNew, __ATOMIC_ACQ_REL) & 3;
    any = owed = true;
  }
  if (owed) owed = exb_page_dirty() != 0;    // (after the exchange: draw() may run at once)
}

// ---- the picture over the Rytm's SRC page (src_page.h), on the glass in a page's place. The box tells of it as of a page that
// is up, so what comes up is this if the mod has said so and no page was asked for
#ifndef PAGES_LIST
bool glass;                                  // what this service draws is up, a page or the picture
bool asked;                                  // exb_page(1), and neither closed nor covered since
constexpr uint64_t kSecond = 1000000;
uint64_t second;                             // places() and the warnings were last looked at
bool pic_glass, pic_fresh;                   // the picture is what is up; and it was not at the last step
bool picture_up() {
  const bool it = (src_page::on() || msg_box::on()) && !asked;
  if (it) pic_glass = pic_fresh = true;
  return it;
}
void picture(uint64_t now) {
  if (msg_box::moved()) pic_fresh = true;    // (SRC's whole again after it)
  if (msg_box::on() && pic_glass && !open_) {
    if (pic_fresh) msg_box::draw(canvas[back]), hand_over(), pic_fresh = false;
    else if (owed) owed = exb_page_dirty() != 0;
    return;
  }
  if (!src_page::on() || !pic_glass || open_) return;
  if (!pic_fresh && now - drawn_at < src_page::due(now)) return;
  if (src_page::draw(canvas[back], now, pic_fresh)) hand_over();
  else if (owed) owed = exb_page_dirty() != 0;
  drawn_at = now, pic_fresh = false;
}

// ---- the map of the shortcuts while UP is held alone (upstream's keys_map; the mod says when: ../../box/up_map.c). Over an open
// page that one is only put aside, and comes back as it was; a page that UP scrolls keeps UP
int under = -1;                              // that page, -1 none
bool under_shortcut;
void up_map(bool on) {
  if (!on) {
    const bool shows = open_ && ui::keys_map_on() && kPages[at] == &menu_page::kKeys;
    if (under >= 0) {
      if (ui::keys_map_over(false) && here(under)) at = under, shortcut = under_shortcut, fresh = touched = true;
      else if (shows) out();                 // (the page under it has gone meanwhile)
      under = -1;
    } else if (ui::keys_map_on()) {
      ui::keys_map_drop();
      if (shows) ui::remote_request(false);
      else if (!open_) at = 0, shortcut = asked = false, exb_page(0);   // (let go before the box opened it)
    }
    return;
  }
  if (under >= 0 || ui::keys_map_on()) return;
  if (!open_) return ui::keys_map(true);
  const ui::ExtraPage& x = now_x();
  if (x.updown && !x.key_up) return;
  release();
  under = at, under_shortcut = shortcut;
  ui::keys_map_over(true);
  rep_code = -1;
}
#endif
void page_up() {
  if (open_) return;
  open_ = true, drawn = any = false;
  if (kPages[at]->opened) kPages[at]->opened();
}
void page_gone() {                           // covered or closed: what is held is let go
  if (!open_) return;
  release(), leds(false);
  if (kPages[at]->left) kPages[at]->left();
  open_ = func = false, over = -1;
#ifndef PAGES_LIST
  if (under >= 0 || ui::keys_map_on()) ui::keys_map_drop(), under = -1, at = 0, shortcut = false;
#endif
  if (leaving) at = 0, shortcut = leaving = false;
}
}  // namespace

namespace core {
uint32_t now_ms() { return (uint32_t)(step_us / 1000); }
namespace ui {
bool remote_open() { return open_; }
const char* remote_page_title() { return open_ && !letting_go ? now_x().title : nullptr; }
void remote_request(bool on) {
  if (on == open_) return;
  leaving = !on;
#ifndef PAGES_LIST
  asked = on;
#endif
  exb_page(on);
}
void remote_show_page(const char* title) {
  const int i = find(title);
  for (int k = 0; i < 0 && k < kPlaysCount; ++k) {
    const uint8_t m[3] = {'P', 'O', kPlaysCode[k]};
    if (!strcmp(kPlays[k].title, title)) go(0, false), touched = true, exb_tell(m, sizeof m);
  }
  if (i < 0) return;
  if (!open_) over = -1;
  else if (i != at && kPages[i]->leaves) over = sc_streq(now_x().title, "MENU") ? -1 : at, over_shortcut = shortcut;
  go(i, i != 0 && !(open_ && sc_streq(now_x().title, "MENU")) && !sc_streq(title, "MENU"));   // (from the MENU, NO goes to SIDECAR)
  touched = true;
  remote_request(true);
}
int extra_pages() { return kCount + kPlaysCount; }
const ExtraPage& extra_page(int i) { return i < kCount ? *kPages[i]->x : kPlays[i - kCount]; }
bool extra_for_box(const char* title) {
  for (int i = 0; i < extra_pages(); ++i)
    if (!strcmp(extra_page(i).title, title)) return true;
  return false;
}
void fill_page_open(int) { remote_show_page("FILL"); }
}  // namespace ui
}  // namespace core

namespace pages {
const Page* shown() { return open_ ? kPages[at] : nullptr; }

bool is_at(const char* title) { return !strcmp(now_x().title, title); }
void changed() { touched = true; }

void begin() {
  open_ = func = shortcut = leaving = letting_go = owed = fresh = drawn = touched = lit_on = any = false;
#ifndef PAGES_LIST
  asked = glass = pic_glass = pic_fresh = false;
  for (Away& a : away) a = {-1, false, 0, 0};
  second = 0;
#else
  place_page = 0, place_n = 1;
#endif
  at = 0, masked = rep_code = over = -1, step_us = exb_now();
  memset(held, 0, sizeof held);
  keys.reset();
}

bool event(const struct exb_event& e) {
  switch (e.type) {
    case EXB_EV_PAGE:
#ifndef PAGES_LIST
      glass = e.b != 0;
      if (!e.b) pic_glass = false, asked = asked && !open_;   // (a page asked for while the picture shows is to come yet)
      else if (picture_up()) return true;
#endif
      if (e.b) page_up();
      else page_gone();
      return true;
    case EXB_EV_KEY:
      if (open_ && e.a < (uint32_t)box_keys::kKeys && keys.code[e.a] != box_keys::kNone) key(keys.code[e.a], e.b != 0);
      return true;
    case EXB_EV_ENCODER: {
      const ui::ExtraPage& x = now_x();
      if (open_ && x.enc && e.a < 8 && (x.encs_now ? x.encs_now() : x.encs) >> e.a & 1) x.enc((int)e.a, (int)(int32_t)e.b, func), touched = true;
      return true;
    }
    default:
      return false;
  }
}

#ifdef PAGES_LIST
void placed(int page, int n) { place_page = page, place_n = n, touched = true; }
#else
void placed(int, int) {}
const char* name_of(uint8_t code) {
  for (int k = 0; k < kPlaysCount; ++k)
    if (kPlaysCode[k] == code) return kPlays[k].title;
  return "SEQ";
}
static bool from_away(uint16_t who, const uint8_t* d, uint32_t n) {
  if (n < 4 || d[0] != 'K' || (d[1] != 'S' && d[1] != 'R')) return false;
  for (int k = 0; k < kAway; ++k)
    if (d[2] == kAwayCode[k]) {
      if (away[k].inst != who) away[k] = {who, false, 0, 0};
      if (d[1] == 'S') away[k].shown = d[3], places(), touched = true;
      else ring_from(k, d[3] ? 1 : -1);
    }
  return true;
}
#endif

bool msg(uint16_t who, const uint8_t* d, uint32_t n) {
#ifndef PAGES_LIST
  if (who != kFromMod) return from_away(who, d, n);
#else
  if (who != kFromMod) return false;
#endif
  if (n >= 3 && d[0] == 'P' && d[1] == 'O') {
    for (int i = 0; i < kCount; ++i)
      if (d[2] && kPages[i]->code == d[2]) {
#ifndef PAGES_LIST
        if (!here(i)) {
          msg_box::not_here(d[2]);
          break;
        }
#endif
        if (open_ && i == at && !strcmp(kPages[i]->x->title, "SAMPLE")) ui::remote_show_page("AUTO");   // (upstream's: its keys again)
        else if (open_ && i == at) ui::remote_request(false);
        else ui::remote_show_page(kPages[i]->x->title);
        break;
      }
    return true;
  }
#ifndef PAGES_LIST
  if (n >= 3 && d[0] == 'P' && d[1] == 'M') return up_map(d[2] != 0), true;
#endif
  if (n < 2 || d[0] != rytm_font::kOp || d[1] != 1) return false;
  if (rytm_font::take(d + 2, (int)n - 2)) any = false, touched = true;   // the page again, in it
  return true;
}

void step(uint64_t now) {
  step_us = now;
#ifndef PAGES_LIST
  if (!second || now - second >= kSecond) second = now, places(), msg_box::step(status_page::board());
#endif
  if (keys.reading()) keys.read();
  else mask();
#ifndef PAGES_LIST
  if (src_page::begun()) {                   // (the mod says it only while no page is up; the box may not say that one went)
    page_gone(), asked = false, any = false;
    pic_glass = glass, pic_fresh = true;
  }
  if (src_page::taken() && pic_glass) pic_glass = false, page_up();
  src_page::step(now), picture(now);
#endif
  if (!open_) return;
  repeat();
  if (kPages[at]->leaves && kPages[at]->leaves()) back_over() ? (void)0 : out();
  const Page& p = *kPages[at];
  if (p.step) p.step(now);
  if (!open_ || &p != kPages[at]) return;    // (the next step has the other one)
  leds(true);
  if (drawn && now - drawn_at < (fresh || touched ? kSoonest : p.frame)) return;
  int page, n;
  place(&page, &n);
  p.x->draw(canvas[back], page, n, (uint32_t)(now / 1000));
  drawn = true, fresh = touched = false, drawn_at = now;
  hand_over();
}

static uint32_t due_page(uint64_t now) {
  if (keys.reading() || masked < 0) return 10000;
#ifndef PAGES_LIST
  if (!open_ && msg_box::on()) return pic_glass && (pic_fresh || owed) ? 1000 : 1000000;
  if (!open_ && src_page::on()) {
    const uint32_t every = src_page::due(now), gone = (uint32_t)(now - drawn_at);
    return pic_glass && (pic_fresh || gone >= every) ? 1000 : pic_glass ? every - gone : every;
  }
#endif
  if (!open_) return ~0u;
  if (!drawn) return 0;
  const uint32_t every = fresh || touched ? kSoonest : kPages[at]->frame, gone = (uint32_t)(now - drawn_at);
  uint32_t t = gone >= every ? 0 : every - gone;
  if (rep_code >= 0) {
    const uint32_t r = rep_next > now ? (uint32_t)(rep_next - now) : 0;
    if (r < t) t = r;
  }
  return t;
}

uint32_t due(uint64_t now) {
  const uint32_t t = due_page(now);
#ifndef PAGES_LIST
  const uint32_t s = now - second >= kSecond ? 0 : (uint32_t)(second + kSecond - now);
  if (s < t) return s;
#endif
  return t;
}

void draw(const struct exb_canvas* c) {      // beside the steps
  if (!rytm_font::fits(*c)) return;
  if (__atomic_load_n(&middle, __ATOMIC_ACQUIRE) & kNew) front = __atomic_exchange_n(&middle, front, __ATOMIC_ACQ_REL) & 3;
  rytm_font::show(canvas[front], *c);
}
}  // namespace pages
