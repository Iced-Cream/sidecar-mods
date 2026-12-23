// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/index.h - every sample and instrument of the card's shared folder, known by the sha256 of its bytes, so
// that a pool finds its files again after a move. Replaces sidecar-firmware ace19d7 core/lib/library.cpp; resolve() decides
// as upstream's. What is different here:
//
//   walk    by the runtime's folder lists (exb_file_list), one job at a time, once an instance and again when files came.
//           The runtime reads the card; a step takes a bounded bite of what it gave.
//   hashes  by the runtime too (exb_file_hash), one file at a time: first what a row or a pick asks for, then the rest.
//           While the box plays only the first. A file whose size and time are as the index has them is not hashed again.
//           A take of the recorder's (Recordings/) only when a row or a pick asks: gigabytes nobody may ever pick. One that
//           a computer moved is therefore not found again by its content, unless a row had it.
//   kept    in the mod's own folder in shards of 128 files, "library/000" on, each written whole when something in it
//           changed: no log to compact, and a power cut loses the last few hashes at most.
//   room    for 16384 files and 1024 folders; what is beyond is played by its path, UNVERIFIED (upstream: 400000).
#pragma once
#include <stdint.h>

#include "exb.h"
#include "text.h"

namespace card {

enum State : uint8_t { kPending = 0, kExact, kMoved, kUnverified, kChanged, kMissing };   // upstream's lib::State
enum Phase : uint8_t { kOff = 0, kLoading, kWalking, kHashing, kReady };
constexpr int kPath = 121;             // with the end: as long as the runtime takes
constexpr int kFiles = 16384, kFolders = 1024, kShard = 128, kShards = kFiles / kShard;
constexpr int kPage = 64;              // a folder's entries asked for at a time
constexpr int kAsked = 64;             // files to hash before the rest
constexpr int kNone = 0xFFFF;

struct File {
  uint8_t sha[32];
  uint64_t size;                       // ~0: it came, and no walk has seen it yet
  uint32_t time;                       // the card's (exb_file)
  uint16_t next_path, next_sha;        // in their chains
  uint8_t flags, seen;                 // seen: the walk that found it last
  char path[kPath];
};
enum : uint8_t { kUsed = 1, kLive = 2, kHashed = 4, kUnreadable = 8 };   // live: on the card as far as is known

struct Index {
  File f[kFiles];
  uint16_t by_path[kFiles], by_sha[kFiles];   // chains by hash
  char folder[kFolders][kPath];
  int files, folders;                  // the slots taken at some time; the folders found by this walk
  int live, unhashed, unreadable;      // counted as they change
  uint32_t gen;                        // changes: rows are to be resolved again
  uint32_t skipped;                    // no room for them, or a path too long
  uint8_t phase, walk;                 // the walk's number
  bool whole;                          // a walk was finished: what is not here is not on the card
  bool again;                          // files came: walk once more
  bool sweeping;
  bool broken;                         // a folder could not be read: this walk says nothing of what is gone
  uint64_t again_at;

  // The jobs, each with its handle, 0 none
  uint64_t hash_at;                    // not before: the runtime refused one
  uint8_t refused;
  int list_job, hash_job, card_job;    // card_job: a shard read or written
  int at_folder, page_n, page_at, sweep_at;
  uint32_t page_from;
  bool page_end;
  struct exb_file page[kPage];
  int hashing;                         // the file, kNone none
  bool stale;                          // it came anew meanwhile: what comes is not its hash
  uint8_t sum[32];
  int next_hash, asked_n;              // the files before next_hash are hashed or cannot be
  uint16_t asked[kAsked];
  int shard, shard_at, shard_n;        // the one being loaded
  uint32_t dirty[kShards / 32];
  uint64_t dirty_at;                   // the first change not written, 0 none
  uint8_t buf[4 + kShard * (46 + kPath)];

  void init();
  void start();                        // the first load; before it nothing is known
  void rescan(uint64_t now);           // a walk, a little later: files come in groups
  void touched(const char* path, bool there, uint64_t now);   // a file came or went
  void renamed(const char* from, const char* to, uint64_t now);   // a file or a folder, by this service
  bool done(const struct exb_event& e);    // EXB_EV_DONE: false: not one of its jobs
  void step(uint64_t now, bool playing);
  uint32_t due(uint64_t now, bool playing) const;   // microseconds until step() has work, ~0u: with its next event

  int find(const char* path) const;    // -1: not on the card, as far as is known
  int find_sha(const uint8_t* sha, const char* near) const;   // the copy in its folder, else the nearest, else by name
  bool sure() const { return whole && !skipped; }   // a file that is not here is not on the card
  bool hashed(int i) const { return f[i].flags & kHashed; }
  void hash_soon(int i);
  bool hash_wanted(int i) const;       // asked for, or under way
  // Where a reference is now: a sha256 (null not known), its size, and the path it had. *at: the file, -1 none
  State resolve(const uint8_t* sha, uint64_t size, const char* path, int* at) const;
  void status(txt::Out* o) const;

 private:
  bool take(int i) const { return txt::starts_nocase(f[i].path, "/shared/Recordings/"); }   // not hashed unasked, not counted
  void to_hash(int i, int by) { unhashed += take(i) ? 0 : by; }
  int slot();
  int add(const char* path);
  void drop_sha(int i);
  void set_sha(int i, const uint8_t* sha);
  void unlink_path(int i);
  void gone(int i);
  void seen_file(const char* path, uint64_t size, uint32_t time);
  void walk_start();
  void walk_step();
  void take_page();
  void hash_next(uint64_t now, bool playing);
  void load_step();
  bool parse(const uint8_t** p, const uint8_t* end);
  void save(uint64_t now);
  void mark(int i, uint64_t now);
  bool any_dirty() const;
};

uint32_t key_of(const char* path);     // without case, never 0
const char* state_text(int s);
int cmp_nocase(const char* a, const char* b);

}  // namespace card
