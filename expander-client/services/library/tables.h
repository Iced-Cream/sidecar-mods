// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/tables.h - the WAVETABLES rows' content (port plan WP5.2): a table's file read from the card, each of its
// frames worked out into ten mip levels (levels.h), and the WAVETABLE voices told where they are. The messages are at the
// top of library_svc.cpp.
//
// Replaces the loading half of sidecar-firmware ace19d7 core/wavetable/wavetable.cpp (start_load to step_norm, resident,
// table_busy, free_slot). Its rules kept: four tables at a time, every voice's A before any B, a table no voice has goes
// first and the one longest unused of those, a file of 8 MB at most, a table that failed is tried again when a voice picks it
// again. Different here:
//
//   memory  the tables are slots of this service's own sample block, filled with exb_pool_fill (decided 2026-12-22); a voice
//           reads them with exb_pool_pcm, as floats. With less memory than it wants the service has fewer slots, or none.
//   steps   a frame is a few dozen steps' work, not one's.
//   full    when every slot is some voice's, one that is only played still, by voices that have another row by now, is given
//           up, and they play BASIC until theirs is in. Upstream waits for ever then: four tracks with a table each could
//           not change to a fifth.
//   content a slot's file is known by its sha256 once the card's index has it, so a file that moved is not read again.
#pragma once
#include "exb.h"
#include "levels.h"
#include "pools.h"
#include "voices.h"

namespace tables {

constexpr int kSlots = 4, kVoices = 32;
constexpr uint32_t kFileMax = 8u << 20;    // a table's file at most (upstream)
constexpr uint32_t kTableBytes = (uint32_t)core::wt::kMaxFrames * core::wt::kFrameFloats * 4;
constexpr uint32_t kStride = (kTableBytes + 4 + 63) & ~63u;   // (the runtime's guard frame)
constexpr uint32_t kFileBytes = (kFileMax + 1 + 63) & ~63u;   // (one byte more: is it longer?)
constexpr uint32_t kBlock = kFileBytes + kSlots * kStride;    // the service's sample block: the file, then the tables
constexpr int kFileSlot = kSlots;          // the pool slot that holds the file while it is read
enum Kind : uint8_t { kSilent = 0, kBuiltin, kLoading, kTable, kFailed };   // what 'W' 'T' says of a row

struct Slot {
  bool ready, has_sha;
  uint16_t frames;
  uint64_t used;                           // when a voice last asked for it
  uint8_t sha[32];
  const float* mem;                        // the frames, while it is ready
  uint64_t made;                           // when it was
  char path[pools::kPath];                 // empty: nothing
};
struct Voice {
  uint16_t inst, a, b;                     // the rows it has, codes, 0 none
  uint8_t req, part, uses;                 // uses: the slots it plays, a bit each
  uint8_t gone;                            // slots to tell it of that are another table's now
  bool on, from, news;                     // news: it is to forget what it was told of card rows
};
struct Tables {
  enum : uint8_t { kIdle = 0, kRoom, kRead, kBuild, kScale };
  pools::Pools* list;
  Voice v[kVoices];
  Slot slot[kSlots];
  uint32_t bad[pools::kCodes / 32];        // the rows whose file made no table
  uint8_t st;
  uint8_t tries;
  int to, code;                            // the slot being filled, the row it is for
  int job;
  uint64_t retry_at, checked;
  uint8_t* raw;                            // the file
  float* data;                             // the table
  uint32_t got;
  core::wavread::Info info;
  int size, frames, at;                    // a frame's samples, how many frames, the one being done
  float peak, gain;
  bool in_frame;
  bool again;                              // its file is another since it was read
  levels::Frame frame;

  void init(pools::Pools* l);
  bool msg(uint16_t who, const uint8_t* d, uint32_t n);   // a voice's 'W' 'W'; false: another message
  bool done(const struct exb_event& e);    // EXB_EV_DONE: false: not its job
  void step(uint64_t now);
  uint32_t due(uint64_t now) const;        // as pools::Pools::due
  int users(int code) const;               // the voices that have the row as their A (upstream's count)
  bool failed(int code) const { return bad[code / 32] >> (code % 32) & 1; }
  int resident(int code) const;            // the slot that has the row's table, -1 none
  void moved(int code);                    // the row has another entry now, or its file is there again
  void files_came();                       // a file that made no table may be another now
  void replaced(const char* path);         // another file is there: a table made from it is made again
  void lists_in();                         // the project's lists are read

 private:
  int voice(uint16_t who);
  void voices_check();
  const pools::Entry* file(int code) const;   // the row's entry if it is a file that can be there
  bool busy(int s, bool plays) const;      // a voice has its row, or (plays) only plays it still
  bool is_bad(int code) const { return bad[code / 32] >> (code % 32) & 1; }
  void tell(int k, int code);
  void news(uint8_t gone);
  void choose();
  void take();                             // the file is read: what is in it
  void fail(const char* why);
};

}  // namespace tables
