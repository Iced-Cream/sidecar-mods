// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/midi_page.cpp - see midi_page.h.
#include "midi_page.h"

#include <string.h>

#include "../common/learn_msg.h"
#include "../common/requests.h"
#include "status_page.h"
#include "ui/widgets.h"

using namespace core;

namespace {
enum : int { kYes = 0x44, kNo = 0x45, kUp = 0x42, kDown = 0x43 };
enum : int { kQp = learn_msg::kWhats, kLearn, kLast, kRows };   // the rows before QPERF FADER: a What each
constexpr int kRowY = 11, kRowH = 7;
constexpr uint32_t kFrameUs = 200000, kNoteMs = 2000;

learn_msg::State st;
int modulation;                              // its handle, -1 not there
bool on, there;                              // shown (the MENU's row) and not left; it has answered
int cur;
int arming;                                  // the What a row of the page armed, -1 none
bool confirm;                                // MIDI LEARN's YES once: YES again clears
bool note_new;                               // timed from the next picture
uint32_t note_ms;
char note_[26];

void note(const char* s) { sniprintf(note_, sizeof note_, "%s", s), note_new = true; }
void send(const uint8_t* m, uint32_t n) {
  int count;
  if (exb_part(req::kModulation, -1, &modulation, &count) != 0) modulation = -1;
  if (modulation < 0 || exb_send(modulation, EXB_EV_MSG, 0, 0, m, n, 0) < 0) there = modulation >= 0 && there;
}
void ask(uint8_t what, uint8_t arg = 0) {
  const uint8_t m[4] = {'M', 'I', what, arg};
  send(m, sizeof m);
}
bool route(int what, char* v, int cap) {
  const learn_msg::Route& r = st.route[what];
  return r.set && sniprintf(v, cap, "CC%d CH%d", r.cc, r.ch + 1);
}
void stop() { ask(learn_msg::kStop), arming = -1; }

void learn_row(int what) {
  if (st.waiting == what + 1) return stop(), note("LEARN STOPPED");
  ask(learn_msg::kArm, (uint8_t)what), arming = what;
}
void learn_yes() {
  if (st.waiting) return stop(), confirm = false, note("LEARN STOPPED");
  if (!st.n) return confirm = false, note("LEARN ON THE ROWS ABOVE");
  if (st.locked) return confirm = false, note("LEARN FILE IS NEWER");
  if (!confirm) return (void)(confirm = true);
  confirm = false;
  ask(learn_msg::kClear), note("LEARN ROUTES CLEARED");
}

// QPERF FADER: dir +1 / -1 (knob B, clamped), 0 the next (YES, wrapping)
void qperf(int dir) {
  const int n = dir ? st.qperf + dir : (st.qperf + 1) % 3;
  if (!there || n < learn_msg::kQpMutedOnly || n > learn_msg::kQpAlways) return;
  const uint8_t m[3] = {'M', 'K', (uint8_t)n};
  send(m, sizeof m), ask(learn_msg::kAsk);
  note(n == learn_msg::kQpOff ? "THE KNOB: PERF ONLY" : n == learn_msg::kQpAlways ? "THE KNOB IS THE FADER" : "MUTED: THE KNOB IS FADER");
}

void row_text(int i, const char** name, char* v, int cap) {
  static const char* const kName[kRows] = {"LEARN FADER", "LEARN SCENE A", "LEARN SCENE B", "QPERF FADER", "MIDI LEARN", "LAST"};
  *name = kName[i];
  if (i == kQp) sniprintf(v, cap, "%s", !there ? "-" : st.qperf == learn_msg::kQpOff ? "OFF" : st.qperf == learn_msg::kQpAlways ? "ALWAYS" : "MUTED ONLY");
  else if (i < kQp) {
    if (st.waiting == i + 1) sniprintf(v, cap, "MOVE IT");
    else if (!route(i, v, cap)) sniprintf(v, cap, "-");
  } else if (i == kLast) {
    char l[24];
    sniprintf(v, cap, "%s", status_page::keyboard(l, sizeof l) ? l + 5 : "-");   // (less "KEYS ")
  } else if (st.waiting) sniprintf(v, cap, "WAITING");
  else if (!st.n) sniprintf(v, cap, "NONE");
  else if (st.locked) sniprintf(v, cap, "%d LOCKED", st.n);
  else sniprintf(v, cap, "%d ROUTE%s", st.n, st.n == 1 ? "" : "S");
}
void draw(ui::Canvas& c, int page, int npages, uint32_t ms) {
  c.clear();
  ui::header(c, "MIDI", page, npages, nullptr);
  for (int i = 0; i < kRows; ++i) {
    const char* name;
    char v[24];
    row_text(i, &name, v, sizeof v);
    const int y = kRowY + i * kRowH;
    if (i == cur) c.fill(ui::Rect{0, (int16_t)(y - 1), 128, kRowH}, ui::kOn);
    const uint8_t inv = i == cur ? ui::kTextInvert : 0;
    c.put_text(ui::kSlotFree + 2 * i, ui::kRSmall, 2, y, name, (uint8_t)(ui::kAlignLeft | inv));
    c.put_text(ui::kSlotFree + 2 * i + 1, ui::kRSmall, 126, y, v, (uint8_t)(ui::kAlignRight | inv));
  }
  if (!there) ui::footer(c, "NOT READY YET  NO: BACK");
  else if (confirm) ui::footer(c, "YES: CLEAR ALL  NO: KEEP");
  else if (note_new || (note_ms && ms - note_ms < kNoteMs)) ui::footer(c, note_);
  else if (cur == kQp) ui::footer(c, "YES / B: SET  NO: BACK");
  else if (cur < kQp) ui::footer(c, st.waiting == cur + 1 ? "MOVE A CONTROL  YES: STOP" : "YES: LEARN  NO: BACK");
  else if (cur == kLast) ui::footer(c, "NO: BACK");
  else if (st.waiting) ui::footer(c, "YES: STOP LEARN  NO: BACK");
  else if (st.n && !st.locked) ui::footer(c, "YES TWICE: CLEAR ALL");
  else ui::footer(c, "NO: BACK");
  if (note_new) note_new = false, note_ms = ms | 1;
}

void move(int d) {
  if (!d) return;
  cur += d, confirm = false;
  cur = cur < 0 ? 0 : cur >= kRows ? kRows - 1 : cur;
}
void enc(int e, int delta, bool) {
  const int l = e <= 1 ? ui::list_turn(e, delta) : 0;
  if (e == 0) move(l);
  else if (e == 1 && l && cur == kQp) qperf(l > 0 ? 1 : -1);
}
bool key(int code) {
  if (code == kUp || code == kDown) return move(code == kUp ? -1 : 1), true;
  if (code == kNo) {
    if (confirm) return confirm = false, note("KEPT"), true;
    if (arming >= 0 && st.waiting == arming + 1) stop();      // leaving stops a learn of the page's
    arming = -1, on = false;
    return false;                                             // (pages.cpp: NO goes to SIDECAR)
  }
  if (code != kYes) return false;
  if (!there) return true;
  if (cur == kLearn) learn_yes();
  else if (cur == kQp) qperf(0);
  else if (cur != kLast) learn_row(cur);
  return true;
}
bool shown() { return on; }
void step(uint64_t now) {
  static uint64_t asked;
  if (now - asked >= kFrameUs) asked = now, ask(learn_msg::kAsk);
}
// (B is the page's on every row: a turn is not to change the sound under the page)
const ui::ExtraPage kExtra = {"MIDI", shown, draw, enc, key, 0x03, false, nullptr, nullptr, nullptr, true, nullptr, nullptr, true};
}  // namespace

namespace core {
namespace ui {
void midi_page_open() {
  on = true, there = false, cur = 0, arming = -1, confirm = note_new = false, note_ms = 0;
  remote_show_page("MIDI");
}
}  // namespace ui
}  // namespace core

namespace midi_page {
void begin() { on = there = false, modulation = arming = -1, st = learn_msg::State{}; }
bool msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (modulation < 0 || who != modulation || n < sizeof st + 2 || d[0] != 'M' || d[1] != 'I') return false;
  learn_msg::State was = st;
  memcpy(&st, d + 2, sizeof st);
  if (!there || memcmp(&was, &st, sizeof st)) pages::changed();
  there = true;
  if (arming >= 0 && was.waiting == arming + 1 && st.waiting != arming + 1) {   // its controller came, or another learn did
    char b[26], c[16];
    if (st.last == arming + 1 && route(arming, c, sizeof c)) sniprintf(b, sizeof b, "LEARNED %s", c), note(b);
    else if (!st.waiting) note("NOT LEARNED: NO ROOM");
    arming = -1;
  }
  return true;
}
const pages::Page kPage = {&kExtra, 0, kFrameUs, nullptr, nullptr, step};
}  // namespace midi_page
