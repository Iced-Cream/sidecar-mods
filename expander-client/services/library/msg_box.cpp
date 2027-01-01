// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/msg_box.cpp - see msg_box.h.
#include "msg_box.h"

#include <string.h>

#include "pages.h"
#include "ui/extra.h"
#include "ui/page_keys.h"

using namespace core;

namespace {
constexpr int kFromMod = 0x3FFF;
enum What : uint8_t { kNone, kNote, kDropout, kHeat };
What what;                                   // the box that was offered, and has not been said to be gone
bool on_, moved_, dropout_told, heat_told;
uint8_t age;                                 // seconds since it was offered: a link that went away says nothing
char line1[ui::kTextLen + 1], line2[ui::kTextLen + 1];

// A box that was offered gives way: the newest is the one that counts, and a warning is offered again
void offer(What w) {
  const uint8_t m[2] = {'P', 'Z'};
  if (exb_tell(m, sizeof m) == 0) what = w, age = 0, moved_ = true;
}
void note(const char* before, uint8_t code, const char* after) {
  const sc_page_key_t* p = sc_page_of_code(code);
  sniprintf(line1, sizeof line1, "%s%s%s", before, p ? p->name : pages::name_of(code), after), line2[0] = 0;
  offer(kNote);
}
}  // namespace

namespace msg_box {
void begin() { what = kNone, on_ = moved_ = dropout_told = heat_told = false, line1[0] = line2[0] = 0; }
void not_here(uint8_t code) { note("", code, ": NOT HERE NOW"); }
bool msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (who != kFromMod || n < 3 || d[0] != 'P' || d[1] != 'Z') return false;
  if (d[2] == 0 && n >= 5) d[4] ? not_here(d[3]) : note("TOUCH: ", d[3], "");
  if (d[2] == 1 && what) on_ = moved_ = true;
  if (d[2] == 2 && n >= 4) {
    if (d[3] && what == kDropout) dropout_told = true;
    if (d[3] && what == kHeat) heat_told = true;
    if (on_) moved_ = true;
    on_ = false, what = kNone;
  }
  return true;
}
bool on() { return on_; }
bool moved() { const bool b = moved_; return moved_ = false, b; }
void draw(ui::Canvas& c) {                   // upstream's popup_draw
  c.clear();
  ui::header(c, "SIDECAR", 0, 0, nullptr);
  c.rect(ui::Rect{4, 16, 120, 32}, ui::kOn);
  c.rect(ui::Rect{6, 18, 116, 28}, ui::kOn);
  c.put_text(ui::kSlotFree, ui::kRSmall, 64, line2[0] ? 23 : 29, line1, ui::kAlignCentre);
  if (line2[0]) c.put_text(ui::kSlotFree + 1, ui::kRSmall, 64, 34, line2, ui::kAlignCentre);
}
void step(const struct exb_board& b) {
  if (!b.hot) heat_told = false;
  if (what && ++age > 5) what = kNone, on_ = false;
  if (what) return;
  if (b.hot && !heat_told) {
    if (b.low_mhz > 0) sniprintf(line1, sizeof line1, "SOC %dC CLOCK LOWERED", b.temp_c), sniprintf(line2, sizeof line2, "TO %d MHZ (UP+T10)", b.low_mhz);
    else strcpy(line1, "SIDECAR RUNNING HOT"), strcpy(line2, "SEE STATUS (UP+T10)");
    return offer(kHeat);
  }
  if (!b.underruns || dropout_told) return;
  int most = -1;                             // of the cores that render (0 takes the interrupts)
  for (int k = 1; k < 4; ++k)
    if (b.load[k] > most) most = b.load[k];
  strcpy(line1, "SIDECAR AUDIO DROPOUT");
  if (most >= 0) sniprintf(line2, sizeof line2, "LOAD %d%%  SEE STATUS", (most + 5) / 10);
  else strcpy(line2, "SEE STATUS (UP+T10)");
  offer(kDropout);
}
}  // namespace msg_box
