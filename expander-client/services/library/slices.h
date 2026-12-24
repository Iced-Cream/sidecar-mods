// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/slices.h - CHOP's slice maps (port plan WP5.2): the map of a sample found among the INSTRUMENTS rows, read,
// sent to the CHOP voices that have the sample's row, edited and saved. Replaces the control half of sidecar-firmware
// ace19d7 core/chop/chop.cpp: the maps, the edits with one level of UNDO, TRANSIENT, LAZY's markers and the console's
// "chop=" words. The slices' arithmetic is upstream's own (slicefile.h). The messages are at the top of library_svc.cpp,
// their bytes in ../chop/chop_svc.cpp. What is different here:
//
//   sample  is in the box pool, which a control service cannot read. What GRID, a marker's snap and TRANSIENT look at is
//           read from the card again, only the frames around a cut where that is enough. So an edit ends some steps after it
//           was asked for, and is answered then; the ones after it wait their turn (kOps).
//   found   by the sample's sha256 in the map's own head (sc_sha), or by its path, where upstream has the instruments'
//           members in memory. The heads read are remembered (Fact).
//   kept    a map that may not be written over (a computer put it on the card, D10) is saved beside it under another name, and
//           its row takes the new one.
//   voices  are said by their track, 0..11; upstream's are the eight voices.
//   RESAMPLE  the slice is played once by its voice and taken by the sampler (sampler.h). The voice says at which frame it
//           begins to sound and how long it lasts, and the take is cut to that: upstream starts both at the same moment.
#pragma once
#include "../../upstream/core/chop/chop.h"
#include "../../upstream/core/wavetable/wav_read.h"
#include "exb.h"
#include "index.h"
#include "pools.h"
#include "sampler.h"
#include "slicefile.h"
#include "voices.h"

namespace slices {

using core::chop::Map;
constexpr int kMaps = 10;                  // held, as upstream
constexpr int kVoices = 24;                // CHOP voices: one a track, and room for groups made anew
constexpr int kOps = 32;                   // edits and taps waiting
constexpr int kAlts = core::chop::kMaxAlts;
constexpr int kRaw = 65536;                // read from the card at a time
constexpr int kPieceFrames = 8192, kKeep = 256;   // TRANSIENT's piece, and the frames kept of the one before
constexpr int kTag = 0x2000, kTags = 0x1FFE;      // BOX POOL's tags for slices' own samples (instruments.h: below)
constexpr int kDrops = 32;

struct Alt {                               // a slice's own sample
  uint8_t st;                              // voices.h: kNone, kLoading, kReady; 3 it cannot be had
  bool hashing;                            // kNone: asked for once its file is hashed
  uint16_t tag, entry, slot, pin;
  uint32_t frames;
  char path[card::kPath];
};
struct Slot {
  enum : uint8_t { kFree = 0, kFind, kText, kParse, kHead, kReady };   // from kHead on the voices can be told
  uint8_t st;
  bool has_sha, none, gone;                // none: no map (GRID 16, never edited); gone: another project's, saved and then free
  bool seek;                               // it has none, and one is looked for among INSTRUMENTS rows that changed
  bool has_undo, dirty, saved, accept, add;   // add: its file is still to go into INSTRUMENTS
  uint8_t names;                           // other names tried for its file
  int code;                                // the SAMPLES row it was last asked for
  uint8_t sha[32];                         // the sample's, its path, and its frames on the card (frames 0: not read)
  char path[card::kPath];
  core::wavread::Info wav;
  Map m, undo;
  char file[card::kPath], old[card::kPath];   // its own; the one it replaces in INSTRUMENTS
  char folder[24];                         // the project it belongs to
  uint32_t loads;                          // the lists' project, for the same
  uint32_t id;                             // of what the voices are told
  uint32_t has, due;                       // the voices that know it, and those to be told, a bit each
  uint64_t dirty_at, used;
  Alt alt[kAlts];
};
struct Voice {
  uint16_t inst;
  uint8_t req, part;
  bool on, asked, forget;                  // forget: it is to drop every map
  int code, slot;                          // the row it has, and its map, -1 not looked for yet
  uint32_t id;                             // what it said it has
  core::chop::Lazy lazy;
};
struct Fact {                              // an INSTRUMENTS row's sample, as its file's head says
  uint8_t st;                              // 0 not read, 1 read, 2 not a map
  bool has_sha;
  uint32_t sha, path;                      // the hash's first bytes; card::key_of()
};
struct Op {
  uint8_t what, field;
  bool page;                               // the answer goes to the log
  uint16_t who;
  int8_t voice;
  int a, b;
};
// Op's `what`; kFirst: a sample's first GRID 16
enum Word : uint8_t { kGrid, kTrans, kAdd, kDel, kMerge, kSplit, kStart, kEnd, kSet, kUndo, kPlay, kArm, kTap, kTapNow, kBack, kStop,
                      kCancel, kResample, kReplace, kFirst };
constexpr uint16_t kNobody = 0xFFFF;       // Op's `who`: the editor's page, which looks for itself

enum : uint8_t { kRsIdle = 0, kRsPlaying, kRsWriting, kRsOffer, kRsFailed };   // RESAMPLE's: upstream's RsState (chop.h)

struct Slices {
  Slot slot[kMaps];
  Voice v[kVoices];
  Fact fact[pools::kCodes];
  Op op[kOps];
  int nops;
  pools::Pools* list;
  card::Index* idx;
  voices::Voices* vs;
  sampler::Sampler* samp;
  int pool;                                // BOX POOL as this last saw it
  uint32_t ids;                            // the last given, 0 none yet
  int lat;                                 // chop=lat:N, -1 the estimate
  uint16_t next_tag;
  bool look;                               // INSTRUMENTS changed: samples without a map are looked for again
  uint64_t retry_at, checked;
  uint32_t read_n, written, fails;
  struct { uint16_t slot; uint64_t at; } drop[kDrops];   // pins to let go once no voice can use them any more
  int ndrop;

  // RESAMPLE: one take at a time, an offer not yet answered included
  struct {
    uint8_t st, seq;                       // kRsIdle ..; the take's number
    bool played, fx;                       // kRsPlaying: the voice was told to play it; it said that it does: `length`
    int8_t voice, k;                       // the slice, from 0
    uint8_t track;
    uint16_t inst;
    uint32_t a, b, length;
    uint64_t until;
    char path[card::kPath], wav[96];       // its sample's; the take's
    char row[8];                           // and its row, "A012"
  } rs;
  uint32_t resamples;

  // The finder: one map at a time
  int fs, find_at, find_job;               // its slot, -1 none
  uint8_t pass, rank;                      // pass 0: only rows named after the sample
  int found;
  slicefile::Load load;

  // The editor: one edit, one map saved or one sample looked at a time
  uint8_t ed;
  int es, job;
  uint64_t ed_at;                          // not before
  uint8_t doing;                           // the edit's `what`
  bool inside, fine;                       // inside edit_now(); how its edit ended
  bool ended;                              // one did in this step: the voices are told in the next
  int n, at_point;
  uint32_t point[core::chop::kMaxSlices], reach;
  uint32_t w0, w1;                         // the frames being read
  uint32_t fed;                            // TRANSIENT's: of the piece
  core::chop::Onsets on;
  Map before;
  slicefile::Save save;

  void init(pools::Pools* l, card::Index* i, voices::Voices* w, sampler::Sampler* s);
  bool msg(uint16_t who, const uint8_t* d, uint32_t n);    // a voice's 'C' 'R', 'C' 'T' or 'C' 'P'; false: another message
  void from_pool(const uint8_t* d, uint32_t n);
  bool done(const struct exb_event& e);
  void step(uint64_t now, bool playing);
  uint32_t due(uint64_t now) const;        // microseconds until step() has work, ~0u none
  void moved(int list, int code);          // the row has something else
  void files_came(const char* path = nullptr);   // null: any
  void replaced(const char* path);         // another file is there: its map is looked for again, an edited one is fitted to it
  void lists_in();                         // another project's lists
  void pool_check();
  // "chop" and "chop=...": 0 another command, 1 answered in `out`, 2 the answer comes when it is done
  int command(const char* p, uint16_t who, bool page, txt::Out* out);

  // ---- for the editor on the box's screen (chop_page.h), by track. Upstream's are done as they return; so are these, but
  // those that look at the sample and those after one of these: they are in line, and `refused` says if one was not done
  const Slot* slot_of(int t) const;        // its CHOP's map, once it can be edited; null: none
  const Voice* voice_of(int t) const;      // null: no CHOP there has a row
  bool edit_now(int t, Word what, int a = 0, int b = 0, int field = 0);   // a: the slice from 1. false: refused
  bool keep_slice();                       // RESAMPLE's NO
  bool transient_on(int t) const;
  int latency() const;
  int refused;                             // the last of the page's that was refused later, a Word, -1 none; the page takes it
  uint64_t tapped;                         // the page's LAZY tap the voice has not answered, 0 none

  char text[slicefile::kText + 1], up[slicefile::kText + 1], out[slicefile::kText + 1];
  uint8_t raw[kRaw];
  uint8_t head[1024];
  int16_t pcm[(kKeep + kPieceFrames) * 2];

 private:
  int voice(uint16_t who);
  void voices_check();
  int track(int t) const;
  int slot_for(int code, uint64_t now);
  bool used(int s) const;
  void info(Slot* x, int code);
  void set_free(int s);
  uint32_t new_id();
  void changed(int s, uint64_t now);       // by an edit
  void find_step(uint64_t now);
  bool match(const Slot& x, int code) const;
  void take_head(int code, uint32_t n);
  void found_none(Slot* x);
  void take_map(int r);
  // the editor
  void next(uint64_t now);
  void prepare(uint32_t n);
  void begin(const Op& o, uint64_t now);
  void points(uint64_t now);
  void apply(uint64_t now);
  bool edit(const Op& o, Slot* x);
  void finish(bool ok, uint64_t now, bool changes);
  void feed(uint64_t now);
  bool read_frames(uint64_t now);
  void convert(uint32_t from, uint32_t frames, int16_t* to) const;
  void save_start(uint64_t now);
  void wrote(int code, uint64_t now, bool playing);
  void lists_step(uint64_t now, bool playing);
  void answer(const Op& o, const char* what) const;
  bool to_voice(int k, const uint8_t* d, int n);
  bool resample(const Op& o, const Slot& x, uint64_t now);
  void resample_step(uint64_t now);
  void resample_failed(const char* why);
  bool replace(Slot* x);
  // the voices and the slices' own samples
  void tell(uint64_t now);
  bool send_map(int s, int k);
  void alts_sync(int s);
  void alts_step(uint64_t now);
  void unpin_later(uint16_t slot);
};

}  // namespace slices
