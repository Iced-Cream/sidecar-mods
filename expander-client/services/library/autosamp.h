// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/autosamp.h - the auto sampler: notes played on a source, recorded, and made into an instrument for
// MULTISAMPLE, /shared/MULTISAMPLE/<name>/<name>.sfz with its samples (port plan WP5.2). Replaces sidecar-firmware ace19d7
// core/samp/autosamp.cpp; its Plan, states, words and texts are upstream's (upstream/core/samp/autosamp.h).
//
//   sources  every one is recorded as it plays (decided 2026-12-24). A 6-OP FM or JUNO patch, or what a Sidecar voice
//            plays, is played by a spare machine of the mod's request kSpare, which goes to RECORDER's input kAutoPort and
//            nowhere else. The mod asks for it when it is told 'P' 'V' 1 (6-OP FM) or 2 (JUNO), and lets it go at 'P' 'V' 0.
//            The spare is given a preset list of its own with one row, the patch. A track of the Rytm and an external synth get
//            their notes by MIDI, as upstream's
//   take     all notes are in one take of the sampler's (Sampler::record), which says at which frame it began; each note's
//            place in it is the frame it was sent at. A source of the Rytm's is cut by the latency measured on the first note,
//            as upstream's; the spare's notes each at their first sound, since nothing sounds before it
//   work     the take is read again: the peaks, then each note's end and loop (loopfind.h), then its WAV, 24-bit. All files are
//            made in the mod's own folder and moved to the instrument's when the last is done
#pragma once
#include "../../upstream/core/samp/autosamp.h"
#include "loopfind.h"
#include "pools.h"
#include "presets.h"
#include "sampler.h"
#include "text.h"

namespace autosamp {

using core::samp::Plan;

constexpr int kMostTakes = 512;
constexpr uint32_t kRead = 49152;         // a piece of the take: whole frames of one or two channels
constexpr uint32_t kFade = 2400;          // a loop's crossfade at most: 50 ms

struct Auto {
  void (*came)(void* ctx, const char* path, bool there);
  void* ctx;

  void init(pools::Pools* pools, presets::Presets* pre, sampler::Sampler* samp, loopfind::Finder* finder);   // finder: may be null, no loops
  void start() { tidy = true; }
  bool msg(uint16_t who, const uint8_t* d, uint32_t n);   // the spare machine's
  bool done(const struct exb_event& e);
  void step(uint64_t now, uint64_t frame, bool playing);
  uint32_t due() const;                   // microseconds until step() has work, ~0u none
  int command(const char* line, txt::Out* o);             // "asamp=..": 0 not one of them, 1 done, -1 refused
  void json(txt::Out* o) const;
  // For the AUTO page: the plan, upstream's status, a plan's names and how many entries a source has
  const Plan& plan() const { return cfg; }
  void configure(const Plan& p) { cfg = p, changed = true; }
  bool start(const Plan& p, char* err, int cap) { return begin(p, err, cap); }
  void cancel();
  void status(core::samp::AStatus* s) const;
  void names(const Plan& p, char* src, int scap, char* inst, int icap) const;
  int entries(core::samp::ASrc s) const;
  int row() const { return state == core::samp::kADone ? pools->find(pools::kInstr, target_) : -1; }   // of INSTRUMENTS, -1 none
  static int first_device(int ch, int note);   // the first MIDI device on the USB-A ports, -1 none
  bool take_changed() { const bool c = changed; return changed = false, c; }

 private:
  enum Phase : uint8_t { kRest = 0, kAsk, kSpare, kArm, kNext, kHold, kTail, kGap, kStop,         // taking
                         kPeaks, kOnset, kEnds, kLoop, kSeam, kWrite, kText, kMove, kClear, kAdd };   // writing
  struct Take {
    uint8_t note, vel, layer, rr;
    bool silent, loop;
    uint32_t on, off, end;                // frames of the recording: the note sent, released, the next one's room begins
    uint32_t a, n;                        // of the sample, its first and how many
    uint32_t ls, le, xf;                  // its loop, and the crossfade before the loop's end
  };
  bool spare() const { return run.src != core::samp::kATrack && run.src != core::samp::kAExt; }
  bool busy() const { return state == core::samp::kATaking || state == core::samp::kAWriting; }
  void set(int s) { state = (uint8_t)s, changed = true; }
  bool begin(const Plan& p, char* err, int cap);
  void sound(int kind, const uint8_t* patch, const char* name, const char* from);   // what the spare is to play
  void over(int s);                       // all goes but what is in the instrument's folder
  void fail(const char* why);
  void label();
  void take_step(uint64_t now, uint64_t frame);
  void spare_step(uint64_t now);
  bool give();                            // the spare's list and knobs
  bool note(bool on);
  void tell_mod(int kind);
  // the work
  bool ran(int job_now, uint64_t now);
  bool data(uint32_t pos, uint32_t end, uint64_t now);   // `in` has frame pos of the recording; else it is read
  const float* sample(uint32_t pos) const { return reinterpret_cast<const float*>(in) + (size_t)(pos - at) * (size_t)ch; }
  void work(uint64_t now, bool playing);
  void peaks(uint64_t now);
  void onset(uint64_t now);
  void gains();
  void next_take();                       // whose end is looked for, or the .sfz
  void ends(uint64_t now);
  void ended();
  void seam(uint64_t now);
  void begin_file();
  void write(uint64_t now);
  void text(uint64_t now);
  void move(uint64_t now);
  void add(uint64_t now, bool playing);
  void file(int i, char* out, int cap) const;
  const char* target(char* out, int cap) const;   // of the file being moved, 0.. the samples, then the .sfz

  pools::Pools* pools;
  presets::Presets* pre;
  sampler::Sampler* samp;
  loopfind::Finder* finder;
  Plan cfg, run;
  uint8_t state, phase;
  bool changed, tidy, untold;             // untold: the mod's queue was full
  int tidy_job;
  uint64_t at_us, since;                  // not before; the phase began
  // the spare
  uint16_t inst;                          // 0x3FFF none
  uint8_t kind, told;                     // presets::Kind; what the mod was told, 'P' 'V''s
  bool given, sure;                       // it has its list and knobs; it said that it plays them
  uint32_t rev;
  uint8_t knob[7];                        // P2..P8
  uint8_t patch[presets::kFmBytes];
  // the notes
  Take t[kMostTakes];
  int takes, cur, written, loops, moved;
  uint32_t heard, quiet;                  // the sampler's messages; how many in a row were silent
  bool sent;                              // a note is on
  uint8_t dst;                            // exb_midi_out's for an external synth
  int ch;
  char name[32], words[24], error[64], sfz[112], from_[96], target_[160];   // target_: the .sfz, with /shared
  float gain, gain_db, lat_ms, peak;
  uint32_t release;                       // frames
  // the work
  int job, code;
  uint32_t got, have, at, asked, filled, pos;   // have: frames in `in`, from frame `at` of the recording on; asked: on their way
  bool back, appending;
  uint32_t last, from, to;                // one past the last loud frame; the part a loop is looked for in
  float tops[2], floor;
  int best;                               // the take the latency is measured on
  uint32_t first[2];
  int region, zones;
  uint8_t zone[128];
  alignas(8) uint8_t in[kRead];
  float fade[kFade * 2];                  // what is played in the crossfade in place of the take's
  uint8_t out[kRead / 4 * 3 + 256];
};

}  // namespace autosamp
