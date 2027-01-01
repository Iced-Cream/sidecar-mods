// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/scope_page.cpp - see scope_page.h. What is drawn, the window and the gain are upstream's core/ui/page_scope.cpp
// (sidecar-firmware ace19d7); its Meters are in rec_page.cpp.
#include "scope_page.h"

#include <string.h>

#include "../common/rec_msg.h"
#include "rec_page.h"
#include "ui/extra.h"
#include "ui/widgets.h"

extern "C" int sniprintf(char* out, size_t cap, const char* f, ...);   // ../play/libc.cpp

using namespace core;

namespace {
constexpr int kSources = 11;
constexpr uint32_t kFrame = 66000, kPlaying = 200000;     // us between two pictures
constexpr uint32_t kTile = 1000000 / 900;                 // and for each tile the last one changed
constexpr uint32_t kAsk = 1000000;                        // RECORDER goes on for two seconds
constexpr uint32_t kAutoUp = 500;                         // ms AUTO waits before each higher gain (upstream: 20 pictures, one each 25 ms)
constexpr uint8_t kOurs = 0x80;                           // in the tag
constexpr int kTbs = 7;
const char* const kTbName[kTbs] = {"21MS", "43MS", "85MS", "171MS", "341MS", "683MS", "1.4S"};   // a column is 8 << its number frames
constexpr int kSweepFrom = 3;                             // timebases from here sweep
constexpr int kTop = 11, kRows = 21, kMid = kTop + kRows / 2;   // rows 11..31
constexpr int kMeterY = 34, kMeterH = 14;
constexpr int kHist = 256;

recorder::Recorder* rec_;
bool plays;

struct Scope {
  uint8_t src = 0, tb = 1, gain = 0;                      // gain 0 AUTO, k: x 2^(k-1)
  bool fresh = true;                                      // the source or timebase changed: start over
  uint8_t tag = kOurs;
  bool sent = false;                                      // RECORDER was asked for them, at `asked`
  uint64_t asked = 0, metered = 0;
  int16_t hist[kHist][2];                                 // the triggered timebases: the last kHist columns
  int hw = 0, hn = 0;
  int16_t sweep[ui::kW][2];                               // the sweeping ones: the screen as written
  int cursor = 0, sn = 0;
  int auto_g = 64;                                        // AUTO: the gain shown
  bool higher = false;                                    // a higher one is wanted, since:
  uint32_t higher_ms = 0;
  uint8_t last[ui::kBytes];                               // the picture before, for the tiles that change
  ui::Meters m;
};
Scope sc;

void column(int16_t lo, int16_t hi) {
  if (sc.tb >= kSweepFrom) {
    sc.sweep[sc.cursor][0] = lo, sc.sweep[sc.cursor][1] = hi;
    sc.cursor = (sc.cursor + 1) % ui::kW;
    if (sc.sn < ui::kW) ++sc.sn;
  } else {
    sc.hist[sc.hw][0] = lo, sc.hist[sc.hw][1] = hi;
    sc.hw = (sc.hw + 1) % kHist;
    if (sc.hn < kHist) ++sc.hn;
  }
}

// The columns shown: the sweep as written, or the newest window of the history started on a rising crossing of the columns'
// middle (searched over the window before it); fewer than a screen known: from the left
int window(int16_t (*out)[2]) {
  if (sc.tb >= kSweepFrom) {
    memcpy(out, sc.sweep, sizeof sc.sweep);
    return sc.sn;
  }
  const int n = sc.hn < ui::kW ? sc.hn : ui::kW;
  const auto at = [](int i) { return sc.hist[(i + 2 * kHist) % kHist]; };
  int start = sc.hw - n;
  if (sc.hn >= 2 * ui::kW) {
    int peak = 0;
    for (const auto& h : sc.hist) {
      const int a = h[1] > -h[0] ? h[1] : -h[0];
      if (a > peak) peak = a;
    }
    const int thr = peak / 8;
    for (int s = start; s > start - (ui::kW - 1); --s) {
      const int16_t *p = at(s - 1), *q = at(s);
      if ((p[0] + p[1]) / 2 < -thr && (q[0] + q[1]) / 2 >= 0) { start = s; break; }
    }
  }
  for (int i = 0; i < n; ++i) out[i][0] = at(start + i)[0], out[i][1] = at(start + i)[1];
  return n;
}

// AUTO: the peak between half and all of the height, without hunting: a lower gain at once (the trace would clip), a higher one
// only after it has been wanted for a while, one step at a time
int gain(int peak, uint32_t ms) {
  if (sc.gain) return 1 << (sc.gain - 1);
  int want = 1;
  while (want < 64 && peak * 2 * want < 31000) want *= 2;
  if (want <= sc.auto_g) {
    sc.auto_g = want, sc.higher = false;
  } else if (!sc.higher) {
    sc.higher = true, sc.higher_ms = ms;
  } else if (ms - sc.higher_ms >= kAutoUp) {
    sc.auto_g *= 2, sc.higher_ms = ms;
  }
  return sc.auto_g;
}

void pace(uint32_t tiles) {
  const uint32_t least = plays ? kPlaying : kFrame, t = tiles * kTile;
  scope_page::kPage.frame = t > least ? t : least;
}
int changed(const ui::Canvas& c) {                        // tiles, since the picture before
  int n = 0;
  for (int t = 0; t < ui::kTiles; ++t) {
    bool other = false;
    for (int k = 0; k < 8 && !other; ++k) {
      const int b = t % 8 + 8 * (t / 8 * 8 + k);          // (a byte is eight pixels upwards, and eight of them a column)
      other = c.fb[b] != sc.last[b];
    }
    n += other;
  }
  memcpy(sc.last, c.fb, sizeof sc.last);
  return n;
}

void draw(ui::Canvas& c, int page, int npages, uint32_t ms) {
  const char* const name = ui::tap_source_name(sc.src);
  c.clear();
  ui::header(c, "SCOPE", page, npages, name);
  int16_t w[ui::kW][2];
  const int n = window(w);
  int peak = 0;
  for (int i = 0; i < n; ++i) {
    const int a = w[i][1] > -w[i][0] ? w[i][1] : -w[i][0];
    if (a > peak) peak = a;
  }
  const int g = gain(peak, ms), amp = kRows / 2;
  c.hline(0, ui::kW - 1, kMid, ui::kDither);
  for (int i = 0; i < n; ++i) {
    int y0 = kMid - (int)w[i][1] * g * amp / 32768, y1 = kMid - (int)w[i][0] * g * amp / 32768;
    y0 = y0 < kTop ? kTop : y0 > kTop + kRows - 1 ? kTop + kRows - 1 : y0;
    y1 = y1 < kTop ? kTop : y1 > kTop + kRows - 1 ? kTop + kRows - 1 : y1;
    c.vline(i, y0, y1, ui::kOn);
  }
  if (sc.tb >= kSweepFrom)                                // the cursor: two clear columns ahead of the newest
    c.fill(ui::Rect{(int16_t)sc.cursor, (int16_t)kTop, 2, (int16_t)kRows}, ui::kOff);
  sc.m.draw(c, kMeterY, kMeterH, ui::kSlotFree + 8);
  char b[ui::kTextLen + 1];
  sniprintf(b, sizeof b, sc.gain ? "SRC %s  %s  X%d" : "SRC %s  %s  AUTO X%d", name, kTbName[sc.tb], g);
  ui::footer(c, b);
  pace((uint32_t)changed(c));
}

int moved(int v, int d, int n) {
  v += d;
  return v < 0 ? 0 : v >= n ? n - 1 : v;
}
void enc(int e, int delta, bool) {
  const int l = ui::list_turn(e, delta);
  if (e == 0) {
    const int s = moved(sc.src, l, kSources);
    if (s != sc.src) sc.src = (uint8_t)s, sc.fresh = true;
  } else if (e == 1) {
    const int t = moved(sc.tb, l, kTbs);
    if (t != sc.tb) sc.tb = (uint8_t)t, sc.fresh = true;
  } else if (e == 2) {
    sc.gain = (uint8_t)moved(sc.gain, l, 8);
  }
}
bool key(int) { return false; }

void opened() { rec_page::opened(), sc.sent = false; }
void step(uint64_t now) {
  if (sc.fresh) {                                         // what came before is another source's
    sc.fresh = sc.sent = false, sc.tag = (uint8_t)(kOurs | (sc.tag + 1));
    sc.hn = sc.hw = sc.sn = sc.cursor = 0;
    sc.auto_g = 64, sc.higher = false;                    // AUTO settles from the top (down at once)
  }
  if (!sc.sent || now - sc.asked >= kAsk) {
    const uint8_t left = (uint8_t)(sc.src ? sc.src + 1 : 0), right = sc.src ? left : 1;
    const uint8_t m[6] = {'R', 'X', sc.tag, left, right, sc.tb};
    sc.sent = rec_->tell(m, sizeof m), sc.asked = now;
  }
  rec_page::meters(now);
  if (now - sc.metered >= kFrame) {
    uint16_t peaks[ui::kTapCh];
    ui::tap_take_peaks(peaks), sc.m.update(peaks, (uint32_t)(now / 1000)), sc.metered = now;
  }
}

const ui::ExtraPage kScope = {"SCOPE", nullptr, draw, enc, key, 0x07, true, nullptr, nullptr};
}  // namespace

namespace core {
namespace ui {
const char* tap_source_name(int src) {
  static const char* const n[kSources] = {"MAIN", "BD", "SD", "RS/CP", "BT", "LT", "MT/HT", "CH/OH", "CY/CB", "IN L", "IN R"};
  if ((src == 9 || src == 10) && rec_->shown().fx) return src == 9 ? "FX L" : "FX R";
  return n[src < 0 || src >= kSources ? 0 : src];
}
}  // namespace ui
}  // namespace core

namespace scope_page {
pages::Page kPage = {&kScope, 9, kFrame, opened, nullptr, step};

void begin(recorder::Recorder* r) {
  rec_ = r, plays = false;
  sc = Scope();
  memset(sc.last, 0, sizeof sc.last);
  pace(0);
}
void playing(bool on) {
  if (on != plays) plays = on, pace(0);
}
bool msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (n < 4 || d[0] != 'R' || d[1] != 'W' || !(d[2] & kOurs) || who != rec_->recorder()) return false;
  if (sc.fresh || d[2] != sc.tag || n < 4u + 4u * d[3]) return true;
  for (int i = 0; i < d[3]; ++i) {
    int16_t c[2];
    memcpy(c, d + 4 + 4 * i, sizeof c);
    column(c[0], c[1]);
  }
  return true;
}
}  // namespace scope_page
