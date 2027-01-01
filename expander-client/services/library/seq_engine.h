// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/seq_engine.h - a pattern between Play's records and 0.5.3's file (pNNN.sqp), for project bundles. It is
// Play's own code (../play/store.cpp) and upstream's (core/seq/pattern.cpp pack, unpack), compiled into Library a second
// time: one pattern at a time, a record a call; the file is packed or read whole, 18 us on a PC for four tracks of 128
// steps with a note and an FX each, 65 us at the most.
#pragma once
#include <stdint.h>

namespace seq_engine {

constexpr int kFile = 90000;            // the most a file packs to is 82,394 bytes
constexpr uint8_t kNewest = 4;          // the file's versions this build writes: 2, 3 or 4

// The pattern `index` (0..127), whose records are of the box's item `item`
void begin(int index, int item);
int load();                             // 1 more, 0 all of it is here, -1 the records are not in yet
bool kept();                            // after that: the project has a record of it
bool locked();                          // a record of it this build cannot read: it is left as it is
int pack(uint8_t* out, int cap);        // as a file: its length, 0 for a pattern with nothing in it
bool unpack(const uint8_t* d, int n);   // a file in the place of what was loaded; false: this build cannot read all of it
int save();                             // ... into the records that differ: 1 more, 0 done, -1 no room for them

}  // namespace seq_engine
