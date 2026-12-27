// SPDX-License-Identifier: GPL-3.0-or-later
// services/display/screen.cpp - see screen.h. The sizes, the dots, the pointer and the order of an update are upstream's
// pi/ui/sidecar_display.cpp, when a page comes up by itself its pi/engine/kernel.cpp (ace19d7).
#include "screen.h"

#include "lvgl.h"
#include "src/indev/lv_indev_private.h"
#include "src/misc/lv_timer_private.h"

#include "sidecar_dot.h"
#include "sidecar_theme.h"

extern "C" {
extern uint8_t __exb_data[], __exb_end[];     // blob/exb.ld: the writable part, bss included
void* sc_lv_pool(size_t bytes);
#ifdef DISPLAY_TEST
void display_test_hook(const uint8_t* d, int n);
extern int display_test_refresh_only;
#endif
}

namespace screen {
namespace {

using pipe::Pipe;

#ifdef DISPLAY_TEST
constexpr bool kTest = true;                      // upstream's run turns the pages itself
#else
constexpr bool kTest = false;
#endif
constexpr int kPageSeq = 4, kPageRytm = 5, kPageSong = 10, kPageChop = 17, kPageSedit = 21;

// All of this and LVGL's and the pages' own globals belong to one instance at a time: restore() before the next.
struct {
  Mem* m;
  Pipe* p;
  exb_canvas c;
  pipe::Settings set;
  int w, h, off_x, off_y;             // the UI's size and its place on the canvas
  bool scaled;                        // or over all of it
  lv_display_t* disp;
  lv_indev_t* indev;
  uint32_t tick;
  // the fingers, as sidecar_display.cpp's m_nPointer and its counters
  int raw_x, raw_y, x, y, x2, y2;
  bool down, down2, read_down;
  uint32_t downs, downs_read, downs_shown, seq, seq_shown, seq2, seq2_shown;
  bool blank;
  int32_t playhead;
  uint32_t song_req, seq_req;
  bool song_seen;
  int held_page, sedit_back;
  int again_page;
  uint32_t again_seq, again_from, again_at;   // views(): since when, and the last time
  dpy::Wants wants;
  dpy::Status status;                 // with its pointers set
  dpy::Pattern pattern;               // as shown
} g;

// ---- pixels out

inline uint32_t wide(uint16_t p) {            // RGB565 to XRGB8888, the low bits filled from the high ones
  const uint32_t r = p >> 11, gr = p >> 5 & 63, b = p & 31;
  return (r << 3 | r >> 2) << 16 | (gr << 2 | gr >> 4) << 8 | (b << 3 | b >> 2);
}
void black(int x1, int y1, int x2, int y2) {   // canvas pixels, the ends left out
  const uint32_t bytes = g.c.format == EXB_PIX_XRGB8888 ? 4 : 2;
  if (x1 >= x2) return;
  for (int y = y1; y < y2; ++y) memset((uint8_t*)g.c.pixels + (size_t)y * g.c.stride + x1 * bytes, 0, (size_t)(x2 - x1) * bytes);
}
void row_out(int y, int x, int n, const uint16_t* px, const uint16_t* column, int from) {
  uint8_t* to = (uint8_t*)g.c.pixels + (size_t)y * g.c.stride;
  if (g.c.format == EXB_PIX_XRGB8888) {
    uint32_t* o = (uint32_t*)(void*)to + x;
    if (column) for (int i = 0; i < n; ++i) o[i] = wide(px[column[i] - from]);
    else for (int i = 0; i < n; ++i) o[i] = wide(px[i]);
  } else {
    uint16_t* o = (uint16_t*)(void*)to + x;
    if (column) for (int i = 0; i < n; ++i) o[i] = px[column[i] - from];
    else memcpy(o, px, (size_t)n * 2);
  }
}
// A rectangle of the UI's pixels: as it is, or to the nearest pixel over the whole canvas. A canvas column X shows UI
// column X * w / W, and an area's canvas columns are those that map into it: neighbours meet without a gap.
void put(int x1, int y1, int w, int h, const uint16_t* px, int pitch) {
  if (!g.scaled) {
    for (int i = 0; i < h; ++i) row_out(g.off_y + y1 + i, g.off_x + x1, w, px + i * pitch, nullptr, 0);
    return;
  }
  const int cw = (int)g.c.width, ch = (int)g.c.height;
  const int cx1 = (x1 * cw + g.w - 1) / g.w, cx2 = ((x1 + w) * cw + g.w - 1) / g.w;
  const int cy1 = (y1 * ch + g.h - 1) / g.h, cy2 = ((y1 + h) * ch + g.h - 1) / g.h;
  for (int y = cy1; y < cy2; ++y) row_out(y, cx1, cx2 - cx1, px + (y * g.h / ch - y1) * pitch, g.m->column + cx1, x1);
}

// LVGL's pixels to the canvas. The OLED theme draws at half the size: each of its pixels becomes a cell of 2 x 2, the
// dot and its darker grid lines (sidecar_dot_expand).
void flush(lv_display_t* d, const lv_area_t* a, uint8_t* buf) {
  const int w = lv_area_get_width(a), h = lv_area_get_height(a), dot = sidecar_ui_dot();
  const uint16_t* px = (const uint16_t*)(void*)buf;
  int ox, oy;
  sidecar_ui_origin(&ox, &oy);
  if (dot == 1) {
    put(a->x1 + ox, a->y1 + oy, w, h, px, w);
  } else {
    for (int y = 0; y < h; y += kDotRows) {
      const int n = h - y < kDotRows ? h - y : kDotRows;
      sidecar_dot_expand(px + y * w, a->x1, a->y1 + y, w, n, w, g.m->dots, w * dot, 0, sidecar_ui_bright());
      put(ox + a->x1 * dot, oy + (a->y1 + y) * dot, w * dot, n * dot, g.m->dots, w * dot);
    }
  }
  lv_display_flush_ready(d);
}

// Where the pages go: on a display of one of their three sizes as they are. On a bigger one the 800 x 480 pages over
// all of it, on one between 800 x 480 and 1024 x 600 in its middle. res= asks for other pages. A display smaller than
// 800 x 480 gets the pages cut to its size.
void choose_size() {
  const int cw = (int)g.c.width, ch = (int)g.c.height;
  int w = g.set.w, h = g.set.h;
  if (!w || !h || w > cw || h > ch) {
    const bool own = (cw == 800 && ch == 480) || (cw == 1024 && ch == 600) || (cw == 1280 && ch == 720);
    const bool small = cw < 800 || ch < 480;
    w = own || small ? cw : 800, h = own || small ? ch : 480;
    if (w > kMaxWide) w = kMaxWide;
  }
  g.w = w, g.h = h;
  g.scaled = (w != cw || h != ch) && (cw > 1024 || ch > 600) && cw <= kMaxCanvas;
  g.off_x = g.scaled ? 0 : (cw - w) / 2, g.off_y = g.scaled ? 0 : (ch - h) / 2;
  if (g.scaled)
    for (int x = 0; x < cw; ++x) g.m->column[x] = (uint16_t)(x * w / cw);
}

// ---- the fingers

void to_ui(int cx, int cy, int* x, int* y) {      // canvas to UI pixels
  if (g.set.calibrated) return touch_cal_map(&g.set.cal, (unsigned)cx, (unsigned)cy, g.w, g.h, x, y);
  cx = g.scaled ? cx * g.w / (int)g.c.width : cx - g.off_x;
  cy = g.scaled ? cy * g.h / (int)g.c.height : cy - g.off_y;
  *x = cx < 0 ? 0 : cx >= g.w ? g.w - 1 : cx;
  *y = cy < 0 ? 0 : cy >= g.h ? g.h - 1 : cy;
}
void touched(const pipe::Touch& t) {
  if (t.finger > 1) return;
  int x, y;
  to_ui(t.x, t.y, &x, &y);
  if (t.finger == 1) {                            // the second: SEQ's pinch
    g.down2 = t.what != 2, ++g.seq2;
    if (g.down2) g.x2 = x, g.y2 = y;
    return;
  }
  if (t.what == 2) {
    g.down = false;                               // where it was
  } else {
    g.raw_x = t.x, g.raw_y = t.y, g.x = x, g.y = y, g.down = true;
    if (t.what == 0) ++g.downs;
  }
  ++g.seq;
}
void pointer_read(lv_indev_t*, lv_indev_data_t* d) {
  bool pressed = g.down || g.downs != g.downs_read;   // a tap between two reads: once pressed, then released
  g.downs_read = g.downs;
  g.read_down = pressed;
  d->state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
  int x = g.x, y = g.y;
  sidecar_ui_to_ui(&x, &y);
  d->point.x = x, d->point.y = y;
}
void fingers() {                                  // what an update of upstream's shows the pages of them
  if (g.seq != g.seq_shown && !kTest) {            // (the run beside upstream's gives the read-out itself)
    if (!g.down && g.downs != g.downs_shown) sidecar_ui_touch(1, g.raw_x, g.raw_y, g.x, g.y);
    g.seq_shown = g.seq, g.downs_shown = g.downs;
    sidecar_ui_touch(g.down, g.raw_x, g.raw_y, g.x, g.y);
  }
  if (g.seq2 != g.seq2_shown) {
    g.seq2_shown = g.seq2;
    int x = g.x2, y = g.y2;
    sidecar_ui_to_ui(&x, &y);
    sidecar_seqed_touch2(g.down2 && g.down, x, y);
  }
}

// ---- views and pages

const char* text(const char* s) { return *s ? s : nullptr; }

bool dragging() {                                 // a marker under the finger: its move is sent when it lifts
  const int page = sidecar_ui_page();
  return (page == kPageChop && sidecar_chop_dragging()) || (page == kPageSedit && sidecar_sedit_dragging());
}
void ask_page(int page) {                         // the box asks for a page
  g.held_page = -1;
  if (dragging()) g.held_page = page;
  else if (page != sidecar_ui_page()) sidecar_ui_show(page);
}

void set(const dpy::Status& v) {
  g.status = v;
  sidecar_ui_status_t& s = g.status.s;
  for (int i = 0; i < SIDECAR_UI_TRACKS; ++i) s.track[i] = text(g.status.track[i]), s.voice[i] = text(g.status.voice[i]);
  s.note = text(g.status.note), s.box = text(g.status.box);
  sidecar_ui_status(&s);
}
void set(const sidecar_seq_view_t& v) {
  sidecar_seqed_view(&v);
  if (v.show_req != g.seq_req && !kTest) sidecar_ui_show(kPageSeq);
  g.seq_req = v.show_req;
}
// VOICE's steps and their locks are the Rytm's pattern's, which Play has; the rest of the view is Library's
void voice_steps() {
  sidecar_voice_view_t v = *(const sidecar_voice_view_t*)(const void*)g.p->view[dpy::kVoice].front();
  const dpy::Pattern& p = g.pattern;
  if (!kTest && p.pat.valid && v.track >= 0 && v.track < RYTM_TRACKS) {
    const int n = p.pat.t[v.track].steps;
    v.pattern = p.index, v.steps = n < 1 ? 16 : n > SVV_STEPS ? SVV_STEPS : n;
    for (int s = 0; s < v.steps; ++s) {
      v.locks[s] = (unsigned char)rytm_locks_on(&p.pat, v.track, s);
      v.trig[s] = (p.pat.t[v.track].trig[s] & RYTM_TRIG_ON) != 0;
    }
  }
  if (!kTest) {
    v.gen = 2166136261u;                       // upstream's: of all before it
    for (const uint8_t *b = (const uint8_t*)&v, *e = b + offsetof(sidecar_voice_view_t, gen); b < e; ++b) v.gen = (v.gen ^ *b) * 16777619u;
  }
  sidecar_voice_set(&v);
}
void set(const dpy::Pattern& v) {
  if (!g.m->have[dpy::kPattern] || memcmp(&g.pattern, &v, offsetof(dpy::Pattern, where)) != 0)
    sidecar_rytmpat_set(&v.pat, v.index, v.project, v.kit, v.where);
  sidecar_rytmpat_where(v.where, v.stale);
  g.pattern = v;
  if (g.m->have[dpy::kVoice]) voice_steps();
}
void set(const sidecar_song_view_t& v) {
  sidecar_song_set(&v);
  if (!kTest && v.show_req != g.song_req && (g.song_seen || v.show_req)) sidecar_ui_show(kPageSong);
  g.song_req = v.show_req, g.song_seen = true;
}
void set(const sidecar_sedit_view_t& v) {         // its page while an edit is open, then the one before
  const int page = sidecar_ui_page();
  if (kTest) return sidecar_sedit_set(&v);
  if (v.valid && g.sedit_back < 0 && !(page == kPageChop && sidecar_chop_dragging())) {
    g.sedit_back = page == kPageSedit ? 0 : page;
    sidecar_ui_show(kPageSedit);
  } else if (!v.valid && g.sedit_back >= 0) {
    if (page == kPageSedit) sidecar_ui_show(g.sedit_back);
    g.sedit_back = -1;
  }
  sidecar_sedit_set(&v);
}
void set(const sidecar_voice_view_t&) { voice_steps(); }
void set(const sidecar_insfx_view_t& v) { sidecar_insfx_set(&v); }
void set(const sidecar_mfx_view_t& v) { sidecar_mfx_set(&v); }
void set(const sidecar_morph_view_t& v) { sidecar_morph_set(&v); }
void set(const sidecar_loop_view_t& v) { sidecar_loop_set(&v); }
void set(const sidecar_xy_view_t& v) { sidecar_xy_set(&v); }
void set(const sidecar_wg_view_t& v) { sidecar_wgview_set(&v); }
void set(const sidecar_preset_view_t& v) { sidecar_preset_set(&v); }
void set(const sidecar_chop_view_t& v) { sidecar_chop_set(&v); }
void set(const sidecar_rec_view_t& v) { sidecar_rec_set(&v); }
void set(const sidecar_scope_view_t& v) { sidecar_scope_set(&v); }
void set(const sidecar_status_view_t& v) { sidecar_status_set(&v); }
void set(const sidecar_project_view_t& v) { sidecar_project_set(&v); }

void show_feed(int f) {
  switch (f) {
#define F(n, id, T) case n: set(*(const T*)(const void*)g.p->view[n].front()); break;
    DISPLAY_FEEDS(F)
#undef F
    default: return;
  }
  g.m->have[f] = true;
}

// Upstream gives its pages their views many times a second, new or not, and they count on it: a control goes back to the
// engine's value a moment after the finger, a text is cut again to the width its page has now. The services send a view
// when it changes, so the last ones are given again for a while after a finger or another page.
constexpr uint32_t kAgainMs = 250, kAgainForMs = 3000;
bool again() { return g.tick - g.again_from < kAgainForMs; }
void views() {
  const int page = sidecar_ui_page() | sidecar_ui_get_style() << 8;
  if (page != g.again_page || g.seq != g.again_seq) {
    if (page != g.again_page) lv_obj_update_layout(lv_screen_active()), g.again_at = g.tick - kAgainMs;
    g.again_page = page, g.again_seq = g.seq, g.again_from = g.tick;
  }
  if (!again() || g.tick - g.again_at < kAgainMs) return;
  g.again_at = g.tick;
  for (int f = 1; f < dpy::kFeeds; ++f)
    if (g.m->have[f] && (g.wants.feeds >> f & 1)) show_feed(f);
}

void find_wants() {
  dpy::Wants w;
  memset(&w, 0, sizeof w);
  auto want = [&](dpy::Feed f, int on) { if (on) w.feeds |= 1u << f; };
  w.page = (int16_t)sidecar_ui_page();
  want(dpy::kStatus, 1), want(dpy::kSeq, 1), want(dpy::kSedit, 1);
  want(dpy::kPattern, sidecar_rytmpat_shown() || sidecar_voice_shown());
  want(dpy::kVoice, sidecar_voice_shown()), want(dpy::kInserts, sidecar_insfx_shown());
  want(dpy::kMaster, sidecar_mfx_shown()), want(dpy::kMorph, sidecar_morph_shown());
  want(dpy::kLoop, sidecar_loop_shown()), want(dpy::kXy, sidecar_xy_wanted());
  want(dpy::kMachine, sidecar_wgview_shown()), want(dpy::kPreset, sidecar_preset_shown() || sidecar_wgview_pool_page_shown());
  want(dpy::kChop, sidecar_chop_shown()), want(dpy::kSong, sidecar_song_shown());
  want(dpy::kRec, sidecar_rec_shown()), want(dpy::kScope, sidecar_scope_shown());
  want(dpy::kHealth, sidecar_status_shown()), want(dpy::kProject, sidecar_project_shown());
  w.machine_voice = (int16_t)sidecar_wgview_wanted();
  w.machine_bank = (int16_t)sidecar_wgview_bank(), w.machine_list = (int16_t)sidecar_wgview_list_id();
  w.machine_flags = (uint8_t)(!!sidecar_wgview_list_shown() | !!sidecar_wgview_lib_shown() << 1 |
                              !!sidecar_wgview_selecting() << 2 | !!sidecar_wgview_pool_page_shown() << 3);
  w.xy = (uint8_t)sidecar_xy_wanted(), w.xy_picking = (int8_t)sidecar_xy_picking();
  w.loop_sel = (int8_t)sidecar_loop_sel(), w.morph_top = (int16_t)sidecar_morph_top();
  w.chop_voice = (int16_t)sidecar_chop_wanted();
  if (g.m->have[dpy::kChop]) {
    unsigned a, b;
    sidecar_chop_range(((const sidecar_chop_view_t*)(const void*)g.p->view[dpy::kChop].front())->frames, &a, &b);
    w.chop_a = a, w.chop_b = b;
  }
  w.preset_kind = (int16_t)sidecar_preset_kind(), w.preset_folder = (int16_t)sidecar_preset_folder();
  w.preset_first = sidecar_preset_first();
  w.scope_source = (uint8_t)sidecar_scope_source(), w.scope_timebase = (uint8_t)sidecar_scope_timebase();
  if (memcmp(&w, &g.wants, sizeof w) != 0 && g.p->up.put(pipe::kWants, &w, sizeof w)) g.wants = w;
}

// ---- the pages' life

void command(const char* line, void*) { g.p->up.put(pipe::kLine, line, (int)strlen(line)); }
uint32_t tick() { return g.tick; }

__attribute__((noinline)) void restore(const void* image) {
  memcpy(__exb_data, image, (size_t)(__exb_end - __exb_data));
  __asm__ volatile("" : : : "memory");
}

void build() {
  choose_size();
  black(0, 0, (int)g.c.width, (int)g.c.height);
  g.held_page = g.sedit_back = -1, g.playhead = -1;
  lv_init();
  lv_tick_set_cb(tick);
  g.disp = lv_display_create(g.w, g.h);
  lv_display_set_flush_cb(g.disp, flush);
  lv_display_set_buffers(g.disp, g.m->band, nullptr, (uint32_t)g.w * kBandRows * 2, LV_DISPLAY_RENDER_MODE_PARTIAL);
  g.indev = lv_indev_create();
  lv_indev_set_type(g.indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(g.indev, pointer_read);
  sidecar_ui_set_command(command, nullptr);
  sidecar_theme_contrast(g.set.contrast), sidecar_dot_look(g.set.look), sidecar_ui_style(g.set.style);
  sidecar_ui_create();
  lv_obj_update_layout(lv_screen_active());         // (a view's texts are cut to the widths there are)
  for (int f = 1; f < dpy::kFeeds; ++f)             // what came before the pages were there
    if (g.p->view[f].take()) show_feed(f);
}

uint32_t next_due() {                               // when the pages move by themselves
  uint32_t due = pipe::kNever;
  const bool finger = g.down || g.read_down || g.downs != g.downs_read || lv_indev_get_scroll_obj(g.indev);
  const lv_timer_t* reader = lv_indev_get_read_timer(g.indev);
  for (lv_timer_t* t = lv_timer_get_next(nullptr); t; t = lv_timer_get_next(t)) {
    if (t->paused || (t == reader && !finger)) continue;
    const uint32_t gone = g.tick - t->last_run, left = gone >= t->period ? 0 : t->period - gone;
    if (left < due) due = left;
  }
  if (!kTest && again() && due > kAgainMs) due = kAgainMs;
  return due;
}

}  // namespace

bool alloc(Mem* m) {
  m->pool = exb_alloc(kPoolBytes);
  m->band = (uint16_t*)exb_alloc(kMaxWide * kBandRows * 2);
  m->dots = (uint16_t*)exb_alloc(kMaxWide * kDotRows * SIDECAR_DOT * 2);
  m->column = (uint16_t*)exb_alloc(kMaxCanvas * 2);
  return m->pool && m->band && m->dots && m->column;
}

uint32_t image_bytes() { return (uint32_t)(__exb_end - __exb_data); }
bool save_image(void* to, uint32_t cap) {
  if (image_bytes() > cap) return false;
  memcpy(to, __exb_data, image_bytes());
  return true;
}

void draw(Mem* m, Pipe* p, const void* image, const exb_canvas* c) {
  bool fresh = p->settings.take();
  const pipe::Settings* want = (const pipe::Settings*)(const void*)p->settings.front();
  if (!m->up || g.m != m || g.c.width != c->width || g.c.height != c->height || g.c.format != c->format ||
      (fresh && (want->w != g.set.w || want->h != g.set.h))) {
    // The feeds this instance has already taken are taken again: they are in front().
    bool had[dpy::kFeeds];
    memcpy(had, m->have, sizeof had);
    memset(m->have, 0, sizeof m->have);
    restore(image);
    g.m = m, g.p = p, g.c = *c, g.set = *want, g.tick = pipe::load(&p->tick);
    build();
    if (m->page > 0) sidecar_ui_show(m->page);
    for (int f = 1; f < dpy::kFeeds; ++f)
      if (had[f] && !g.m->have[f]) show_feed(f);
    m->up = true;
  }
  g.c = *c;
  if (fresh) g.set = *want;                          // (style, look, contrast and brightness come with the status)
  if (!kTest) g.tick = pipe::load(&p->tick);         // (upstream's run changes the pages before its clock moves on)

  uint8_t kind, d[256];
  bool all = false;
  for (int n; (n = p->down.get(&kind, d)) >= 0;) {
    switch (kind) {
      case pipe::kView:
        if (d[0] < dpy::kFeeds && p->view[d[0]].take()) show_feed(d[0]);
        break;
      case pipe::kTouch: {
        pipe::Touch t;
        memcpy(&t, d, sizeof t);
        touched(t);
        break;
      }
      case pipe::kShow: ask_page(d[0]); break;
      case pipe::kKeyMap: sidecar_ui_combo_map(d[0]); break;
      case pipe::kBlank:
        g.blank = d[0];
        black(0, 0, (int)c->width, (int)c->height);
        all = !g.blank;
        break;
      case pipe::kRedraw: all = true; break;
#ifdef DISPLAY_TEST
      case pipe::kHook: display_test_hook(d, n); break;
#endif
    }
  }
  for (int f = 1; f < dpy::kFeeds; ++f)              // one whose word found the ring full
    if (p->view[f].take()) show_feed(f);
  const int32_t pos = pipe::load(&p->playhead);
  if (pos != g.playhead) sidecar_seqed_playhead(g.playhead = pos);
  if (g.held_page >= 0 && !dragging()) ask_page(g.held_page);

  g.tick = pipe::load(&p->tick);
  uint32_t due = pipe::kNever;
  if (!g.blank) {
    if (all) lv_obj_invalidate(lv_screen_active());
    fingers();
#ifdef DISPLAY_TEST
    if (!display_test_refresh_only)
#endif
      lv_timer_handler();
#ifdef DISPLAY_TEST
    display_test_refresh_only = 0;
#endif
    if (!kTest) views();
    lv_refr_now(g.disp);                             // what the handler's own calls changed, in this frame
    find_wants();
    m->page = sidecar_ui_page();
    due = next_due();
  }
  pipe::store(&p->due, due);
  pipe::store(&p->drawn, p->drawn + 1);
}

}  // namespace screen

void* sc_lv_pool(size_t bytes) { return bytes <= screen::kPoolBytes ? screen::g.m->pool : nullptr; }
