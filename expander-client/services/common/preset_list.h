// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/preset_list.h - a project's list of presets as a machine holds it (JUNO, 6-OP FM), and how it gets it from
// LIBRARY, which keeps it (../library/preset_lists.h). An instance holds the whole list, so a p-locked PAT plays at its trig
// with no round trip. Messages, `who` 'J' or 'F', numbers little endian:
//   who 'W' u8 row, u32 rev                          to LIBRARY: give me the piece that holds this row. rev: the list it has
//   who 'L' u32 rev, u8 rows, u8 first, u8 count, u16 lanes..., bytes   a piece of the list `rev`: `rows` rows are in the
//                                                    whole list (0: none, PAT picks a built-in); then which of the piece's
//                                                    rows hold something, a bit each, and the bytes of all of them
//   who 'U' u8 by_hand                               the list is another now: ask. by_hand: 1 by an edit, 0 as the project's was read
//   'S' 'N'                                          LIBRARY is new: ask
//   who 'Q' -> who 'V' ...                           what do you play (the machine answers itself)
// One piece is on its way at a time, so a machine that is not called, or 24 that start at once, never fill the box's message
// memory. What is lost is asked for again every svc::kAskAgain chunks.
#pragma once
#include "svc.h"

namespace presets {

constexpr int kRows = 127;             // upstream's lists' most (presets/juno_lib.h, dx7_lib.h: kMaxList)
constexpr int kHead = 9;               // a piece's bytes before its bits
constexpr int kFirstWait = 800;        // chunks (200 ms) a trig waits for a new instance's list; then the built-ins play

constexpr int bits(int rows) { return (rows + 7) / 8; }
constexpr int piece_bytes(int rows, int bytes) { return kHead + bits(rows) + rows * bytes; }
constexpr int kJunoBytes = 18, kJunoPiece = kRows;   // the whole list is a message
constexpr int kFmBytes = 128, kFmPiece = 16;

template <int kBytes, int kPiece>
struct List {
  static constexpr int kPieces = (kRows + kPiece - 1) / kPiece;
  uint8_t b[kRows][kBytes];
  bool used[kRows];
  int rows;                            // 0: PAT picks a built-in
  uint32_t rev;                        // 0: none came yet
  uint32_t have;                       // its pieces that are here
  bool asking, had;                    // had: a list was here whole once
  int again, waited;                   // chunks: until it is asked again; that the instance ran without a list

  void init() { rows = again = waited = 0, rev = have = 0, asking = true, had = false; }
  bool waits() const { return !had && waited < kFirstWait; }
  bool whole() const {
    for (int p = 0; p * kPiece < rows; ++p)
      if (!(have >> p & 1)) return false;
    return true;
  }
  // Once a chunk. row: the one PAT picks, asked for before the others
  void ask(uint8_t who, int row) {
    if (!asking) return;
    if (waited < kFirstWait) ++waited;
    if (again && --again) return;
    int p = (row < rows ? row : rows ? rows - 1 : 0) / kPiece;
    if (rev && !whole())
      for (int k = 0; have >> p & 1 && k < kPieces; ++k) p = (p + 1) * kPiece < rows ? p + 1 : 0;
    const uint8_t m[7] = {who, 'W', (uint8_t)(p * kPiece), (uint8_t)rev, (uint8_t)(rev >> 8), (uint8_t)(rev >> 16), (uint8_t)(rev >> 24)};
    again = exb_send(svc::control_of(), EXB_EV_MSG, 0, 0, m, sizeof m, 0) == 0 ? svc::kAskAgain : 1;
  }
  // A message: -1 not of the list's, 0 nothing to play anew, 1 something of it is. One without bytes was lost while the machine
  // rested in its track's group, and may have been the word that the list is another
  int take(uint8_t who, const uint8_t* d, int n) {
    if (!n || (n >= 2 && ((d[0] == 'S' && d[1] == 'N') || (d[0] == who && d[1] == 'U')))) return asking = true, again = 0, 0;
    if (n < 2 || d[0] != who || d[1] != 'L') return -1;
    if (n < kHead) return 0;
    const uint32_t r = d[2] | (uint32_t)d[3] << 8 | (uint32_t)d[4] << 16 | (uint32_t)d[5] << 24;
    const int all = d[6], first = d[7], count = d[8], bytes = kHead + bits(count) + count * kBytes;
    if (!r || all > kRows || first % kPiece || first + count > all || count != (all - first < kPiece ? all - first : kPiece) || n < bytes) return 0;
    bool news = false;
    if (r != rev) news = !all || rows != all || !rev, rev = r, rows = all, have = 0;
    const uint8_t* on = d + kHead;
    for (int i = 0; i < count; ++i) {
      const uint8_t* from = on + bits(count) + i * kBytes;
      const bool u = on[i / 8] >> (i % 8) & 1;
      news = news || u != used[first + i] || memcmp(b[first + i], from, kBytes);
      used[first + i] = u, memcpy(b[first + i], from, kBytes);
    }
    if (count) have |= 1u << (first / kPiece);
    asking = !whole(), had = had || !asking, again = 0;
    return news;
  }
};

}  // namespace presets
