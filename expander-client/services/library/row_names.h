// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/row_names.h - what the Rytm's own pages call a row: 'P' 'E' of the mod (../../box/row_names.c has the messages),
// a bank of a list at a time, or a whole list of presets. The names are as sidecar-firmware ace19d7 sends them (core/ui/
// page_wavegrain.cpp src_names_tick, core/pool/pool.cpp send_juno_names and send_fm_names): in capitals for the lists of files,
// "!kick" while the file is missing and "~kick" when it is another now. Cut to what a knob shows.
#pragma once
#include <string.h>

#include "exb.h"
#include "pools.h"
#include "presets.h"

namespace row_names {
constexpr int kText = 9, kPiece = 240, kHead = 7, kLists = pools::kLists + presets::kKinds;
constexpr uint32_t kAgainUs = 2000;          // the box had no room

struct Names {
  struct { bool on; uint8_t list, bank, row; } ask[2];   // the mod keeps two banks
  const pools::Pools* lists;
  const presets::Presets* pre;

  void init(const pools::Pools* l, const presets::Presets* p) { memset(ask, 0, sizeof ask), lists = l, pre = p; }
  bool msg(const uint8_t* d, uint32_t n) {
    if (n < 4 || d[0] != 'P' || d[1] != 'E') return false;
    if (d[2] >= kLists || d[3] >= (d[2] < pools::kLists ? pools::kBanks : 1)) return true;
    int k = 0;
    while (k < 2 && !(ask[k].on && ask[k].list == d[2] && ask[k].bank == d[3])) ++k;
    if (k == 2) k = ask[0].on;
    return ask[k] = {true, d[2], d[3], 0}, true;
  }
  bool ready(int k) const { return ask[k].on && (ask[k].list < pools::kLists ? lists->ready() : pre->lists.ready()); }
  int total(int k) const {
    if (ask[k].list < pools::kLists) return pools::kRows;
    const int kind = ask[k].list - pools::kLists;
    return kind == presets::kJuno && pre->lists.built_in(kind) ? 0 : pre->lists.rows(kind);
  }
  int text(int k, int row, char* to) const { // its length, 0 none
    const int list = ask[k].list;
    char b[48] = "";
    const char* s = b;
    char mark = 0;
    if (list >= pools::kLists) {
      if (pre->lists.row_used(list - pools::kLists, row)) pre->lists.row_name(list - pools::kLists, row, b);
    } else {
      const pools::Entry& e = lists->e[list][pools::code(ask[k].bank, row)];
      if (!row || e.type == pools::kOff || e.type == pools::kEmpty) return 0;
      s = e.name, mark = !pools::has_file(e) ? 0 : e.st == card::kMissing ? '!' : e.st == card::kChanged ? '~' : 0;
    }
    int n = 0;
    if (mark) to[n++] = mark;
    for (; n < kText && *s; ++n, ++s) to[n] = *s < ' ' || *s > '~' ? '_' : list < pools::kLists && *s >= 'a' && *s <= 'z' ? (char)(*s - 32) : *s;
    return n;
  }
  void step() {                              // a piece of each
    for (int k = 0; k < 2; ++k) {
      if (!ready(k)) continue;
      const int all = total(k);
      int row = ask[k].row, n = kHead;
      if (row > all) row = 0;                // (the list got shorter: the mod hears of that, and asks again)
      uint8_t m[kPiece] = {'P', 'E', ask[k].list, ask[k].bank, (uint8_t)all, (uint8_t)row, 0};
      for (; row < all && n + 1 + kText <= kPiece; ++row) m[n] = (uint8_t)text(k, row, (char*)m + n + 1), n += 1 + m[n], ++m[6];
      if (exb_tell(m, n) != 0) continue;
      ask[k].row = (uint8_t)row, ask[k].on = row < all;
    }
  }
  uint32_t due() const { return ready(0) || ready(1) ? kAgainUs : ~0u; }
};
}  // namespace row_names
