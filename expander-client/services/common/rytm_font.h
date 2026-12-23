// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/rytm_font.h - the words of a page in the Rytm's own font (decided 2026-12-22).
//
// Upstream sends the Rytm the words and the Rytm draws them. SCREEN carries pixels only, so here the mod sends the
// service the font: it has the Rytm's own text routine draw each character into a bitmap of the mod's and reads that.
// The glyphs are in memory only, on the Pi as in the mod: no file, record or repository ever has them.
//
//   63 01 <first character> <gap> <glyph>...     glyph: <width 0..7> <advance 0..15> <width columns, bit 0 the top row>
//
// The glyphs are of the characters from the first one on, in as many messages as the mod likes. gap: how many pixels
// narrower than its characters' advances the Rytm makes a text's box. The font is used when 0x20 to 0x5F are all there
// (upstream's pages are in upper case), and then stays: a page may be drawing with it.
#pragma once
#include <stdint.h>
#include <string.h>

#include "exb.h"
#include "ui/ui.h"

namespace rytm_font {
constexpr int kOp = 0x63, kFirst = 0x20, kLast = 0x5F, kCount = kLast - kFirst + 1, kMaxW = 7, kMaxAdvance = 15;
struct Glyph {
  uint8_t w, advance, col[kMaxW];
};
struct Table {
  Glyph g[kCount];
  uint64_t have;
  uint8_t gap;
  bool whole;                                // read by draw(): set last
};
inline Table table;

inline bool whole() { return __atomic_load_n(&table.whole, __ATOMIC_ACQUIRE); }

// The step: a message's bytes after <op> 01. True: the font is whole now, and was not before
inline bool take(const uint8_t* b, int n) {
  if (whole() || n < 2) return false;
  int c = b[0];
  table.gap = b[1];
  for (int at = 2; at + 2 <= n && c <= kLast; ++c) {
    const int w = b[at], advance = b[at + 1];
    if (w > kMaxW || advance > kMaxAdvance || at + 2 + w > n) return false;
    if (c >= kFirst) {
      Glyph& g = table.g[c - kFirst];
      g.w = (uint8_t)w, g.advance = (uint8_t)advance;
      memcpy(g.col, b + at + 2, (size_t)w);
      table.have |= 1ull << (c - kFirst);
    }
    at += 2 + w;
  }
  if (table.have != ~0ull) return false;
  __atomic_store_n(&table.whole, true, __ATOMIC_RELEASE);
  return true;
}

inline const Glyph& glyph(char c) { return table.g[(c >= kFirst && c <= kLast ? c : '?') - kFirst]; }

// draw(): upstream's preview() with this font: c's pixels, and over them its texts, each in its box
inline void preview(const core::ui::Canvas& c, uint8_t out[core::ui::kBytes]) {
  using namespace core::ui;
  if (!whole()) return core::ui::preview(c, out);
  static Canvas v;
  memcpy(v.fb, c.fb, kBytes);
  v.unclip();
  for (const TextItem& t : c.txt) {
    if (!t.s[0]) continue;
    int w = -table.gap;
    for (const char* s = t.s; *s; ++s) w += glyph(*s).advance;
    if (w <= 0) continue;
    int x = text_left(t, w);
    const Rect box = {(int16_t)x, (int16_t)t.y, (int16_t)w, (int16_t)kRSmall.h};
    v.fill(box, kOff);
    for (const char* s = t.s; *s; x += glyph(*s++).advance) v.blit(glyph(*s).col, glyph(*s).w, kRSmall.h, x, t.y, kOn);
    if (t.flags & kTextInvert) v.invert(box);
  }
  memcpy(out, v.fb, kBytes);
}

// draw(): a page as it is on the box's screen, into the runtime's canvas, if that is this screen's
inline bool fits(const struct exb_canvas& to) { return to.width == core::ui::kW && to.height == core::ui::kH && to.format == EXB_PIX_BITS(1); }
inline void show(const core::ui::Canvas& page, const struct exb_canvas& to) {
  using namespace core::ui;
  static uint8_t seen[kBytes];
  rytm_font::preview(page, seen);
  uint8_t* rows = (uint8_t*)to.pixels;
  for (int y = 0; y < kH; ++y)
    for (int x = 0; x < kW; x += 8) {
      uint8_t b = 0;
      for (int k = 0; k < 8; ++k) b = (uint8_t)(b << 1 | (seen[(7 - (y >> 3)) + 8 * (x + k)] >> (y & 7) & 1));
      rows[y * to.stride + x / 8] = b;
    }
}
}  // namespace rytm_font
