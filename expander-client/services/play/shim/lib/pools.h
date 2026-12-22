// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/shim/lib/pools.h - upstream core/lib/pools.h as FILL reads it: the project's POOL lists, a row's type and
// name. They are Library's; Play keeps a copy of what it was told of them (../../pool_rows.cpp).
#pragma once
#include <stdint.h>

namespace core {
namespace pools {
enum List : int { kSamples = 0, kTables = 1, kInstr = 2, kLists = 3 };
enum Type : uint8_t { kEmpty = 0, kOff, kSample, kInput, kBuiltin, kInstrument };   // Library's too
constexpr int kBanks = 8, kRows = 128, kCodes = kBanks * kRows;
constexpr int kName = 40;
struct Entry {
  uint8_t type;
  char name[kName];
  static constexpr int ref = 0;              // a row's file is Library's to read: FILL asks for none (pool/pcache.h)
  static constexpr char path[1] = "";
};
inline bool has_file(const Entry& e) { return e.type == kSample || e.type == kInstrument; }
const Entry& at(int list, int code);
void row_text(int code, char out[5]);        // "A001"
}  // namespace pools
}  // namespace core
