// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/pair_page.cpp - see pair_page.h.
#include "pair_page.h"

#include <string.h>

#include "../common/box_keys.h"
#include "ui/widgets.h"

using namespace core;

namespace {
enum State : uint8_t { kIdle = 0, kAsked, kShown, kPaired, kEnded, kNotAllowed, kNoPage };
constexpr int kYes = 0x44;
constexpr int kLine = 9;                     // rows from a line of words to the next

State st;
char code[12];                               // "1234 5678"
uint64_t ends, step_us;

void line(ui::Canvas& c, int i, const char* s) { c.put_text(ui::kSlotFree + i, ui::kRSmall, 64, 13 + kLine * i, s, ui::kAlignCentre); }
void draw(ui::Canvas& c, int page, int npages, uint32_t) {
  c.clear();
  ui::header(c, "WEB UI", page, npages, nullptr);
  const char* foot = "YES: GET A CODE  NO: BACK";
  switch (st) {
    case kIdle:
      line(c, 0, "OPEN SIDECAR'S PAGE"), line(c, 1, "SIDECAR.LOCAL");
      line(c, 2, "IT ASKS FOR A CODE"), line(c, 3, "TO PAIR THE BROWSER");
      break;
    case kAsked:
      line(c, 1, "ASKING FOR A CODE");
      foot = "NO: BACK";
      break;
    case kShown: {
      char b[24];
      const uint32_t s = ends > step_us ? (uint32_t)((ends - step_us + 999999) / 1000000) : 0;
      line(c, 0, "TYPE THIS IN THE BROWSER");
      c.rect(ui::Rect{34, 23, 60, 13}, ui::kOn);
      c.put_text(ui::kSlotFree + 5, ui::kRSmall, 64, 27, code, ui::kAlignCentre);
      sniprintf(b, sizeof b, "FOR ONE BROWSER, %lu S", (unsigned long)s);
      line(c, 3, b);
      foot = "YES: NEW CODE  NO: BACK";
      break;
    }
    case kPaired:
      line(c, 1, "THE BROWSER IS PAIRED");
      break;
    case kEnded:
      line(c, 1, "THE CODE HAS ENDED");
      break;
    case kNotAllowed:
      line(c, 0, "CODES ARE NOT ALLOWED YET"), line(c, 1, "ON YOUR COMPUTER, ONCE:");
      line(c, 2, "XRT.PY ALLOW SIDECAR"), line(c, 3, "SEE SIDECAR.LOCAL");
      foot = "YES: TRY AGAIN  NO: BACK";
      break;
    case kNoPage:
      line(c, 1, "NO WEB PAGE HERE"), line(c, 2, "IS THE EXPANDER ONLINE?");
      foot = "YES: TRY AGAIN  NO: BACK";
      break;
  }
  ui::footer(c, foot);
}
void forget() { memset(code, 0, sizeof code); }
bool key(int k) {
  if (k != kYes) return false;
  forget();
  st = exb_web_pair(1) == 0 ? kAsked : kNoPage;   // (another code ends the last)
  return true;
}
// Its knobs do nothing: a turn is not to change the sound under the page
const ui::ExtraPage kExtra = {"WEB UI", nullptr, draw, nullptr, key, 0xFF, false, nullptr, nullptr, nullptr, true};
const ui::RemoteWebUi kThere = {};
}  // namespace

namespace core {
namespace ui {
const char* remote_pair_code_now() { return st == kShown ? code : ""; }
const RemoteWebUi* remote_webui() { return &kThere; }
}  // namespace ui
}  // namespace core

namespace pair_page {
void begin() { st = kIdle, forget(); }
bool event(const struct exb_event& e) {
  if (e.type != EXB_EV_WEB) return false;
  if (e.b >= EXB_WEB_CODE && e.b <= EXB_WEB_CODE_NO) pages::changed();
  switch (e.b) {
    case EXB_WEB_CODE:
      if (e.n < EXB_WEB_CODE_N || !e.data || !pages::shown()) return true;   // (the step below ends it)
      memcpy(code, e.data, 4), code[4] = ' ', memcpy(code + 5, (const char*)e.data + 4, 4), code[9] = 0;
      st = kShown, ends = exb_now() + EXB_WEB_CODE_S * 1000000ull;
      return true;
    case EXB_WEB_PAIRED: forget(), st = kPaired; return true;
    case EXB_WEB_CODE_END:
      if (st == kShown) forget(), st = kEnded;    // (not the last code's end, as another is asked for)
      return true;
    case EXB_WEB_CODE_NO: forget(), st = kNotAllowed; return true;
    default: return false;
  }
}
void step(uint64_t now) {
  step_us = now;
  if (pages::shown() || st == kIdle) return;
  if (st == kAsked || st == kShown) exb_web_pair(0);
  begin();
}
const pages::Page kPage = {&kExtra, 0, 250000, nullptr, nullptr, nullptr};
}  // namespace pair_page
