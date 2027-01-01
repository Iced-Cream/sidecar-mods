// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/sedit_live.cpp - see sedit_live.h.
#include "sedit_live.h"

#include <string.h>

#include "../../upstream/core/lib/srclib.h"
#include "../../upstream/core/samp/sedit.h"
#include "../common/rec_msg.h"
#include "file_preview.h"
#include "lib/library.h"
#include "pool/pcache.h"
#include "sedit_side.h"
#include "shim/voices.h"
#include "tables.h"
#include "touch.h"
#include "wavetable/wavetable.h"

namespace {
constexpr uint32_t kShare = 25;               // us of a step
constexpr int kBlocks = 16, kFirstSlot = tables::kFileSlot + 1;   // a block's pool slot, while voices may play it
static_assert(file_preview::kSlot >= kFirstSlot + kBlocks, "a slot of its own");
constexpr uint32_t kAt = (tables::kBlock + 63) & ~63u;

sedit_live::Parts x;

// ---- the memory
struct Block {
  uint32_t at, bytes;                         // bytes 0: free
  enum : uint8_t { kPlain, kOurs, kPlayed } st;   // kOurs: a voice's no longer, to be written. kPlayed: readable
} block[kBlocks];
uint8_t* base;                                // of the sample block, null not known yet
bool waits;                                   // the runtime was asked for a block's bytes, and has to be again
uint32_t size() { return x.sample_bytes > kAt ? x.sample_bytes - kAt : 0; }
int block_of(const void* p) {
  const uint32_t at = (uint32_t)((const uint8_t*)p - base);
  for (int k = 0; base && k < kBlocks; ++k)
    if (block[k].bytes && at >= block[k].at && at < block[k].at + block[k].bytes) return k;
  return -1;
}

// ---- the voices
struct Told {
  uint16_t inst;
  bool known, plays, reads;                   // plays: it is DSP SAMPLE or SAMPLER. reads: this instance's block too
  uint32_t serial;                            // of what it was told
} told[voices::kVoices];
struct { int row, slot; uint32_t frames; bool whole; uint32_t serial; } edit;   // serial 0: there was none yet
bool retry;
void tell_voices() {
  retry = false;
  if (!edit.serial) return;
  for (int k = 0; k < voices::kVoices; ++k) {
    const voices::Voice& y = x.vs->v[k];
    Told& t = told[k];
    if (!y.on) t.known = false;
    if (!y.on || (t.known && t.inst == y.inst && (!t.plays || t.serial == edit.serial))) continue;
    if (!t.known || t.inst != y.inst) {
      const int m = touch_voice::machine_at(y.inst);
      t = Told{y.inst, true, m == core::kDspSample || m == core::kSmplMachine, false, 0};
      if (!t.plays) continue;
    }
    int me, count;
    if (!t.reads) t.reads = exb_part(req::kLibrary, -1, &me, &count) == 0 && exb_pool_also(y.inst, me) == 0;
    uint8_t m[12] = {'S', 'E'};
    rows::put14(m + 2, (uint32_t)edit.row), rows::put14(m + 4, (uint32_t)edit.slot), rows::put5(m + 6, edit.frames), m[11] = edit.whole;
    if (t.reads && exb_send(y.inst, EXB_EV_MSG, 0, 0, m, sizeof m, 0) == 0) t.serial = edit.serial;
    else retry = true;
  }
}

// ---- the tracks. The editor counts the voices as upstream does, BD BT SD LT CH/OH MT/HT CY/CB RS/CP; a voice of two tracks is
// the one that was named, else the one selected on the Rytm, else the first with such a machine
int8_t named_track[core::kVoices];
bool samples(int m) { return m == core::kDspSample || m == core::kSmplMachine; }
int machine_on(int t, int* inst) {
  if (t < 0 || t >= req::kTracks) return *inst = -1;
  return touch_voice::machine_of(t, inst);
}
int track_of(int vi, bool table, int* inst) {
  const auto has = [&](int t) {
    if (t < 0 || t >= req::kTracks || recmsg::kVoiceOfTrack[t] != vi) return false;
    const int m = machine_on(t, inst);
    return *inst >= 0 && (table ? m == core::kWaveMachine : samples(m));
  };
  if (vi < 0 || vi >= core::kVoices) return -1;
  if (has(named_track[vi])) return named_track[vi];
  if (has(touch::selected_track())) return touch::selected_track();
  for (int t = 0; t < req::kTracks; ++t)
    if (has(t)) return t;
  return -1;
}
bool write(int t, int k, uint32_t v, int held = 0) {   // held: on the steps that were held at YES in the list on knob A, if any were
  const uint8_t m[7] = {'P', 'W', (uint8_t)t, (uint8_t)k, (uint8_t)(v & 127), (uint8_t)(v >> 7 & 127), (uint8_t)held};
  return exb_tell(m, held ? 7 : 6) == 0;
}

char asked[card::kPath];                      // the file whose content is to be known
bool worked;                                  // the last step had something to do
core::sedit::View seen;                       // (4 KB: the outline)
}  // namespace

namespace core {
namespace pcache {
int alloc_private(uint64_t bytes, void** p) {
  if (!base || !bytes || bytes > size()) return -1;
  const uint32_t n = ((uint32_t)bytes + 63) & ~63u;
  int fr = -1;
  uint32_t at = kAt;
  for (bool moved = true; moved;) {           // the first room there is
    moved = false;
    for (int k = 0; k < kBlocks; ++k) {
      const Block& b = block[k];
      if (!b.bytes) fr = k;
      else if (at < b.at + b.bytes && b.at < at + n) at = b.at + b.bytes, moved = true;
    }
  }
  if (fr < 0 || at + n > kAt + size()) return -1;
  block[fr] = Block{at, n, Block::kPlain};
  return *p = base + at, fr;
}
void release(int k) {
  if (block[k].st != Block::kPlain) exb_pool_set(kFirstSlot + k, nullptr, 0, 0, 0);
  block[k] = Block{};
}
}  // namespace pcache

VoiceTable::operator bool() const {
  int inst;
  return track_of(vi, true, &inst) >= 0;
}
float VoiceKnobs::operator[](int k) const {
  int inst;
  const int v = track_of(vi, k == 0, &inst) < 0 ? -1 : exb_param_value(inst, k);
  return v < 0 ? 0.0f : (float)v / 128.0f;
}
// Upstream sets it on every voice, one after the other; here all are told of it at the next step
void dsps_override(int vi, const DspOverride* o) {
  if (vi) return;
  edit.row = 0, edit.slot = rows::kNoSlot, edit.frames = 0, edit.whole = false, ++edit.serial;
  const int k = o ? block_of(o->pcm) : -1;
  if (k < 0) return;
  if (block[k].st == Block::kOurs && exb_pool_filled(kFirstSlot + k, o->frames, o->ch, o->rate) == 0) block[k].st = Block::kPlayed;
  if (block[k].st == Block::kPlayed) edit.row = o->slot, edit.slot = EXB_POOL_SLOTS + kFirstSlot + k, edit.frames = o->frames, edit.whole = o->fa >= 0;
}
// Asked before a copy is written, and before it is given back. A copy that no voice plays is taken from them first: the
// runtime says when the last block that may have read it is over
bool dsps_reads(const int16_t* lo, const int16_t*) {
  const int k = block_of(lo);
  if (k < 0) return false;
  for (const voices::Voice& y : x.vs->v)
    if (y.on && y.play == EXB_POOL_SLOTS + kFirstSlot + k) return true;
  void* p;
  block[k].st = Block::kOurs;
  if (exb_pool_fill(kFirstSlot + k, block[k].at, block[k].bytes, &p) != 1) return false;
  return waits = true;
}
void dsps_preview(int vi, uint32_t a, uint32_t b) {
  int inst;
  if (track_of(vi, false, &inst) < 0) return;
  uint8_t m[12] = {'S', 'H'};
  rows::put5(m + 2, a), rows::put5(m + 7, b);
  tell_voices();                              // (of the edit first)
  exb_send(inst, EXB_EV_MSG, 0, 0, m, sizeof m, 0);
}

namespace wt {
int src_entry(int, float p1) { return srclib::code_of(p1); }
const char* entry_path(int e) {
  if (e < 0 || e >= ::pools::kCodes || !::pools::row_of(e)) return "";
  const ::pools::Entry& n = x.lists->e[::pools::kTables][e];
  return n.type == ::pools::kSample && n.st != card::kMissing ? n.path : "";
}
bool pick(int vi, int e) {
  int inst;
  const int t = track_of(vi, true, &inst);
  return t >= 0 && write(t, 0, (uint32_t)srclib::index_of(e) << 7 | (uint32_t)srclib::lo_of(e));
}
}  // namespace wt

namespace lib {
bool ref_for_path(const char* path, Ref* out) {
  out->path = path;
  txt::copy(asked, sizeof asked, path);
  if (gen()) return true;
  const int i = x.idx->find(path);
  if (i >= 0) x.idx->hash_soon(i);
  return false;
}
uint32_t gen() {
  const int i = asked[0] ? x.idx->find(asked) : -1;
  return i >= 0 && x.idx->hashed(i);
}
}  // namespace lib

namespace ui {
int sedit_selected_track(uint32_t*) { return touch::selected_track(); }
int sedit_track_machine(int t) {
  int inst;
  return machine_on(t, &inst);
}
int sedit_track_voice(int t) {
  if (t < 0 || t >= req::kTracks) return -1;
  const int vi = recmsg::kVoiceOfTrack[t];
  return named_track[vi] = (int8_t)t, vi;
}
int remote_track_src14_fresh(int t) {         // SMP, or TBL: the box's knob is always the kit's
  int inst;
  const int m = machine_on(t, &inst);
  return inst < 0 ? -1 : exb_param_value(inst, m == kWaveMachine ? 0 : 10);
}
bool remote_track_write(int t, int k, int value, int lo, int held) { return write(t, k, (uint32_t)value << 7 | (uint32_t)lo, held); }
int remote_track_write_answer(int, int) { return -2; }   // (the mod sets it, and does not answer)
}  // namespace ui

namespace sedit {
bool memory_ready(bool* none) {
  if (base) return true;
  void* p;
  const int r = size() < 64 ? -1 : exb_pool_fill(kFirstSlot, kAt, 64, &p);
  if (r) return *none = r < 0, waits = waits || r > 0, false;
  base = (uint8_t*)p - kAt;
  exb_pool_set(kFirstSlot, nullptr, 0, 0, 0);
  return true;
}
uint64_t size_of(const char* path) {
  const int i = x.idx->find(path);
  return i < 0 || x.idx->f[i].size == ~0ull ? 0 : x.idx->f[i].size;
}
void file_came(const char* path) { x.came(x.ctx, path, true); }
}  // namespace sedit
}  // namespace core

namespace sedit_live {
void begin(const Parts& p) {
  x = p;
  memset(static_cast<void*>(block), 0, sizeof block), memset(static_cast<void*>(told), 0, sizeof told);
  base = nullptr, waits = retry = worked = false, asked[0] = 0;
  edit.row = 0, edit.slot = rows::kNoSlot, edit.frames = edit.serial = 0, edit.whole = false;
  memset(named_track, -1, sizeof named_track);
  core::sedit::card_begin();
  core::sedit::begin(true);
}
bool done(const struct exb_event& e) { return core::sedit::card_done(e); }
void heard(uint16_t who, const uint8_t* d, uint32_t n) {
  if (!edit.serial || n < 2 || d[0] != 'S' || d[1] != 'W') return;
  for (Told& t : told)
    if (t.known && t.inst == who) t.known = false;
}
void step(uint64_t now) {
  waits = false;
  do worked = core::sedit::step();
  while (worked && exb_now() - now < kShare);
  tell_voices();
}
uint32_t due() {
  if (worked) return 0;
  if (waits || retry) return 1000;
  return core::sedit::rest();
}
bool command(const char* line, txt::Out* o) {
  if (!core::sedit::command(line, o->b + o->n, o->cap - o->n)) return false;
  return o->n += (int)strlen(o->b + o->n), true;
}
void project_changed() { core::sedit::project_changed(); }

// Upstream's pi/engine/seditview_pi.cpp Fill
void view(sidecar_sedit_view_t* o) {
  static_assert(SSE_COLS == core::sedit::kCols && sizeof o->name == sizeof seen.name && sizeof o->msg == sizeof seen.msg, "upstream's page is of one version");
  core::sedit::view(&seen);
  memset(o, 0, sizeof *o);
  o->valid = seen.st != core::sedit::kClosed, o->st = seen.st;
  memcpy(o->name, seen.name, sizeof o->name), memcpy(o->msg, seen.msg, sizeof o->msg);
  o->frames = seen.frames, o->rate = seen.rate, o->a = seen.a, o->b = seen.b, o->wa = seen.wa, o->wb = seen.wb;
  o->ch = seen.ch, o->bits = seen.bits, o->fn = seen.fn, o->zoom = seen.zoom;
  o->undo = seen.undo, o->dirty = seen.dirty, o->has_track = seen.has_track, o->track = seen.track, o->progress = seen.progress;
  o->ncols = o->valid ? SSE_COLS : 0;
  memcpy(o->lo, seen.lo, sizeof o->lo), memcpy(o->hi, seen.hi, sizeof o->hi);
  o->playhead = seen.playhead, o->unity = seen.unity;
  o->making = seen.making, o->wt_frames = seen.wt_frames, o->wt_voice = seen.wt_voice, o->file = seen.file;
}
}  // namespace sedit_live
