// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/pool/pool.h - of upstream core/pool/pool.h (sidecar-firmware ace19d7) what the sample editor takes, and a sample's
// overview over the SRC page: a line is a row of SAMPLES less one; its file is asked for by jobs (../../src_wave.cpp).
#pragma once
#include <stdint.h>

#include "../../../common/row_slots.h"

namespace core {
constexpr int kPool = 127;                    // rows a bank
inline int pool_slot(float smp) { return rows::row_of(smp); }
// (a new file is in the card's index, ../../index.h, as soon as it is written)
inline int pool_card_add(const char*, int, int, uint32_t, uint32_t, uint32_t) { return 0; }

namespace card {
struct FileRec { uint32_t data_offset, data_len, rate; uint16_t format, bits, channels; };
}  // namespace card
struct PoolLine { int folder; uint16_t file; };   // the two name a file; folder < 0: the row has none
struct PoolLines { PoolLine operator[](int l) const; };
inline constexpr PoolLines pool;
constexpr int npool = 8 * kPool;
constexpr bool card_ok = true;
struct File {                                 // read() gives what was fetched, and notes what was not
  int line = -1;
  uint32_t at = 0;
  bool isOpen() const { return line >= 0; }
  void close() { line = -1; }
  bool seekSet(uint64_t to) { return at = (uint32_t)to, true; }
  int read(void* b, int n);
};
bool pool_line_open(int l);                   // false: its header is on its way
struct PoolOpen { bool operator[](int l) const; };
struct PoolRecs { const card::FileRec& operator[](int l) const; };
struct PoolFiles { File operator[](int l) const { File f; f.line = l; return f; } };
inline constexpr PoolOpen pool_open;
inline constexpr PoolRecs pool_recs;
inline constexpr PoolFiles pool_files;
struct Cards {                                // (without a card core: not used here)
  bool file(int, int, card::FileRec*) const { return false; }
  bool open(int, const card::FileRec&, File*) const { return false; }
};
inline constexpr Cards cards;
}  // namespace core
