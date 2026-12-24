// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/sampler.h - the control half of the sampler: one take of one source into a sample of the card, trimmed,
// normalised and sliced, with instruments for MULTISAMPLE (port plan WP5.2, D3, D13). Replaces sidecar-firmware ace19d7
// core/samp/sampler.cpp and out.cpp, all but the producer, which is in the RECORDER service (../recorder).
//
//   take     RECORDER writes it into a stream of the mod's own folder, 32-bit float, from the first frame kept before the
//            start on. The stream is open while the take is armed, so nothing that sounds waits for the card
//   work     once the file is whole it is read again in pieces and worked in bites (takedsp.h) into a WAV beside it, which
//            then goes to /shared/Samples/<project>/: a take cut short by the power leaves no half sample there
//   after    its slice map beside it, /shared/MULTISAMPLE/<project>/<name>.sfz with the sample on every key and
//            <name>-slices.sfz; the sample goes into the SAMPLES pool and the slices into INSTRUMENTS, as upstream's
//   settings last as long as this instance, as in 0.5.3 as long as the Sidecar is on
#pragma once
#include "../../upstream/core/samp/sampler.h"
#include "../common/rec_msg.h"
#include "index.h"
#include "pools.h"
#include "recorder.h"
#include "takedsp.h"
#include "text.h"

namespace sampler {

using core::samp::Config;
using core::samp::State;

constexpr int kStreamChannels = 3;        // of the Library's ring, whose channels are 24-bit: two of 32
constexpr uint32_t kRead = 65536;         // a piece of the take
constexpr uint32_t kText = 16384;         // a slice map of 92 regions

void safe_name(const char* in, char* out, int cap);   // what a file may be called

struct Sampler {
  void (*came)(void* ctx, const char* path, bool there);   // a file for the card's index
  void* ctx;

  void init(pools::Pools* pools, const recorder::Recorder* rec);
  void start() { tidy = true; }           // the card is there: what an earlier run left goes, after the take there is
  bool msg(uint16_t who, const uint8_t* d, uint32_t n);
  bool done(const struct exb_event& e);
  void step(uint64_t now, bool playing);
  uint32_t due(uint64_t now) const;

  bool arm(const Config& c, char* err, int cap);
  void stop();
  void cancel();
  // A take for the auto sampler: nothing is made of it, its file is there from kRawReady until raw_over(). left, right: the
  // inputs (rec_msg.h), right kNoPort: mono. The sampler is busy meanwhile
  enum Raw : uint8_t { kRawNone = 0, kRawArmed, kRawRuns, kRawReady, kRawFailed };
  bool free(char* err, int cap) const;    // a take can be armed; else why not
  bool record(uint8_t left, uint8_t right, uint32_t most_s, char* err, int cap);
  Raw raw_state() const;
  void raw_over();
  static const char* raw_file();
  static constexpr uint32_t kRawHead = 512;   // its bytes before the samples: 32-bit float
  uint32_t raw_frames() const { return frames; }
  uint64_t raw_start() const { return begun; }    // the frame of its first
  float level_now() const { return heard_level; }   // of the last message, one every 100 ms at least, and
  uint32_t messages() const { return heard_n; }     // how many came
  // The take cut to `len` frames from this one on (exb_block's frames), once it is over; for a take without trim
  void cut(uint64_t from, uint32_t len) { cut_from = from, cut_len = len; }
  // For the SAMPLE page: the settings of the next take, and upstream's status
  const Config& config() const { return cfg; }
  void configure(const Config& c) { cfg = c, changed = true; }
  void status(core::samp::Status* s) const;
  struct Status {
    uint8_t state, seq;                   // seq: the take's
    const char *wav, *row, *error;
  };
  Status status() const { return {state, seq, wav, row, error}; }
  int command(const char* line, char* out, int cap);   // "samp=..": 0 not one of them, 1 done, -1 refused; out: the words
  void json(txt::Out* o);                 // the status member's value
  bool take_changed() { const bool c = changed; return changed = false, c; }

 private:
  enum Phase : uint8_t { kRest = 0, kWork, kName, kClear, kPlace, kMap, kInstrument, kSliceMap, kAdd, kHeld };
  int recorder() const { return rec->recorder(); }
  bool working() const { return phase != kRest; }
  bool tidies() const { return tidy && !stream && !working() && !tidy_job; }   // (a project change does not cost a take)
  bool live() const { return state == core::samp::kArmed || state == core::samp::kRecording; }
  bool mine() const { return stream && stream_of == seq; }
  int shown() const { return raw ? (int)core::samp::kIdle : state; }   // the auto sampler's takes are not the user's
  void begin(const Config& c);
  void set(int s) { state = (uint8_t)s, changed = true; }
  void fail(const char* why);
  void leave();                           // the take is over, whatever comes of it: its stream closes, its files go
  void close();
  void heard(const recmsg::Sampled& s, uint64_t now);
  void send(uint64_t now);
  void took();                            // the file is whole
  bool ran(int job_now, uint64_t now);    // a job started, or it is tried again soon
  void work(uint64_t now);
  void name_it(uint64_t now);
  void place(uint64_t now);
  void texts(uint64_t now);
  bool regions(const char* sample);       // the slice map's text, a bite; true: whole
  void add(uint64_t now, bool playing);
  void source(char* b, int cap) const;
  void path_of(char* out, int cap, const char* folder, const char* end) const;

  pools::Pools* pools;
  const recorder::Recorder* rec;
  Config cfg, run;
  uint8_t state, phase, seq, want;        // want: the word RECORDER is still to be told, recmsg::Sample
  bool raw;                               // the auto sampler's
  uint8_t raw_port[2];
  float heard_level;
  uint32_t heard_n;
  bool to_tell, changed, heard_it, ending;   // heard_it: RECORDER answered for this take; ending: it ends as soon as it runs
  uint8_t ch;
  uint64_t heard_at, retry_at;
  uint32_t frames, before, lost, tempo;
  uint64_t begun, cut_from;               // the frame of the take's first
  uint32_t cut_len;                       // 0 the whole take
  float level, peak;
  int stream;                             // 0 none
  uint8_t stream_of;                      // its take's seq: a cancelled one's may still be closing when the next is armed
  bool open, closing, tidy;
  int tidy_job;
  // the work
  int job, code;
  uint32_t got;
  bool back;                              // the job is over: code and got are its
  bool headed, appending, cleared, sliced;   // sliced: the instrument of the slices is written
  uint32_t have, used, filled;            // bytes of the piece read, worked; bytes to append
  uint32_t list_from;
  int best;
  takedsp::Take t;
  int txt_n, region;
  char project[24], take[32], wav[96], row[8], error[64];
  alignas(8) uint8_t in[kRead];
  uint8_t out[kRead / 4 * 3 + 64];
  char text[kText];
};

}  // namespace sampler
