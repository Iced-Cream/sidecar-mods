// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/status_page.cpp - see status_page.h.
#include "status_page.h"

#include <string.h>

#include "machines.h"
#include "slots_page.h"
#include "ui/widgets.h"

using namespace core;

namespace {
constexpr int kFromMod = 0x3FFF;
constexpr int kYes = 0x44;
constexpr int kFx = 2, kFirstUser = 64;
constexpr uint8_t kNoMachine = 0x7F, kMidi = 0x01, kSampler = 0x21;
constexpr uint32_t kSay = 2 + kVoices + 2 * kFx + 5;

struct Told {
  uint8_t machine[kVoices];
  struct Fx {
    uint8_t type, post;
  } fx[kFx];
  uint32_t ip;
};
Told now_;
recorder::Recorder* rec_;

const char* machine(uint8_t m) {
  return m == kNoMachine ? "-" : machine_short(m == kMidi ? kMidiMachine : m == kSampler ? kSmplMachine : m);
}
// A TYPE's name: upstream core/fx/send_fx.cpp's kBuiltins
const char* type_name(int t, char* b, int cap) {
  static const char* const kNames[] = {"OFF",       "CHORUS", "COMB",  "DELAY", "PINGPONG", "SPACE",   "RINGS",  "S4 RESO", "CLOUDSEED", "PLASMA",
                                       "PLATE",     "HALL",   "SHIMMER", "FLANGER", "PHASER", "STUTTER", "CRUSH", "RINGMOD", "HALO"};
  if (t >= 0 && t < (int)(sizeof kNames / sizeof kNames[0])) return kNames[t];
  if (t < kFirstUser || t >= kFirstUser + user::kFx) return "?";
  char nm[16];
  if (slots_page::shown(user::kU + t - kFirstUser, nm, sizeof nm)[0]) sniprintf(b, cap, "%.12s", nm);
  else sniprintf(b, cap, "UFX%d", t - kFirstUser + 1);
  return b;
}

void sidecar(ui::Canvas& c, int page, int npages, uint32_t) {
  using namespace ui;
  static const char* const kTrack[kVoices] = {"BD", "SD", "RS", "BT", "LT", "MT", "CH", "CY"};
  char b[kTextLen + 1];
  c.clear();
  header(c, kStatusTitle, page, npages, nullptr);
  for (int n = 0; n < kVoices; ++n) {
    const int x = 32 * (n & 3), y = 13 + 11 * (n >> 2);
    c.fill(Rect{(int16_t)x, (int16_t)(y - 1), 10, 7}, kOn);
    c.put_text(kSlotFree + 2 * n, kRSmall, x + 1, y, kTrack[n], kTextInvert);
    c.put_text(kSlotFree + 2 * n + 1, kRSmall, x + 21, y, machine(now_.machine[n]), kAlignCentre);
  }
  for (int s = 0; s < kFx; ++s) {
    const int y = 38 + 9 * s, t = now_.fx[s].type;
    char nm[16];
    c.fill(Rect{1, (int16_t)(y - 1), 17, 7}, kOn);
    sniprintf(b, sizeof b, "FX%d", s + 1);
    c.put_text(kSlotFree + 16 + 3 * s, kRSmall, 2, y, b, kTextInvert);
    c.put_text(kSlotFree + 17 + 3 * s, kRSmall, 24, y, type_name(t, nm, sizeof nm));
    c.put_text(kSlotFree + 18 + 3 * s, kRSmall, 126, y, !t ? nullptr : now_.fx[s].post ? "POST" : "PRE", kAlignRight);
  }
  if (remote_pair_code_now()[0]) {
    sniprintf(b, sizeof b, "PAIR %s", remote_pair_code_now());
    c.put_text(kSlotFree + 22, kRSmall, 64, 31, b, kAlignCentre);
  }
  footer(c, "YES: MENU  NO: LEAVE");
}

void system(ui::Canvas& c, int page, int npages, uint32_t) {
  using namespace ui;
  char b[kTextLen + 1];
  c.clear();
  header(c, "SYSTEM 0.5.3", page, npages, nullptr);
  for (int u = 0; u < user::kU; ++u) {
    char nm[16];
    slots_page::shown(u, nm, sizeof nm);
    sniprintf(b, sizeof b, "U%d %.8s", u + 1, nm);
    c.put_text(kSlotFree + u, kRSmall, 2 + 64 * (u & 1), 12 + 8 * (u >> 1), b);
  }
  const recorder::Shown r = rec_->shown();
  const int state = r.state + kRecIdle;
  if (state == kRecRecording) {
    const unsigned long s = r.frames / 48000;
    c.fill(Rect{66, 29, 3, 3}, kOn);
    sniprintf(b, sizeof b, "REC %lu:%02lu", s / 60, s % 60);
    c.put_text(kSlotFree + 5, kRSmall, 71, 28, b);
  } else {
    c.put_text(kSlotFree + 5, kRSmall, 66, 28, !r.ready ? "REC OFF" : state == kRecArmed ? "REC ARM" : state == kRecIdle ? "REC IDLE" : "REC");
  }
  c.put_text(kSlotFree + 6, kRSmall, 2, 37, "OB -"), c.put_text(kSlotFree + 7, kRSmall, 44, 37, "UND -");
  for (int k = 0; k < 3; ++k) {
    const Rect o = {(int16_t)(2 + 42 * k), 46, 18, 5};
    c.rect(o, kOn);
    c.dither(Rect{(int16_t)(o.x + 1), (int16_t)(o.y + 1), (int16_t)(o.w - 2), 3});
    c.put_text(kSlotFree + 8 + k, kRSmall, o.x + o.w + 2, 46, "-");
  }
  const uint32_t a = now_.ip;
  // (by cable or Wi-Fi: not said to the box)
  if (a) sniprintf(b, sizeof b, "NET UP %lu.%lu.%lu.%lu", (unsigned long)(a >> 24), (unsigned long)(a >> 16 & 255), (unsigned long)(a >> 8 & 255), (unsigned long)(a & 255));
  footer(c, a ? b : "NET -");
}
bool sidecar_key(int k) { return k == kYes ? ui::menu_open(), true : false; }

// All the knobs are theirs and do nothing, as upstream's
const ui::ExtraPage kSidecarX = {ui::kStatusTitle, nullptr, sidecar, nullptr, sidecar_key, 0xFF};
const ui::ExtraPage kSystemX = {"SYSTEM", nullptr, system, nullptr, nullptr, 0xFF};
}  // namespace

namespace status_page {
void begin(recorder::Recorder* r) {
  rec_ = r;
  now_ = {};
  memset(now_.machine, kNoMachine, sizeof now_.machine);
}
bool msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (who != kFromMod || n < kSay || d[0] != 'P' || d[1] != 'T') return false;
  memcpy(now_.machine, d + 2, kVoices);
  for (int s = 0; s < kFx; ++s) now_.fx[s] = {d[2 + kVoices + 2 * s], d[3 + kVoices + 2 * s]};
  const uint8_t* a = d + 2 + kVoices + 2 * kFx;
  now_.ip = 0, pages::changed();
  for (int k = 0; k < 5; ++k) now_.ip |= (uint32_t)(a[k] & 127) << (7 * k);
  return true;
}
uint8_t machine_of(int voice) { return now_.machine[voice & 7]; }
const pages::Page kSidecar = {&kSidecarX, 10, 200000, nullptr, nullptr, nullptr};
const pages::Page kSystem = {&kSystemX, 0, 200000, nullptr, nullptr, nullptr};
}  // namespace status_page
