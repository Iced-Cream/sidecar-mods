// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/instruments.h - the INSTRUMENTS rows' content (port plan WP5.2): an .sfz or .elmulti read, its samples
// loaded into expander-core's BOX POOL and pinned, and the regions sent to the MULTISAMPLE voices that have the row. The
// messages are at the top of library_svc.cpp, their numbers in ../msamp/msamp_svc.cpp.
//
// Replaces the loading half of sidecar-firmware ace19d7 core/msamp/msamp.cpp (step_sfz, step_header, plan_sample) and
// core/lib/pools.cpp's start_sfz. The text is read by upstream's own reader (sfz_engine.cpp). Different here:
//
//   loading  as upstream, an instrument of 8 MB or less is held whole, of a larger one the first 500 ms of each sample,
//            and the voice reads the rest from the card while it plays; `sidecar_load=ram` or `stream` in the .sfz says
//            otherwise. A sample that loops further on is held whole too (upstream: its head and the loop). What has no
//            room whole is held as its start, whose voices then play it without that loop, as upstream; what has no room
//            for that either is left out, and its regions are silent. A voice hears of an instrument once all this is in.
//   members  a member that moved on the card is found by its content, as upstream's. Upstream keeps the members' sha256
//            with the project's list; here they are kept once for each .sfz, by its own sha256, in the mod's folder:
//            "library/sfz/<16 hex digits>".
//   room     for the eight instruments last used, as upstream (kSlots), 1024 regions and 512 samples each.
#pragma once
#include "../../upstream/core/msamp/sfz.h"
#include "exb.h"
#include "index.h"
#include "pools.h"
#include "voices.h"

namespace inst {

constexpr int kSets = 8, kRegions = 1024, kSamples = 512;
constexpr int kText = 256 * 1024;          // an .sfz's text at most (upstream's kSfzMax)
constexpr int kRegionBytes = 92, kSampleBytes = 14;   // of 'M' 'R' and 'M' 'S'
constexpr int kVoices = 64;
constexpr int kEdits = 9;                  // reads of the list's edits waiting (upstream: one and eight)
constexpr int kHead = 8192;                // a sample file's bytes read at a time while its loop is looked for
constexpr int kTag = 0x1000;               // BOX POOL's tags: kTag + set * kSamples + sample (voices.h has 1..1016)
constexpr uint32_t kStartMs = 500;         // upstream's kHeadMs
constexpr uint32_t kLoopMax = 1u << 20;    // a longer loop further on does not play (upstream)
constexpr uint8_t kKeepVersion = 1;        // of what is kept: 'M', it, u16 how many, the members
void sfz_name(const uint8_t* key, char out[32]);   // where, by the .sfz's sha256
constexpr int kMember = 40;                // a member kept: its sha256 (zeros: not known), u64 size

// One .sfz's text read and taken in, a bite a step. One at a time.
struct Reader {
  enum : uint8_t { kIdle = 0, kCard, kLook, kParse, kGood, kBad };
  uint8_t st;
  uint8_t tries;
  int job, len, at;
  uint64_t retry_at;
  char path[card::kPath], dir[card::kPath];
  core::msamp::Desc d;
  core::msamp::Region region[kRegions];
  char sample[kSamples][core::msamp::kPath];
  alignas(8) uint8_t mem[core::msamp::kReadBytes];
  char text[kText + 1];

  void start(const char* p);
  bool done(const struct exb_event& e);
  void step(uint64_t now);
  bool ended() const { return st >= kGood; }
  // a sample's path on the card; false: too long for one here
  bool path_of(int i, char out[card::kPath]) const;
};

struct Smp {
  enum : uint8_t { kTodo = 0, kWant, kLoading, kReady, kMissing };
  uint8_t st;
  bool absent;                             // missing because the card has no such file, as far as is known
  bool no_room;
  bool file_loop;                          // the file's own loop is in loop_s, loop_e
  uint16_t entry, slot, pin;               // the pool's; pin: the slot held, kNoSlot none
  uint32_t frames;                         // the file's, 0 not known yet
  uint32_t rate;                           // from its header, 0 not known
  uint8_t ch;
  bool short_of;                           // the whole had no room: its start is asked for
  uint32_t start;                          // frames asked for, 0 all of it
  uint32_t bytes;                          // whole in the pool, about
  uint32_t loop_s, loop_e;                 // inclusive
  uint32_t reg_s, reg_e;                   // the first region's with a loop_end
};
struct Set {
  enum : uint8_t { kFree = 0, kText, kTake, kMembers, kResolve, kLoad, kReady, kFailed, kLeaving };
  uint8_t st;
  int code;                                // its row
  int nregions, nsamples, at;
  int look;                                // its missing samples are looked for again from here on, -1 not now
  uint32_t gen, keep_gen;                  // the index's when they last were; when keep() last looked
  uint64_t given;                          // the voices that have it, a bit each
  uint64_t recall;                         // the voices still to be told that it is taken back
  uint64_t had;                            // when a voice last had the row
  int load;                                // the .sfz's sidecar_load: 0 auto, 1 ram, 2 stream
  bool planned;                            // which samples are held whole is settled
  bool ram;                                // ... and whether every one is
  bool hold;                               // its samples are to be pinned
  bool keep, learned;                      // its members' contents are not all kept; one was learned since
  int refused;                             // WANTs the pool had no place for
  bool has_key;
  uint8_t key[32];                         // the .sfz's sha256
  uint8_t region[kRegions][kRegionBytes];
  Smp smp[kSamples];
  char path[kSamples][card::kPath];
  uint8_t member[kSamples][kMember];
};
struct Voice {
  uint16_t inst;
  uint8_t req, part;
  bool on;
  int code;                                // the row it has, 0 none
  int sending, at;                         // a set on its way, -1 none, and how far
};
struct Edit {
  int code, bank, confirm;                 // code -1: the bank's first free row
  bool take;
  char path[card::kPath];
};

struct Instruments {
  Reader rd;
  int reads_for;                           // rd's: a set, kSets for the first edit, -1 nobody
  Edit edit[kEdits];
  int nedit;
  Set set[kSets];
  Voice v[kVoices];
  pools::Pools* list;
  card::Index* idx;
  voices::Voices* vs;                      // BOX POOL's place
  int pool;                                // as this last saw it
  int loading;                             // the set that uses the jobs below, -1 none
  int head_job, member_job;
  int head_smp;                            // whose file `head` is
  uint64_t head_pos;
  int head_chunks;
  int wanted;                              // samples asked of the pool and not answered yet
  bool more;                               // this step left work for the next one
  uint64_t retry_at;                       // the pool or a voice had no room for a message: not before; 0 none waits
  uint64_t send_at;                        // the next part of an instrument to a voice: not before
  uint64_t heard, checked;                 // the pool last answered; the voices were last looked for
  uint32_t loads;                          // the lists' project

  void init(pools::Pools* l, card::Index* i, voices::Voices* w);
  // An edit of the list that needs its .sfz read first. False: too many wait
  bool read(int code, int bank, const char* path, int confirm, bool take);
  bool msg(uint16_t who, const uint8_t* d, uint32_t n);   // a voice's 'M' 'W'; false: another message
  void from_pool(const uint8_t* d, uint32_t n);
  bool done(const struct exb_event& e);    // EXB_EV_DONE: false: not one of its jobs
  void step(uint64_t now, bool playing);
  uint32_t due(uint64_t now) const;        // microseconds until step() has work, ~0u: with its next event
  int users(int code) const;               // the voices that have the row
  int set_of(int code) const;              // which set is the row's, -1 none
  void moved(int code);                    // the row has another instrument now, or none
  void refound(int code);                  // its .sfz is there again, or elsewhere
  void files_came();                       // what was not on the card may be there
  void replaced(const char* path);         // another file is there: an instrument that is it, or has it, is read again
  void pool_check();                       // the open instances changed (after Voices::pool_check)

  uint8_t text_buf[4 + kSamples * kMember];   // the kept members' file
  uint8_t head[kHead];

 private:
  int voice(uint16_t who);
  void voices_check();
  void leave(int s);                       // taken back from its voices, let go in the pool, then free
  void lost(int s);                        // a sample of it left the pool
  void place_sets(uint64_t now);
  void read_next(uint64_t now, bool playing);
  void take(int s);
  void members(int s);
  void resolve(int s);
  void look_again(int s);
  void heads(int s);
  bool header_in(int n);
  void sized(Set& x, int i);
  void plan(int s);
  void wants(int s, uint64_t now);
  void state(int s, int i, const uint8_t* d);
  void settle(int s);
  void recalls(int s, uint64_t now);
  void pins(int s, uint64_t now);
  void give(uint64_t now);
  int part_of(const Set& x, int at, uint8_t* m) const;   // the message at place `at` of an instrument, 0 after the last
  void keep(int s);
  bool ask(const uint8_t* m, int n, uint64_t now);
};

}  // namespace inst
