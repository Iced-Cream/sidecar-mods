// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/lib/pools.h - of upstream core/lib/pools.h and library.h (sidecar-firmware ace19d7), what the POOL page
// and the sample editor call. The lists are ../../pools.h's; ../../lists_page.cpp is between the two.
#pragma once
#include <stdint.h>

#include "library.h"

namespace core {
namespace lib {
enum State : uint8_t { kPending = 0, kExact, kMoved, kUnverified, kChanged, kMissing };
}  // namespace lib
namespace pools {
enum List : int { kSamples = 0, kTables = 1, kInstr = 2, kLists = 3 };
enum Type : uint8_t { kEmpty = 0, kOff, kSample, kInput, kBuiltin, kInstrument };
enum Confirm : int { kAsk = 0, kConfirmed = 1 };
enum Result : int { kOk = 0, kExisting, kPending, kErrFull = 105, kErrPath = 107, kErrUsed = 109, kErrPlaying = 110 };   // the ones they tell apart (../../lists_page.cpp)
constexpr int kBanks = 8, kRows = 128, kCodes = kBanks * kRows;
inline int code(int bank, int row) { return (bank & 7) * kRows + (row & 127); }
inline int bank_of(int c) { return c >> 7 & 7; }
inline int row_of(int c) { return c & 127; }

struct Entry {
  uint8_t type, st, ch;
  const char *name, *path;
  struct { uint64_t size; } ref;
};
inline bool has_file(const Entry& e) { return e.type == kSample || e.type == kInstrument; }
struct Ram {
  uint64_t budget, used, tables;
  uint8_t pct;
};

const char* project();                       // changes with each project
const Entry& at(int list, int code);         // good until the next call
Ram ram();
bool resident(int list, int code);
bool in_use(int list, int code);
bool playing();
int unload(int list, int code, int confirm);
int set_file(int list, int code, const char* path, int* out, int confirm);
int set_special(int list, int code, int type, int id, int confirm);
int add_file(int list, int bank, const char* path, int* out);
int add_take(int list, const char* path, int* out);
void row_text(int code, char out[5]);
const char* result_text(int r);
bool undo(int list);
int select_unused(int list, int16_t* out, int max);
void shown(int list, int bank);
int shown_bank(int list);
// For the list on knob A (../../bank_list.h)
bool locked(int list);
void seen(int list, int code);               // a row chosen there
int users(int list, int code);
int find_hash(int list, const lib::Ref& ref);   // the row with this file, -1
bool pending();                              // a row's file is still being read
}  // namespace pools
}  // namespace core
