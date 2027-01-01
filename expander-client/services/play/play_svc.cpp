// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/play_svc.cpp - the Play control service (port plan WP3.2a): the runtime's side of it. Events in, the
// clock, how much a step may do and when the next one comes. README.md has the messages.
//
// Upstream runs its sequencer in the audio program, a block of notes at each block it renders. Here the render
// instances run on their own cores and take events for a frame ahead, so Play stays kAhead frames before their next
// block: each step makes the blocks that are missing and sleeps. A step that comes late costs nothing until it is later
// than kAhead.
#include "exb_desc.h"
#include "hooks.h"
#include "midim/midim.h"
#include "page.h"
#include "play.h"
#include "requests.h"
#include "ui/remote.h"
#include "web.h"
#include "web_view.h"

using namespace core;

namespace {
constexpr uint32_t kStepUs = 55;         // of a step's 100: no new piece of work is begun after this
constexpr uint32_t kJobUs = 15;          // ... and no record after this: packing a full page is the longest piece there is
constexpr uint32_t kPlayUs = 1000;       // the next step while something plays: each pass of the control core
constexpr uint32_t kWatchUs = 10000;     // ... while a tail is watched
constexpr int64_t kLost = 4800;          // 100 ms behind: the time in between is not made up for
constexpr uint32_t kFromBox = 0x7D;      // an EXB_EV_MIDI's device: the box itself (the wire's NOTE_SRC_BOX)
constexpr int kHungry = 8;               // so many steps with no time left over: a piece of SONG's all the same
constexpr int kStampTag = 0x0A;          // the profile's STAMP entry: u16 frames, u16 lead (docs/WIRE.md)

struct Inst {
  uint32_t frames;                       // the box's block
  void* song;                            // SONG's memory
  bool fresh, idle;
};
// The blob has writable globals (upstream's sources keep their state so), so it is loaded once a box and has one
// instance; make() may not write them, the first step does.
int64_t now_frame, next_frame, stamp_lead;
uint64_t step_us;                        // this step's start
uint32_t clk_state, clk_starts, clk_step;
uint64_t clk_frame;
bool clk_seen;
// The sixteenth seq and song were last told of. The box marks one a bar (or as often as it likes) and each may come late;
// upstream has a tick for every one, so those between are counted here, by the box's own spacing of its marks.
constexpr int64_t kMarkWait = 64;        // frames a sixteenth's own mark has before it is counted
struct Marks {
  bool on;
  int64_t step, real;                    // the last one told; the last one the box marked
  double frame, real_frame, per;
  uint32_t tempo;                        // the last mark's: marks with another tempo between them measure neither
} mk;
constexpr int kLine = 160;               // a console line, with its end
web::Page web_page;                      // Sidecar's web page: the console's lines
const char kHello[] = R"({"name":"Play","topics":["seq","seqpos"],"commands":["seq","seqed","arp","midim","song"],"paths":[],"sections":["/seq"]})";
int hungry;                              // steps since SONG's card work had its turn

bool time_left(uint32_t us) { return exb_now() - step_us < us; }

void say_mark(int64_t step, double frame) {
  mk.step = step, mk.frame = frame;
  seq::mark(step, (int64_t)(frame + 0.5)), song::mark(step, (int64_t)(frame + 0.5));
}
void marked(int64_t step, int64_t frame, uint32_t tempo) {
  mk.per = tempo ? 48000.0 * 60 * 10 / 4 / tempo : 0;
  if (mk.on && step > mk.real && tempo == mk.tempo) {
    double m = ((double)frame - mk.real_frame) / (double)(step - mk.real);
    if (m > mk.per * 0.998 && m < mk.per * 1.002) mk.per = m;    // the tempo comes in tenths of a BPM
  }
  mk.tempo = tempo;
  bool late = mk.on && step < mk.step && step > mk.real;   // later ones were counted meanwhile: the newest, by this one
  mk.on = true, mk.real = step, mk.real_frame = (double)frame;
  if (late) say_mark(mk.step, (double)frame + (double)(mk.step - step) * mk.per);
  else say_mark(step, (double)frame);
}
void count_marks() {
  while (mk.on && mk.per > 0 && (double)(now_frame - kMarkWait) >= mk.frame + mk.per) say_mark(mk.step + 1, mk.frame + mk.per);
}

void clock_now() {
  struct exb_clock c;
  exb_clock(&c);
  seq::set_bpm(c.tempo / 10.0);
  seq::set_latency_now((int)c.lead);
  song::tempo(c.tempo);
  bool starts = clk_seen && c.starts != clk_starts;
  if (!clk_seen || c.state != clk_state || starts) {
    mk.on = false;
    seq::transport_to(c.state == EXB_PLAY ? seq::kPlay : c.state == EXB_PAUSE ? seq::kPause : seq::kStop, starts);
    song::transport(c.state == EXB_PLAY ? 1 : c.state == EXB_PAUSE ? 2 : 0, starts);
  }
  // A mark is news when it is another than the last one; the clock still holds the last play's after a start
  if (clk_seen ? c.step != clk_step || c.step_frame != clk_frame : c.state == EXB_PLAY) {
    if (c.state == EXB_PLAY) marked(c.step, (int64_t)c.step_frame - stamp_lead, c.tempo);
  } else if (mk.on && c.tempo) mk.per = 48000.0 * 60 * 10 / 4 / c.tempo;   // another tempo: from here on
  clk_state = c.state, clk_starts = c.starts, clk_step = c.step, clk_frame = c.step_frame, clk_seen = true;
}

// A line of upstream's console: the mod's, the web page's or one the touchscreen's keys make
bool line(const uint8_t* b, int n, char* out, int cap) {
  char l[kLine];
  const int k = n < (int)sizeof l - 1 ? n : (int)sizeof l - 1;
  memcpy(l, b, (size_t)k), l[k] = 0;
  return touch::command(l, out, cap) || seq::edit(l, out, cap) || midi::command(l, out, cap) || song::command(l, out, cap);
}

void from_mod(const uint8_t* d, int n) {
  if (n == 5 && d[0] == 0x28 && d[1] == 2) return live::written(d + 2, 3);   // (upstream's reply: 02 where the rest have 01)
  if (n < 2 || d[1] != 1) return;
  const uint8_t* b = d + 2;
  int nb = n - 2;
  switch (d[0]) {
    case 0x2D:
      song::state(b, nb);
      return seq::state(b, nb);
    case 0x33:
      return voice::machines(b, nb);
    case 0x45: {
      if (nb != 3) return;
      uint8_t m[10] = {0xF0, 0x7D, 0x52, 0x54, d[0], 1, b[0], b[1], b[2], 0xF7};
      arp::sysex(m, sizeof m);
      return;
    }
    case 0x43:                           // the MIDI machine's words: <track> <P1..P16, two bytes each>
    case 0x44: {                         // ... and a trig: <track> <note> <velocity> <0 its sequencer, 1 a pad> <P1..P16>
      int at = d[0] == 0x44 ? 4 : 1;
      if (nb < at + 32 || b[0] >= seq::kRytmTracks || !midi::on(b[0])) return;
      if (d[0] == 0x43 && nb > at + 32 && b[at + 32]) return midi::coming(b[0], b + at);
      midi::words(b[0], b + at);
      if (d[0] == 0x44 && !(b[3] && kbd::take_trig(b[0])) && (b[3] || !seq::owns_voice(ui::remote_track_voice(b[0])))) live::trig(b[0], b[1], b[2]);
      return midi::said(b[0], next_frame);
    }
    case 0x3B:
      nb && b[0] ? midi::coming_kit() : midi::kit_switched();
      return arp::kit_changed();
    case 0x35:
      fill::link_lost();
      midi::link_lost(false);
      song::link_lost();
      page::hello();
      live::hello();
      return seq::hello();
    case 0x04:                           // a trig of the box's: <track> <note> <velocity> <0 its sequencer, 1 a pad>
      if (nb < 4 || b[0] >= seq::kRytmTracks || !b[2] || midi::on(b[0])) return;   // (the MIDI machine's is the 44)
      if (b[3] && kbd::take_trig(b[0])) return;
      live::struck(b[0], b[1]);
      if (!b[3] && seq::owns_voice(ui::remote_track_voice(b[0]))) return;   // its own trig makes no note on a track Play plays
      return live::trig(b[0], b[1], b[2]);
    case 0x11:
      if (nb >= 1 && !kbd::take_trig_off(b[0])) live::trig_off(b[0]);
      return;
    case 0x10:                           // a pad's or key's note: <track> <note> <velocity, 0 off>
      if (nb >= 3 && !(b[2] ? kbd::take_trig(b[0]) : kbd::take_trig_off(b[0]))) live::note(b[0], b[2] != 0, b[1], b[2]);
      return;
    case kEditLine: {
      uint8_t out[2 + 200] = {kEditLine, 1};
      if (!line(b, nb, (char*)out + 2, sizeof out - 2)) return;
      tell(out, 2 + (int)strlen((char*)out + 2));
      return;
    }
    case kFillJob:
      return fill::request(b, nb);
    case kSong:
      return song::message(b, nb);
    default:
      page::from_mod(d[0], b, nb);
      return;
  }
}

void from_display(const uint8_t* d, int n) {
  if (n < 2 || d[1] != 1) return;
  if (d[0] != kEditLine) return touch::message(d, n);
  char out[200] = "";
  if (line(d + 2, n - 2, out, sizeof out) && out[0]) core::log("%.120s", out);
}

// The web page's console (../../web/README.md, "The channel"): the answer goes to the log
void from_page(const web::Msg& m) {
  if (m.kind == web::kQuery) return (void)web_page.result(m, 404, "Play has no such path");
  if (web_view::take(m) || m.kind != web::kCommand) return;
  if (m.n >= kLine) return (void)web_page.result(m, 413, "the line is too long");
  char out[400] = "";
  if (!line((const uint8_t*)m.text, m.n, out, sizeof out)) return (void)web_page.result(m, 400, "not a command of Play's");
  if (out[0]) web::log(out, (int)strlen(out));
  web_page.result(m, 200, "");
}

// Library's, for a project bundle: 'B' 'S' saves what is edited now, answered with what is still to come (1: edits, 2: a
// song take that is being recorded); 'B' 'R' reads the project's records and songs again, which Library wrote
bool from_library(int who, const uint8_t* d, int n) {
  if (n == 3 && d[0] == 'V' && d[1] == 'P') {   // what it plays on a track, for the picture over SRC (../common/look.h)
    uint8_t m[3 + 16] = {'V', 'P', d[2]};
    if (d[2] < seq::kRytmTracks) exb_send(who, EXB_EV_MSG, 0, 0, m, 3 + live::view(d[2], m + 3), 0);
    return true;
  }
  if (n != 2 || d[0] != 'B') return false;
  if (d[1] == 'S') {
    const uint8_t m[3] = {'B', 'S', (uint8_t)(!seq::save_all_now() | song::recording() << 1)};
    exb_send(who, EXB_EV_MSG, 0, 0, m, sizeof m, 0);
  } else if (d[1] == 'R') {
    seq::project(), song::list_again();
  }
  return true;
}
void event(const struct exb_event& e) {
  if (page::event(e)) return;
  if (web::Msg m; e.type == EXB_EV_WEB) {
    web_view::event(e);
    if (web_page.take(e, &m)) from_page(m);
    return;
  }
  switch (e.type) {
    case EXB_EV_MSG:
      if (e.a == 0x3FFF) from_mod((const uint8_t*)e.data, (int)e.n);
      else if (midi::modulated((int)e.a, (const uint8_t*)e.data, (int)e.n)) return;
      else if (touch::from(e.a)) from_display((const uint8_t*)e.data, (int)e.n);
      else if (page::from_library((int)e.a, (const uint8_t*)e.data, (int)e.n)) return;
      else if (!from_library((int)e.a, (const uint8_t*)e.data, (int)e.n) && !um::message((int)e.a, (const uint8_t*)e.data, (int)e.n)) pools::message((const uint8_t*)e.data, (int)e.n);
      return;
    case EXB_EV_CLOCK:
      return clock_now();
    case EXB_EV_GRANT:
      pools::grants(), midi::grants(), page::grants();
      voice::grants();
      return um::grants();
    case EXB_EV_PROJECT:
      fill::project();
      return seq::project();
    case EXB_EV_BOX_SYSEX:
      fill::answer((const uint8_t*)e.data, (int)e.n);
      return song::sysex((const uint8_t*)e.data, (int)e.n);
    case EXB_EV_MIDI:                    // the mod's note route from the box's own port, and the core's from the keyboards
      if ((e.b & 0xFF) >= 0xF8) return midi::realtime(e.b & 0xFF);
      (e.b >> 24 == kFromBox) ? song::midi(e.b & 0xFF, e.b >> 8 & 127, e.b >> 16 & 127)
                              : kbd::midi((int)(e.b >> 24), e.b & 0xFF, e.b >> 8 & 127, e.b >> 16 & 127);
      return;
    case EXB_EV_DONE:
      return song::done(e.a, (int)e.b, (int)e.n);
    case EXB_EV_LIVE: {
      struct exb_live lv;
      if (exb_live(&lv) == 0) seq::live_item(lv.pattern == kNoItem ? -1 : lv.pattern);
      return;
    }
    case EXB_EV_RESET:
      arp::link_lost(), live::reset(), kbd::stop(), voice::release_all(), midi::link_lost(true), fill::link_lost(), song::link_lost();
      return;
    default:
      return;
  }
}

void begin(void* song_mem) {
  uint8_t p[4];
  stamp_lead = exb_profile(kStampTag, 0, p, sizeof p) >= 4 ? p[2] | p[3] << 8 : 0;
  clk_seen = mk.on = false;
  midi::reset(), voice::reset(), arp::reset(), seq::reset(), live::reset(), kbd::reset(), fill::reset(), song::begin(song_mem), page::begin();
  pools::reset(), pools::grants(), um::reset(), um::grants(), midi::grants(), touch::reset();
  hungry = 0;
  web_page.init(req::kPlay, kHello), web_view::begin(&web_page);
  voice::grants(), seq::project(), clock_now();
}

uint32_t soonest(uint32_t a, uint32_t b) { return !a || (b && b < a) ? b : a; }

void* make(const struct exb_make* m) {
  Inst* i = (Inst*)exb_alloc(sizeof(Inst));
  if (!i || !(i->song = exb_alloc(song::kBytes))) return nullptr;
  i->frames = m->frames_max, i->fresh = true;
  return i;
}

void step(void* inst, const struct exb_step* s) {
  Inst* i = (Inst*)inst;
  step_us = s->now_us, now_frame = (int64_t)s->frame, next_frame = now_frame + i->frames;
  bool idle = i->idle;
  if (i->fresh) i->fresh = false, idle = true, begin(i->song);
  if (idle || (int64_t)seq::frames() < next_frame - kLost) seq::rewind();
  voice::at(next_frame);
  song::stepped(now_ms());
  count_marks();
  for (uint32_t k = 0; k < s->n_events; ++k) event(s->events[k]);
  uint32_t ms = now_ms();
  live::tick(ms);
  kbd::tick(ms);
  seq::tick(ms);
  page::tick(ms);
  // At least one block a step, however slow it has been so far; while the pattern to play is still being read there are
  // none to make, and a record goes first
  if (seq::work())
    for (bool first = true; seq::behind() && (first || time_left(kStepUs)); first = false) seq::pre_block();
  midi::tick(ms);
  fill::tick(ms);
  pools::tick(ms), um::tick(ms);
  song::tick(ms);
  bool jobs = true;
  if (!seq::behind() || seq::waiting())
    while (time_left(kJobUs) && (jobs = seq::jobs())) {}
  if (++hungry > kHungry || time_left(kJobUs))
    do hungry = 0;
    while (song::idle() && time_left(kJobUs));
  touch::tick(ms, time_left);
  web_view::step(ms, time_left);
  web_page.pump();                       // (before the wakes below: there is one)
  i->idle = !seq::work() && !live::open() && !kbd::open() && !midi::work();
  if (seq::work() && (seq::behind() || jobs)) exb_wake(0);
  else if (!i->idle) exb_wake(kPlayUs);
  else {
    uint32_t us = soonest(soonest(fill::wake_us(), song::wake_us()), soonest(touch::wake_us(), web_view::wake_us(ms)));
    if ((seq::watch() || page::busy() || pools::busy() || um::busy()) && (!us || us > kWatchUs)) us = kWatchUs;
    if (web_page.busy() && (!us || us > web::kAgainUs)) us = web::kAgainUs;
    if (us) exb_wake(us);
  }
}

void draw(void*, const struct exb_canvas* c) { page::draw(c); }   // beside the steps (page.h)

const struct exb_control control = {EXB_IF, nullptr, make, step, draw, nullptr};
}  // namespace

namespace core {
int64_t stream_next() { return next_frame; }
int64_t stream_now() { return now_frame; }
uint32_t now_us() { return (uint32_t)exb_now(); }
uint32_t now_ms() { return (uint32_t)(step_us / 1000); }
void tell(const uint8_t* m, int n) { exb_tell(m, n); }
// A kit or pattern written back goes behind its number and checksum for the mod: the Rytm's core would take it for another
// project's and drop what the mods keep with the kit, its sounds or the pattern it replaces
bool stock_out(const uint8_t* m, int n) {
  if (n > 15 && m[0] == 0xF0 && m[1] == 0 && (m[6] == 0x54 || m[6] == 0x58 || m[6] == 0x5A)) {
    const uint8_t t[7] = {kSong, 1, kDumpBack, m[6], m[9], m[n - 5], m[n - 4]};
    if (exb_tell(t, sizeof t) < 0) return false;
  }
  return exb_box_midi(m, n) == 0;
}
void to_rytm(const uint8_t* m, int n) {
  if (n < 1 || m[0] != 0xF0 || m[1] != 0x7D) return to_box(m, n);   // the box's own OS's (fill.cpp)
  if (n <= 5) return;
  int r = exb_tell(m + 4, n - 5);        // F0 7D 52 54 <cmd> ... F7: the mod's frame has its own ends
  if (r < 0 && m[4] == midim::kDinCmd) midi::refused();
}
void log(const char* fmt, ...) {
  char b[128];
  va_list ap;
  va_start(ap, fmt);
  vsniprintf(b, sizeof b, fmt, ap);
  va_end(ap);
  exb_log(b);
}
}  // namespace core

EXB_DESC = {.name = "PLAY", .version = 1, .kind = EXB_KIND_CONTROL, .queue = 64, .inst_bytes = 256 + song::kBytes};
EXB_ENTRY { return &control; }
