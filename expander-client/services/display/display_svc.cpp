// SPDX-License-Identifier: GPL-3.0-or-later
// services/display/display_svc.cpp - Display, a control service (port plan WP6.2, D13): upstream's touchscreen app on
// the expander's own display. README.md has the design. This is the step's side: messages in and out, Display's own
// settings, when to draw. The pages are drawn in screen.cpp, on the drawing lane.
#include "exb_desc.h"
#include "../common/rec_msg.h"
#include "../common/web.h"
#include "../common/web_json.h"
#include "screen.h"
#include "settings.h"

namespace {

using dpy::Feed;

constexpr uint32_t kViewBytes = 160 * 1024;          // all views, each to a multiple of 64
constexpr uint32_t bytes_of(int f) { return (pipe::kBytes[f] + 63) & ~63u; }
constexpr uint32_t all_bytes(int f = 0) { return f == dpy::kFeeds ? 0 : bytes_of(f) + all_bytes(f + 1); }
static_assert(all_bytes() <= kViewBytes, "kViewBytes");
constexpr uint32_t kImage = 256 * 1024;              // the blob's writable part, kept as it was loaded

constexpr int kBox = 1, kKeySettings = 0x30;         // the record: of the box, not of a project
constexpr uint32_t kFrameMs = 33;                    // LV_DEF_REFR_PERIOD: LVGL reads and draws no more often
constexpr uint32_t kCopyBytes = 40 * 1024;           // views handed on in one step
constexpr int kOwners[] = {req::kPlay, req::kModulation, req::kLibrary};
constexpr int kMod = -1, kSelf = req::kDisplay;

// Whose a console line is, by its name: "seq=step:1:5" is Play's. What no service has is the mod's (the machines'
// values, inserts, the master chain, the box's output).
struct Route { const char* name; int8_t to; };
constexpr Route kRoutes[] = {
    {"seq", req::kPlay},         {"seqed", req::kPlay},      {"song", req::kPlay},
    {"ins", req::kModulation},   {"mfx", req::kModulation},  {"out", req::kModulation},
    {"scene", req::kModulation}, {"xy", req::kModulation},   {"pool", req::kLibrary},
    {"browse", req::kLibrary},   {"preset", req::kLibrary},  {"bundle", req::kLibrary},
    {"chop", req::kLibrary},     {"sedit", req::kLibrary},   {"rec", req::kLibrary},
    {"play", req::kLibrary},     {"loop", req::kLibrary},
    {"vparam", req::kLibrary},   {"voicepick", req::kLibrary},
    {"gr", req::kLibrary},       {"wt", req::kLibrary},      {"msamp", req::kLibrary},
    {"mac", req::kLibrary},
};
int owner(const char* line) {
  const char* e = strchr(line, '=');
  const size_t n = e ? (size_t)(e - line) : strlen(line);
  for (const Route& r : kRoutes)
    if (strlen(r.name) == n && strncmp(line, r.name, n) == 0) return r.to;
  return kMod;
}

// Sidecar's web page, Settings > Display: its part of the status is {"screensaver","brightness","display","blank"}
constexpr const char* kNoTopics[] = {""};
constexpr char kHello[] = R"({"name":"Display","topics":[],"commands":["screensaver","brightness"],"paths":[],"sections":["/settings/display"]})";

struct Shared { uint32_t bytes; uint8_t pad[60]; uint8_t image[kImage]; };

struct Display {
  screen::Mem mem;
  pipe::Pipe pipe;
  const Shared* shared;
  uint8_t* view[dpy::kFeeds];         // as its pieces arrive
  uint32_t ready;                     // bit f: whole, to hand on
  pipe::Settings set;
  bool settings_read, settings_save, settings_out, started;
  bool shown, want_draw, drawing;     // the canvas is ours; something to draw; a draw asked for and not over
  uint32_t drawn;                     // pipe.drawn when it was asked for
  uint64_t asked_us, due_us, active_us, looked_us;
  bool blank, swallow;                // the screen saver; the finger that ended it
  dpy::Wants wants;
  int32_t to[3];                      // the owners' handles, -1 none
  uint32_t told;                      // bit i: to[i] has `wants`; bit 31: the mod
  web::Page web;
  web::Topics<1> pages;               // (no topic: which are open)
  char said[2][80];                   // the part of the status; side: the one that went last
  int side;

  bool init(const exb_make* m) {
    shared = (const Shared*)m->shared;
    if (!shared || !shared->bytes || !screen::alloc(&mem)) return false;
    for (int f = 1; f < dpy::kFeeds; ++f) {
      view[f] = (uint8_t*)exb_alloc(bytes_of(f));
      uint8_t* three = (uint8_t*)exb_alloc(bytes_of(f) * 3);
      if (!view[f] || !three) return false;
      pipe.view[f].init(three, bytes_of(f));
      clear(f, 0, pipe::kBytes[f]);
    }
    uint8_t* s = (uint8_t*)exb_alloc(sizeof(pipe::Settings) * 3);
    if (!s) return false;
    pipe.settings.init(s, sizeof(pipe::Settings));
    pipe.playhead = -1, pipe.due = pipe::kNever;
    settings::defaults(&set);
    for (int32_t& h : to) h = -1;
    return true;
  }

  // ---- views in

  void clear(int f, uint32_t at, uint32_t n) {       // back to dpy::defaults
    memset(view[f] + at, 0, n);
    if (f == dpy::kStatus) patch<dpy::Status>(f, at, n);
    if (f == dpy::kPattern) patch<dpy::Pattern>(f, at, n);
  }
  template <class T> void patch(int f, uint32_t at, uint32_t n) {
    T d;
    dpy::defaults(&d);
    memcpy(view[f] + at, (const uint8_t*)&d + at, n);
  }
  const sidecar_seq_view_t& seq() const { return *(const sidecar_seq_view_t*)(const void*)view[dpy::kSeq]; }
  dpy::Status& status() { return *(dpy::Status*)(void*)view[dpy::kStatus]; }

  void piece(const uint8_t* d, int n) {
    if (n < dpy::kHead || !d[2] || d[2] >= dpy::kFeeds) return;
    const int f = d[2], flags = d[3], len = n - dpy::kHead;
    const uint32_t at = d[4] | d[5] << 8, size = pipe::kBytes[f];
    const uint8_t* b = d + dpy::kHead;
    if (flags & dpy::kClear) {
      const uint32_t c = len >= 2 ? b[0] | b[1] << 8 : 0;
      if (at + c <= size) clear(f, at, c);
    } else if (at + (uint32_t)len <= size) {
      memcpy(view[f] + at, b, (size_t)len);
    }
    if (flags & dpy::kCommit) ready |= f == dpy::kSeq ? 1u << f | 1u << dpy::kStatus : 1u << f;
  }

  void own_status() {                                // the fields of the status Display knows itself
#ifdef DISPLAY_TEST
    return;
#endif
    sidecar_ui_status_t& s = status().s;
    s.rytm = 1;                                      // the box is there, or this instance would not be
    s.ui_style = set.style, s.ui_look = set.look, s.ui_contrast = set.contrast;
    s.screensaver = set.saver, s.brightness = set.bright;
    s.touch_hidden = set.touch_hidden, s.touch_cal = set.calibrated != 0;
    struct exb_clock c;
    exb_clock(&c);
    s.transport = c.state == EXB_PLAY ? 1 : c.state == EXB_PAUSE ? 2 : 0;
    s.bpm10 = (int)c.tempo;
    const sidecar_seq_view_t& q = seq();             // the pattern, and the tracks with a sequence of Play's
    s.pattern = q.valid ? q.pattern : -1, s.poly = 0;
    for (int i = 0; q.valid && i < SEQED_TRACKS; ++i)
      if (q.tracks[i] >= 0 && q.tracks[i] < req::kTracks) s.poly |= 1u << recmsg::kVoiceOfTrack[q.tracks[i]];
  }

  void hand_on() {                                   // whole views to the pages, a bounded number of bytes a step
    if (settings_out) {
      memcpy(pipe.settings.back(), &set, sizeof set);
      pipe.settings.publish();
      settings_out = false, want_draw = true;
    }
    for (uint32_t done = 0; ready && done < kCopyBytes;) {
      const uint8_t f = (uint8_t)__builtin_ctz(ready);
      if (f == dpy::kStatus) own_status();
      memcpy(pipe.view[f].back(), view[f], pipe::kBytes[f]);
      pipe.view[f].publish();
      if (pipe.down.room() > 2048) pipe.down.put(pipe::kView, &f, 1);   // (full: draw() looks at all of them)
      done += pipe::kBytes[f];
      ready &= ~(1u << f);
      if ((wants.feeds >> f & 1) || f == dpy::kStatus) want_draw = true;
    }
  }

  // ---- settings

  void changed() {                                   // the settings: the pages', the record's
    settings_out = true;
#ifndef DISPLAY_TEST                                 // (whose first status is upstream's run's)
    ready |= 1u << dpy::kStatus;
#endif
  }
  void read_settings() {
    pipe::Settings s;
    const int n = exb_rec_get(kBox, kKeySettings, &s, sizeof s);
    if (n == -2) return;                             // not in yet: at EXB_EV_PROJECT, or the next look
    settings_read = true;
    if (n == (int)sizeof s && s.version == pipe::Settings::kVersion) set = s, changed();
  }
  bool take_line(const char* l) {                    // false: not one of these
#ifdef DISPLAY_TEST                                  // (the run beside upstream's has the settings in its status)
    pipe::Settings as_was = set;
    if (settings::line(l, &as_was) == settings::kNotMine) return false;
    return exb_log(l), true;
#endif
    const settings::Took t = settings::line(l, &set);
    if (t == settings::kDone) settings_save = settings_read = true, changed();
    if (t == settings::kBad) exb_log("DISPLAY: a setting with a value it does not take");
    return t != settings::kNotMine;
  }

  // ---- the saver and the fingers

  void active(uint64_t now) {
    active_us = now;
    if (blank) set_blank(false);
  }
  void set_blank(bool on) {
    const uint8_t b = on;
    if (pipe.down.put(pipe::kBlank, &b, 1)) blank = on, want_draw = true, exb_panel_blank(on);
  }
  void touch(const exb_event& e, uint64_t now) {
    const bool woke = blank && e.a != 2;
    active(now);
    if (woke) swallow = true;                        // this press only wakes the screen
    if (swallow) {
      if (e.a == 2 && e.n == 0) swallow = false;
      return;
    }
    const pipe::Touch t = {(int16_t)(e.b & 0xFFFF), (int16_t)(e.b >> 16 & 0xFFFF), (uint8_t)e.a, (uint8_t)e.n};
    if (e.a == 1 && pipe.down.room() < 1024) return;   // room for the lifts
    pipe.down.put(pipe::kTouch, &t, sizeof t);
    want_draw = true;
  }

  // ---- out

  void send_line(const char* l, int n) {
    uint8_t m[2 + 256] = {dpy::kLine, 1};
    memcpy(m + 2, l, (size_t)n);
    const int o = owner(l);
    int h = -1, count = 0;
    if (o != kMod && exb_part(o, -1, &h, &count) == 0 && h >= 0) exb_send(h, EXB_EV_MSG, 0, 0, m, n + 2, 0);
    else exb_tell(m, n + 2);                         // the mod's, or its service is not there: the mod may know it
  }
  void send_wants() {
    for (int i = 0; i < 3; ++i) {
      int h = -1, count = 0;
      if (exb_part(kOwners[i], -1, &h, &count) != 0) h = -1;
      if (h != to[i]) to[i] = h, told &= ~(1u << i);
      if (h < 0 || (told >> i & 1) || !wants.serial) continue;
      uint8_t m[2 + sizeof wants] = {dpy::kWants, 1};
      memcpy(m + 2, &wants, sizeof wants);
      if (exb_send(h, EXB_EV_MSG, 0, 0, m, sizeof m, 0) == 0) told |= 1u << i;
    }
    if (!(told >> 31) && wants.serial) {
      uint8_t m[8] = {dpy::kWants, 1, (uint8_t)(wants.page & 127)};
      for (int i = 0; i < 5; ++i) m[3 + i] = (uint8_t)(wants.feeds >> 7 * i & 127);
      if (exb_tell(m, sizeof m) == 0) told |= 1u << 31;
    }
  }
  void from_draw() {
    uint8_t kind, d[256];
    for (int n; (n = pipe.up.get(&kind, d)) >= 0;) {
      if (kind == pipe::kLine) {
        if (!take_line((const char*)d)) send_line((const char*)d, n);
      } else {
        const uint32_t serial = wants.serial;
        memcpy(&wants, d, sizeof wants);
        wants.serial = serial, told = 0;
      }
    }
  }
  // ---- the web page

  void from_page(const exb_event& e, uint64_t now) {
    web::Msg m;
    pages.event(e);
    if (!web.take(e, &m) || pages.take(m)) return;
    char l[32];
    if (m.kind != web::kCommand || m.n >= (int)sizeof l) return (void)web.result(m, 404, "not a setting of the display's");
    memcpy(l, m.text, (size_t)m.n), l[m.n] = 0;
    const settings::Took t = strncmp(l, "screensaver=", 12) && strncmp(l, "brightness=", 11) ? settings::kNotMine : settings::line(l, &set);
    if (t == settings::kDone) settings_save = settings_read = true, changed(), active(now);
    if (t == settings::kNotMine) web.result(m, 400, "not a setting of the display's");
    else web.result(m, t == settings::kDone ? 200 : 409, t == settings::kDone ? "" : "screensaver=0..1440 (minutes), brightness=5..100");
  }
  void tell_pages() {                                // as it changes, and to a page that opens
    if (!pages.any() || web.busy()) return;
    web::Json o(said[side ^ 1], sizeof said[0]);
    o.s("{\"screensaver\":").i(set.saver).s(",\"brightness\":").i(set.bright).s(",\"display\":true,\"blank\":").flag(blank).s("}");
    memset(o.b + o.n, 0, sizeof said[0] - (size_t)o.n);
    if (!pages.opened() && !memcmp(said[0], said[1], sizeof said[0])) return;
    if (web.push(0, "status", o.b, o.n)) side ^= 1;
  }

  // ---- a step

  void message(const exb_event& e, uint64_t now) {
    const uint8_t* d = (const uint8_t*)e.data;
    const int n = (int)e.n;
    if (n < 3 || d[1] != 1) return;
    const uint8_t v = d[2];
    switch (d[0]) {
      case dpy::kView: return piece(d, n);
      case dpy::kPlayhead:
        if (n < 6) return;
        pipe::store(&pipe.playhead, (int32_t)(d[2] | d[3] << 8 | d[4] << 16 | (uint32_t)d[5] << 24));
        if (wants.page == 4) want_draw = true;
        return;
      case dpy::kShow:                               // and in front, where another mod has the display
        exb_panel_show(1);
        pipe.down.put(pipe::kShow, &v, 1), active(now), want_draw = true;
        return;
      case dpy::kKeyMap: pipe.down.put(pipe::kKeyMap, &v, 1), want_draw = true; return;
      case dpy::kLine: {
        char l[128];
        const int len = n - 2 < 127 ? n - 2 : 127;
        memcpy(l, d + 2, (size_t)len);
        l[len] = 0;
        if (take_line(l)) active(now);
        return;
      }
#ifdef DISPLAY_TEST
      case 0x7F: pipe.down.put(pipe::kHook, d + 2, n - 2), want_draw = true; return;
#endif
    }
  }

  void step(const exb_step* st) {
    const uint64_t now = st->now_us;
    if (!started) {
      started = true, active_us = now;
      wants.serial = (uint32_t)(now / 1000) | 1;     // (made again: another number)
      changed();
      exb_panel_show(1);
      web.init(kSelf, kHello), pages.init(kNoTopics);
    }
    for (uint32_t i = 0; i < st->n_events; ++i) {
      const exb_event& e = st->events[i];
      switch (e.type) {
        case EXB_EV_MSG: message(e, now); break;
        case EXB_EV_WEB: from_page(e, now); break;
        case EXB_EV_TOUCH: touch(e, now); break;
        case EXB_EV_CLOCK: ready |= 1u << dpy::kStatus; break;
        case EXB_EV_PROJECT: settings_read ? (void)0 : read_settings(); break;
        case EXB_EV_PANEL:
          shown = e.b, drawing = false;
          if (shown) pipe.down.put(pipe::kRedraw, nullptr, 0), want_draw = true;
          if (shown && blank) exb_panel_blank(1);    // (another's turn had put the light on)
          break;
      }
    }
    if (drawing && pipe::load(&pipe.drawn) != drawn) {
      drawing = false;
      const uint32_t due = pipe::load(&pipe.due);
      due_us = due == pipe::kNever ? 0 : asked_us + due * 1000ull;
    }
    from_draw();
    if (now - looked_us >= 250000 || !looked_us || told != all_told()) {
      looked_us = now;
      if (!settings_read) read_settings();
      send_wants();
    }
    if (settings_save && exb_rec_put(kBox, kKeySettings, &set, sizeof set) == 0) settings_save = false;
    if (!blank && set.saver && now - active_us >= set.saver * 60000000ull) set_blank(true);
    hand_on();
    if (due_us && now >= due_us) want_draw = true, due_us = 0;

#ifdef DISPLAY_TEST                                  // (a picture whenever upstream's run has one)
    const uint64_t next = 0;
    want_draw = true;
    pipe::store(&pipe.tick, (uint32_t)(now / 1000));
#else
    const uint64_t next = asked_us + kFrameMs * 1000;
#endif
    if (want_draw && shown && !drawing && now >= next) {
      pipe::store(&pipe.tick, (uint32_t)(now / 1000));
      drawn = pipe::load(&pipe.drawn);
      if (exb_panel_dirty() == 0) drawing = true, want_draw = false, asked_us = now, due_us = 0;
    }

    tell_pages();
    web.pump();                                      // (before this step's wake: there is one)
    uint64_t wake = now + 250000;
    auto by = [&](uint64_t t) { if (t < wake) wake = t; };
    if (ready) by(now);
    if (web.busy()) by(now + web::kAgainUs);
    if (drawing) by(now + 5000);                     // its lines, and when it is over
    else if (want_draw && shown) by(next);
    else if (due_us && shown) by(due_us > next ? due_us : next);
    exb_wake(wake > now ? (uint32_t)(wake - now) : 0);
  }
  uint32_t all_told() const {
    uint32_t t = 1u << 31;
    for (int i = 0; i < 3; ++i) t |= to[i] >= 0 ? 1u << i : 0;
    return t;
  }
};

const void* init(void*) {
  Shared* s = (Shared*)exb_alloc(sizeof(Shared));
  if (s) s->bytes = screen::save_image(s->image, kImage) ? screen::image_bytes() : 0;
  return s;
}
void* make(const exb_make* m) {
  Display* d = (Display*)exb_alloc(sizeof(Display));  // zeroed
  return d && d->init(m) ? d : nullptr;
}
void step(void* inst, const exb_step* s) { static_cast<Display*>(inst)->step(s); }
void draw(void* inst, const exb_canvas* c) {
  Display* d = static_cast<Display*>(inst);
  screen::draw(&d->mem, &d->pipe, d->shared->image, c);
}

const exb_control kControl = {EXB_IF, init, make, step, draw, nullptr};

constexpr uint32_t kInstBytes = sizeof(Display) + kViewBytes * 4 + screen::kPoolBytes +
                                screen::kMaxWide * (screen::kBandRows + screen::kDotRows * 2) * 2 +
                                screen::kMaxCanvas * 2 + 4096;

}  // namespace

EXB_DESC = {.name = "DISPLAY", .version = 1, .kind = EXB_KIND_CONTROL, .queue = 64, .inst_bytes = kInstBytes,
            .shared_bytes = sizeof(Shared) + 64};
EXB_PORTS = {};
EXB_PARAMS = {{.name = "NONE", .def = 0, .mod = EXB_MOD_OFF, .hi = 16383}};
EXB_ENTRY { return &kControl; }
