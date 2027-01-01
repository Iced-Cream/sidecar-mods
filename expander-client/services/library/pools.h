// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/pools.h - the project's three POOL lists, SAMPLES (DSP SAMPLE's, SAMPLER's, GRANULAR's and CHOP's
// rows), WAVETABLES and INSTRUMENTS: 8 banks of 127 rows each, a row's code bank * 128 + row, row 0 OFF. Replaces
// sidecar-firmware ace19d7 core/lib/pools.cpp and pools_fmt.cpp: the entries, the template, the edits with their guards
// (P3), the used set, one level of undo, the console's words and the web's bank. What is different here:
//
//   kept    in records of the project (RECORDS, scope 0) in place of /.rytm/projects/<KEY>/*.pool.txt: a pool goes with
//           the Rytm's own save, reload and copy of a project. Half a bank a record (keys and layout: pools.cpp), so an
//           edit writes one of them, in the step that made it. A record of a newer version, or a damaged one, locks its
//           list: nothing of the list plays from it, is edited or is written over.
//   files   are known by the sha256 of their bytes, as upstream, once the card's index (index.h) has it, and by their
//           path until then, "/shared/Samples/kick.wav". A row whose file moved takes the new path at once.
//   members of an instrument are not in the list, only how many they are: instruments.h has them.
#pragma once
#include <stdint.h>

#include "index.h"
#include "text.h"

namespace pools {

enum List : int { kSamples = 0, kTables = 1, kInstr = 2, kLists = 3 };
enum Type : uint8_t { kEmpty = 0, kOff, kSample, kInput, kBuiltin, kInstrument };
enum Result : int {   // upstream's, the ones there is a use for
  kOk = 0, kExisting, kErrOff, kErrBuiltin, kErrType, kErrFull, kErrLocked, kErrPath, kErrRow, kErrUsed, kErrPlaying,
  kErrEmpty, kPending, kErrBusy   // an instrument's: its .sfz is read first; too many are
};
enum Confirm : int { kAsk = 0, kConfirmed = 1, kForced = 2 };
constexpr int kBanks = 8, kRows = 128, kCodes = kBanks * kRows;
constexpr int kName = 40, kPath = card::kPath;   // with the end (upstream's paths: 159)
constexpr int kInputs = 10;
constexpr int kHalves = 2 * kBanks;       // a list's records
constexpr int kRecord = 16383;            // a record's bytes at most

inline int code(int bank, int row) { return (bank & 7) * kRows + (row & 127); }
inline int bank_of(int c) { return c >> 7 & 7; }
inline int row_of(int c) { return c & 127; }

struct Entry {
  uint8_t type, id;       // id: an input's or a built-in's
  uint8_t st;             // a file's card::State
  uint8_t ch;             // a file's channels, frames and rate as the pool found them, 0 not known
  uint32_t frames, rate;  // (an instrument's frames: its samples)
  uint64_t size;          // the file's, 0 not known
  uint8_t sha[32];
  bool has_sha;
  bool ram;               // always in RAM: MULTISAMPLE holds the row's instrument whole
  char name[kName];
  char path[kPath];
};
inline bool has_file(const Entry& e) { return e.type == kSample || e.type == kInstrument; }

struct Pools {
  Entry e[kLists][kCodes];
  uint32_t key[kLists][kCodes];           // a file's path in a word, so that looking for one reads 4 KB, 0 no file
  uint32_t sum[kLists][kCodes];           // and four bytes of its sha256, 0 not known
  uint16_t used[kLists][kCodes];          // times seen playing in this project
  struct {
    bool locked, own, undo;               // own: the project has a list of its own (else the template)
    bool ram_all;                         // every row always in RAM
    uint32_t dirty;                       // the halves to write, bit kHalves: that there is a list
    uint32_t soft;                        // those with only a hash or a place that is new: written once the box stops
    uint8_t fails;
    uint8_t shown;                        // the bank last shown: where a take goes
    int16_t undo_code;
    Entry undo_e;
    const char* why;
  } l[kLists];
  uint32_t loads;                         // changes with each project
  int load;                               // the next record to read, -1 all in, past them: old_lists.h is reading
  bool wait;                              // ... once the records are in (EXB_EV_PROJECT)
  bool used_dirty;
  uint64_t used_at;                       // when it changed
  bool ram_dirty;                         // what is always in RAM is to be written
  int tell_list, tell_at, tell_end;       // "list": the next row for the log, and where it ends
  uint64_t retry_at;                      // a write the runtime refused: not before
  uint32_t changed;                       // the lists changed since the last take_changed()
  // Told of a row whose entry is another now, or none. Set once.
  void (*moved)(void* ctx, int list, int code);
  int (*users)(void* ctx, int list, int code);   // the voices that have the row
  void (*refound)(void* ctx, int list, int code);   // its file is there again, or elsewhere: the same content
  bool (*read_sfz)(void* ctx, int code, int bank, const char* path, int confirm, bool take);   // instruments.h; read_done() then
  bool (*take_old)(void* ctx, const char* key);   // old_lists.h: a 0.5.3 project's lists, null: this project's; true: on its way
  bool (*fill)(void* ctx, int list, int bank, const char* folder);   // fill.h
  void* ctx;
  card::Index* idx;
  uint32_t gen;                           // the index's that the rows were last resolved by
  int at_row;                             // how far that is, over all lists, -1 done

  void init();
  void reload();                          // the project's records are in, or another project's
  void step(uint64_t now, bool playing);  // one record read or written at most
  uint32_t due(uint64_t now, bool playing) const;   // microseconds until step() has something to do, ~0u nothing
  bool ready() const { return load < 0; }
  uint32_t take_changed() { const uint32_t c = changed; return changed = 0, c; }

  int count(int list) const;
  int first_free(int list, int bank) const;
  int find(int list, const char* path) const;
  bool in_use(int list, int c) const { return used[list][c] || users(ctx, list, c) > 0; }
  void seen(int list, int c, uint64_t now);
  bool always_ram(int list, int c) const { return l[list].ram_all || e[list][c].ram; }
  void set_ram(int list, int c, bool on); // c -1: the whole list
  void info(int list, int c, uint32_t frames, uint32_t rate, int ch);   // what BOX POOL read in the file

  // An instrument's .sfz was read (Instruments::read): into its row as upstream does then, with a line in the log
  void read_done(int code, int bank, const char* path, int confirm, bool take, bool playing, bool good, int regions, int samples,
                 const char* why);
  void members(int list, int c, int n);   // its samples, as its .sfz has them now
  int set_file(int list, int c, const char* path, int* out, int confirm, bool playing);
  int add_file(int list, int bank, const char* path, int* out, bool playing);
  int add_take(int list, const char* path, int* out, bool playing);
  int set_special(int list, int c, int type, int id, int confirm, bool playing);
  int unload(int list, int c, int confirm, bool playing);
  int accept(int list, int c);            // a CHANGED row takes its file's content; its state then
  bool undo(int list);

  // A 0.5.3 project's list, for the lists the project has none of its own of (old_lists.h). They are not ready meanwhile
  void old_wait();
  bool old_row(int list, int c, const Entry& n);   // false: a file no row can have here
  void old_members(int c, int n) { e[kInstr][c].frames = (uint32_t)n; }
  void old_used(int list, int c, uint32_t n) { used[list][c] = (uint16_t)(!n ? 1 : n > 0xFFFF ? 0xFFFF : n), used_dirty = true; }
  void old_refused(int list, const char* why) { lock(list, why); }
  void old_taken(int list);                        // whole: the project's own from now on
  void old_done();

  // upstream's console words, "pool" and "pool=...": its answer in out. False: not one of them
  bool command(const char* p, bool playing, txt::Out* out);
  // The web's JSON, upstream's status_json and bank_json, in pieces (pool_page.h). `first`: no comma before the next
  void status_json(txt::Out* out) const;
  void bank_head(int list, int bank, txt::Out* out) const;   // ... up to the rows' [
  void bank_rows(int list, int bank, int from, int end, const char* (*path)(const char*), bool* first, txt::Out* out) const;
  void unused_json(int list, int from, int end, bool* first, txt::Out* out) const;   // the codes with a file not seen playing

 private:
  int same_content(int list, const char* path) const;
  bool resolve(int list, int c);
  void resolve_some();
  int check(int list, int c) const;
  int guard(int list, int c, int confirm, bool playing) const;
  void put(int list, int c, const Entry& n);
  int place(int list, int c, const char* path, int samples, int* out, int confirm, bool playing);
  void mark(int list, int c);
  bool read(int list, int half, const uint8_t* d, int n);
  void lock(int list, const char* why);
  int write(int list, int half, uint8_t* d) const;
  bool load_one();
  bool save_one(uint64_t now);
  void save_used(uint64_t now);
  void load_ram();
  void save_ram(uint64_t now);
  void tell_rows();
  void keep_undo(int list, int c);
  static const char* find_after(const char* a, int* list);
  uint8_t buf[kRecord + 1];
};

inline constexpr char kUnusedWarning[] = "NOT SEEN PLAYING - A RYTM LOCK MAY STILL USE IT";
int special_of(int list, int type, const char* name);   // an input's or a built-in's id, -1 none
int specials(int list, int type);         // how many inputs or built-ins a list can hold
const char* special_name(int list, int type, int id);
const char* tag(int list);                // "smp" "wt" "inst"
int list_of(const char* tag);             // -1 none
bool parse_row(const char* s, int* c, const char** end);
void row_text(int c, char out[5]);
const char* result_text(int r);
const char* state_text(const Entry& e);

}  // namespace pools
