// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/fm_panel.cpp - a 6-OP FM patch as VOICE draws it on the touchscreen: its algorithm's boxes, levels and
// frequencies. sidecar-firmware ace19d7 core/ui/page_gfx.cpp's table, layout and fm_info(), and pi/engine/voice_pi.cpp's
// fill_fm(); the patch comes from presets.h.
#include <string.h>

#include "touch.h"

extern "C" int sniprintf(char* out, size_t cap, const char* f, ...);   // ../play/libc.cpp

namespace {
// Per algorithm the operators modulating op 1..6 (bit k: op k + 1), the carriers, feedback (src << 4 | dst)
struct Alg {
  uint8_t mod[6], car, fb;
};
const Alg kAlgs[32] = {
    {{2, 0, 8, 16, 32, 0}, 5, 0x66},  {{2, 0, 8, 16, 32, 0}, 5, 0x22},  {{2, 4, 0, 16, 32, 0}, 9, 0x66},
    {{2, 4, 0, 16, 32, 0}, 9, 0x46},  {{2, 0, 8, 0, 32, 0}, 21, 0x66},  {{2, 0, 8, 0, 32, 0}, 21, 0x56},
    {{2, 0, 24, 0, 32, 0}, 5, 0x66},  {{2, 0, 24, 0, 32, 0}, 5, 0x44},  {{2, 0, 24, 0, 32, 0}, 5, 0x22},
    {{2, 4, 0, 48, 0, 0}, 9, 0x33},   {{2, 4, 0, 48, 0, 0}, 9, 0x66},   {{2, 0, 56, 0, 0, 0}, 5, 0x22},
    {{2, 0, 56, 0, 0, 0}, 5, 0x66},   {{2, 0, 8, 48, 0, 0}, 5, 0x66},   {{2, 0, 8, 48, 0, 0}, 5, 0x22},
    {{22, 0, 8, 0, 32, 0}, 1, 0x66},  {{22, 0, 8, 0, 32, 0}, 1, 0x22},  {{14, 0, 0, 16, 32, 0}, 1, 0x33},
    {{2, 4, 0, 32, 32, 0}, 25, 0x66}, {{4, 4, 0, 48, 0, 0}, 11, 0x33},  {{4, 4, 0, 32, 32, 0}, 27, 0x33},
    {{2, 0, 32, 32, 32, 0}, 29, 0x66}, {{0, 4, 0, 32, 32, 0}, 27, 0x66}, {{0, 0, 32, 32, 32, 0}, 31, 0x66},
    {{0, 0, 0, 32, 32, 0}, 31, 0x66}, {{0, 4, 0, 48, 0, 0}, 11, 0x66},  {{0, 4, 0, 48, 0, 0}, 11, 0x33},
    {{2, 0, 8, 16, 0, 0}, 37, 0x55},  {{0, 0, 8, 0, 32, 0}, 23, 0x66},  {{0, 0, 8, 16, 0, 0}, 39, 0x55},
    {{0, 0, 0, 0, 32, 0}, 31, 0x66},  {{0, 0, 0, 0, 0, 0}, 63, 0x66},
};

// Positions: level = the longest chain above a carrier (carriers 0); columns: carriers in operator order, each
// modulator above the first operator it modulates, siblings to the right in the next free column.
struct Layout {
  int8_t col[6], lev[6];
  int ncols, nlev;
};
int place(const Alg& a, int op, int col, int lev, Layout& L, int* next) {
  if (L.col[op] >= 0) return col;
  L.col[op] = (int8_t)col, L.lev[op] = (int8_t)lev;
  if (lev + 1 > L.nlev) L.nlev = lev + 1;
  int c = col;
  bool first = true;
  for (int m = 5; m >= 0; --m)   // the highest-numbered modulator straight above (the DX7's drawings' habit)
    if (a.mod[op] >> m & 1 && L.col[m] < 0) {
      int at = first ? col : (*next)++;
      place(a, m, at, lev + 1, L, next);
      if (at > c) c = at;
      first = false;
    }
  return c;
}
void layout(const Alg& a, Layout& L) {
  memset(L.col, -1, sizeof L.col);
  L.ncols = 0, L.nlev = 1;
  int next = 0;
  for (int op = 0; op < 6; ++op)
    if (a.car >> op & 1) {
      int col = next++;
      place(a, op, col, 0, L, &next);
    }
  L.ncols = next;
}
int of(int v, int hi) { return v < 0 ? 0 : v > hi ? hi : v; }
}  // namespace

namespace touch_voice {
void fm_panel(const uint8_t* b, sidecar_voice_view_t* v) {
  v->fm_alg = v->fm_fb_src = v->fm_fb_dst = -1;
  if (!b) return;                            // an empty slot
  const Alg& a = kAlgs[b[110] & 31];
  Layout l;
  layout(a, l);
  v->fm_alg = b[110] & 31, v->fm_fb = b[111] & 7, v->fm_ncols = l.ncols, v->fm_nlev = l.nlev;
  v->fm_car = a.car, v->fm_fb_src = (signed char)((a.fb >> 4) - 1), v->fm_fb_dst = (signed char)((a.fb & 15) - 1);
  for (int k = 0; k < 6; ++k) {              // the packed voice: OP6's 17 bytes first, OP1's last
    const uint8_t* op = b + (5 - k) * 17;
    v->fm_col[k] = l.col[k], v->fm_lev[k] = l.lev[k], v->fm_mod[k] = a.mod[k], v->fm_out[k] = (unsigned char)of(op[14], 99);
    const int coarse = op[15] >> 1 & 31, base = coarse ? coarse * 100 : 50;
    const unsigned r = (unsigned)(base + base * of(op[16], 99) / 100);   // the ratio x 100
    char* const f = v->fm_freq[k];           // three characters at most
    if (op[15] & 1) sniprintf(f, sizeof v->fm_freq[k], "FIX");
    else if (r >= 995) sniprintf(f, sizeof v->fm_freq[k], "%u", (r + 50) / 100);
    else sniprintf(f, sizeof v->fm_freq[k], "%u.%u", (r + 5) / 100, (r + 5) / 10 % 10);
  }
  for (int k = 0; k < 10; ++k) {
    const char c = (char)(b[118 + k] & 0x7F);
    v->fm_name[k] = c >= 0x20 && c < 0x7F ? c : ' ';
  }
  for (int k = 9; k >= 0 && v->fm_name[k] == ' '; --k) v->fm_name[k] = 0;
}
}  // namespace touch_voice
