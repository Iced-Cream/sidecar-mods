// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/pool_rows.cpp - Play's copy of the project's POOL lists, as far as FILL's page shows them: a row's type and
// name; of its JUNO and 6-OP FM presets, lists 3 and 4 in the same messages; and of the last quick load on each track. Library has the lists (../library/library_svc.cpp has the messages); it is asked for them a piece at a time, once
// it is there and again whenever it says that a list changed.
#include <string.h>

#include "exb.h"
#include "lib/pools.h"
#include "page.h"
#include "platform.h"
#include "presets/preset_index.h"
#include "requests.h"

namespace core {
namespace pools {
namespace {
constexpr uint32_t kAgainMs = 1000;          // no answer for so long: asked again,
constexpr int kTries = 5;                    // ... so often, then not before the page opens or Library is another
constexpr int kEnd = 0x3FFF;
uint8_t types[kLists][kCodes];               // an empty row is this byte alone: a list is emptied in a step
Entry rows[kLists][kCodes];                  // the others
constexpr int kPresets = 2, kAll = kLists + kPresets, kPresetRows = 127;   // (../common/preset_list.h's rows)
struct Preset {
  bool used;
  char name[24];
} preset[kPresets][kPresetRows];
int presets_n[kPresets];                     // rows up to the last that holds something; 0: the built-ins play
Batch batches[12];
uint32_t gen;                                // counts the pieces taken
uint8_t want;                                // the lists to be read, a bit each
int list = -1, from;                         // the one being read, -1 none, and its next piece
bool asked;                                  // that piece is
int tries, lib = -1;                         // Library's handle, -1 not there
uint32_t asked_ms;

int u14(const uint8_t* b) { return (b[0] & 127) | (b[1] & 127) << 7; }
void clear(int l, int a, int b) {            // rows a .. b - 1
  memset(types[l] + a, kEmpty, (size_t)(b - a));
  for (a = (a + kRows - 1) / kRows * kRows; a < b; a += kRows) types[l][a] = kOff;
}
int codes(int l) { return l < kLists ? kCodes : kPresetRows; }
void clear_presets(int k, int a, int b) {
  memset(preset[k] + a, 0, sizeof preset[k][0] * (size_t)(b - a));
}
void count_presets(int k) {
  int n = kPresetRows;
  while (n && !preset[k][n - 1].used) --n;
  presets_n[k] = n;
}
void all() { want = (1 << kAll) - 1, list = -1, asked = false, tries = 0; }
}  // namespace

const Entry& at(int l, int code) {
  static const Entry none = {}, off = {kOff, ""};
  if (l < 0 || l >= kLists || code < 0 || code >= kCodes || types[l][code] == kEmpty) return none;
  return types[l][code] == kOff ? off : rows[l][code];
}
void row_text(int c, char out[5]) {          // (upstream core/lib/pools_fmt.cpp)
  const int r = c % kRows;
  out[0] = (char)('A' + c / kRows % kBanks), out[1] = (char)('0' + r / 100), out[2] = (char)('0' + r / 10 % 10);
  out[3] = (char)('0' + r % 10), out[4] = 0;
}

void reset() {
  for (int l = 0; l < kLists; ++l) clear(l, 0, kCodes);
  for (int k = 0; k < kPresets; ++k) clear_presets(k, 0, kPresetRows), presets_n[k] = 0;
  for (Batch& b : batches) b = {-1, 0, 0};
  lib = -1, ++gen, all();
}
void grants() {
  int first, count;
  const int now = exb_part(req::kLibrary, -1, &first, &count) == 0 ? first : -1;
  if (now != lib) lib = now, all();
}
bool ready() { return !want; }
uint32_t changes() { return gen; }
void ask_again() { tries = 0; }
bool busy() { return asked; }

void message(const uint8_t* d, int n) {
  if (n < 3 || d[0] != 'P') return;
  if (d[1] == 'S') {                         // these lists changed: from their start
    want |= d[2] & ((1 << kAll) - 1), tries = 0;
    if (list >= 0 && d[2] >> list & 1) list = -1, asked = false;
    return;
  }
  if (d[1] == 'Q') {                         // the last quick load: a track, the list, its first and last row
    if (n >= 8 && d[2] < 12) batches[d[2]] = {d[3], u14(d + 4), u14(d + 6)};
    return;
  }
  // 'P' 'N' list, first code, the next piece's first (kEnd: none), then the rows that hold something: code, type, the
  // name's length, name
  if (d[1] != 'N' || n < 7 || !asked || d[2] != list || u14(d + 3) != from) return;
  const int next = u14(d + 5), end = next == kEnd ? codes(list) : next, k = list - kLists;
  if (end <= from || end > codes(list)) return;
  k < 0 ? clear(list, from, end) : clear_presets(k, from, end);
  for (int i = 7, len; i + 4 <= n; i += 4 + len) {
    const int c = u14(d + i);
    len = d[i + 3];
    if (c < from || c >= end || len >= kName || i + 4 + len > n) break;
    if (k >= 0) {
      Preset& p = preset[k][c];
      p.used = true, memcpy(p.name, d + i + 4, (size_t)len < sizeof p.name ? (size_t)len : sizeof p.name - 1);
      continue;
    }
    Entry& e = rows[list][c];
    types[list][c] = e.type = d[i + 2], memcpy(e.name, d + i + 4, (size_t)len), e.name[len] = 0;
  }
  asked = false, tries = 0, from = next, ++gen;
  if (k >= 0) count_presets(k);
  if (next == kEnd) want &= (uint8_t)~(1 << list), list = -1;
}

// The next piece, if one is wanted and none is on its way
void tick(uint32_t ms) {
  if (!want || lib < 0 || (asked && ms - asked_ms < kAgainMs)) return;
  asked = false;
  if (tries >= kTries) return;
  if (list < 0) list = __builtin_ctz(want), from = 0;
  const uint8_t m[5] = {'P', 'N', (uint8_t)list, (uint8_t)(from & 127), (uint8_t)(from >> 7)};
  asked = true, asked_ms = ms, ++tries;
  exb_send(lib, EXB_EV_MSG, 0, 0, m, sizeof m, 0);
}
Batch batch(int t) { return t >= 0 && t < 12 ? batches[t] : Batch{-1, 0, 0}; }
}  // namespace pools

// (upstream core/presets/preset_index.cpp)
namespace presets {
int rows(int kind) { return pools::presets_n[kind] ? pools::presets_n[kind] : built_in_rows(kind); }
bool row_used(int kind, int r) { return r >= 0 && r < rows(kind) && (!pools::presets_n[kind] || pools::preset[kind][r].used); }
const char* row_name(int kind, int r, char* b, int cap) {
  if (!pools::presets_n[kind]) return built_in_name(kind, r, b, cap);
  return sniprintf(b, (size_t)cap, "%s", row_used(kind, r) ? pools::preset[kind][r].name : "(empty)"), b;
}
}  // namespace presets
}  // namespace core
