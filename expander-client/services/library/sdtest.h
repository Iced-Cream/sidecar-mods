// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/sdtest.h - the card's speed test: is this card fast enough to play long samples while it records? Replaces
// sidecar-firmware ace19d7 core/msamp/sdtest.cpp, whose phases, rules and words these are. Different here:
//
//   the card   is the runtime's. What is measured is what Sidecar gets of it: a write is a job (exb_file_append), as the
//              recorder's own pieces 16 KB a card operation; a read is one of a voice's (exb_pool_fetch), which only a render
//              instance may ask for, so RECORDER does it ('R' 'D' in ../common/rec_msg.h) and says how long it took, to a block.
//              The files, sdtest.wav and sdtest2.bin in the mod's own folder, are gone at the end
//   room       the runtime keeps 64 MB of the card for itself, so a card with less than 128 MB free is refused
//   the result is for the user: MULTISAMPLE reads ahead by the runtime's own order here, so no read-ahead is set or named
//
//   "sdtest"             how it is, or the last result
//   "sdtest=start[!]"    refused while the box plays or a take records, unless with "!". "sdtest=start!:32": a file of 32 MB, not 256
//   "sdtest=cancel"
#pragma once
#include <stdint.h>

#include "exb.h"
#include "text.h"

namespace sdtest {

constexpr int kSizes = 3, kReads = 200;
constexpr uint32_t kSeqChunk = 65536, kRecChunk = 192 * 1024, kHead = 512;
constexpr uint32_t kHeadFrames = 1024, kBlock = ((kHeadFrames + 1) * 4 + 63) & ~63u;   // of the service's sample block
constexpr int kSlot = 41;                        // of its pool (file_preview.h has 40)

struct Lat { float iops, p99_ms, max_ms, mean_ms; };
struct Measured { float write_mbps, read_mbps; Lat rand[kSizes], mixed; };
struct Verdict { int level, voices, voices_rec; char text[120]; };   // level: 2 with the recorder, 1 without, 0 too slow
Verdict judge(const Measured& m);                // upstream's

class Test {
 public:
  void init() { memset(this, 0, sizeof *this); }
  void begin(uint32_t sample_bytes, uint32_t at) { at_ = sample_bytes >= at + kBlock ? at : 0; }
  void load();                                   // the card can be read: the last result
  int command(const char* line, bool busy, txt::Out* o);   // 0 not one of these, 1 done, -1 refused
  bool msg(const uint8_t* d, uint32_t n);        // RECORDER's 'R' 'D'
  bool done(const struct exb_event& e);          // EXB_EV_DONE: false: not its job
  void step(uint64_t now);
  uint32_t due(uint64_t now) const;              // microseconds until step() has work, ~0u: with its next event
  void line(char* b, int cap) const;             // upstream's, for SYSTEM: "SD OK 24", "SD 24 NR" (not with the recorder), "SD SLOW", "SD 40%", "SD -"
  void json(txt::Out* o) const;                  // upstream's member of the status
  bool take_changed() { const bool c = changed_; return changed_ = false, c; }

 private:
  enum State : uint8_t { kIdle, kRunning, kDone, kFailed, kCancelled };
  enum Phase : uint8_t { pClear, pHead, pWrite, pOpen, pRead, pRand, pMixed, pClean };
  int progress() const;
  bool start(uint32_t most_mb, txt::Out* o);
  void end(State s, const char* why);            // the files go first
  void over();
  void ran(int job, uint64_t now);
  void read(uint64_t at, uint32_t bytes, uint64_t now);
  void took(uint32_t us, bool ok);
  void measured(Lat* to);
  void next_phase(Phase p, const char* word);
  void save();
  uint32_t random();

  State state_, ends_;
  Phase phase_;
  bool have_, changed_, waits_, go_, slot_, stop_;   // waits_: for an answer; go_: the next operation is to be asked
  uint8_t seq_;
  int job_, load_job_, sub_, n_, writes_, said_;
  uint32_t at_, rnd_;
  uint64_t size_, pos_, t0_, busy_us_, retry_at_;
  float lat_[kReads];
  char why_[64], text_[512];
  Measured now_, meas_;
  Verdict ver_;
  alignas(64) uint8_t buf_[kRecChunk];
};

}  // namespace sdtest
