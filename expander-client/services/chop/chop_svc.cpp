// SPDX-License-Identifier: GPL-3.0-or-later
// services/chop/chop_svc.cpp - CHOP as a render service (port plan WP1.1): one sample cut into up to 64 slices, played by
// the Rytm's trigs and the sequencer's lane. Replaces, for one voice, sidecar-firmware ace19d7 core/chop/chop.cpp: the
// hits (hit_slice, choose, make_start, knob_overrides, start_note, note_off, live_on / live_off), LAZY's player, the
// audition and the render core. chop.h has what every parameter and slice field does. The slice map's own code
// (GRID, the span, SHUFFLE, NEIGHBOUR CHANCE) is upstream's core/chop/slicemap.cpp, unchanged.
//
// What is not here is LIBRARY's (../library/slices.h): the map files, the edits, TRANSIENT, LAZY's markers, RESAMPLE.
//
// The sample is a row of Sidecar's SAMPLES pool, read whole from expander-core's box pool (common/row_slots.h); a trig
// whose sample is not in yet plays when it is, within 250 ms (kLateMs). The row's map is asked of LIBRARY each time the row
// is chosen ('C' 'R'), again every 50 ms until it answers; a trig waits for the answer as for the sample, but plays GRID 16
// after 200 ms without one. A row that has no map plays GRID 16, as upstream's.
//
// The lane. Upstream's sequencer plays a slice by its number (note 0 = slice 1), its step's notes together as a chord,
// each released by its own note-off; a Rytm trig plays SLC + (note - 60). LANE (17) says which a trig is.
//
// Parameters P1..P16: SRC SLC TUNE MRPH SEED NBR VEL LEV STUT SLEN TAPE TTIM ATK DEC DIR LOOP; OUT ST (16); LANE (17).
//
// Messages: LIBRARY's for the row (library/library_svc.cpp), and, from it too (numbers little endian, row as SRC's:
// bank * 127 + 1..127):
//   'C' 'B' u16 row, u8 slices, u8 alts, u32 frames, u8 voice, alts x (u16 pool slot, u32 frames)
//                                 a map begins: its sample's frames; voice: NEIGHBOUR CHANCE's draw is this voice's
//                                 (0..7); alts (7 at most): the samples RESAMPLE gave slices, in the pool and kept there
//                                 by the sender
//   'C' 'S' u16 row, u8 first, u8 count, count x 30 bytes
//                                 slices first..: u32 start, u32 end, i8 pitch, i8 fine, i8 gain, u8 rev, u16 atk_ms,
//                                 u16 dec_ms, u8 loop, u8 choke, i16 nudge, u8 stut, u8 stut_len, u8 stut_dec, u8 tape,
//                                 u16 tape_ms, u8 nbr, i8 alt, u8 poly, u8 gate (slicemap.h Slice's fields and ranges)
//   'C' 'E' u16 row, u32 id       the map is whole: the row's hits use it from here (a note plays on as it started). The id is
//                                 another for every edit
//   'C' 'K' u16 row, u32 id, u8 voice     the answer to 'C' 'R' when no map needs to be sent: the voice has the row's (id), or
//                                 there is none (0): GRID 16
//   'C' 'X' u16 row               the row's map is no longer to be used, 0 every row's: another sample may be in it
//   'C' 'A' u8 slice, u8 vel      an audition: the slice once, at its own settings
//   'C' 'A' u8 slice, u8 vel, u8 1     RESAMPLE's: alone, once, with the knobs too, no hit cuts it; answered 'C' 'P'
//   'C' 'O' u8 tag, u8 columns, u16 row, u16 pool slot, u32 a, u32 b     the sample's outline, for the editor's page, while the row
//                                 is in that slot: frames a up to b in so many columns; columns 0: the whole sample's, 256 frames a
//                                 bin, from bin a on. Another one ends the one before
//   'C' 'H'                       the playheads are wanted for the next 1.5 s
//   'C' 'L' u8 on                 LAZY: 1 plays the sample from its start, and every trig is a tap; 0 stops it; 2 is a tap
// to the control instance:
//   'C' 'R' u16 row, u32 id       this row is chosen, and that is the map it has here, 0 none
//   'C' 'T' u32 frames            a LAZY tap: the sample's frames played by then (the marker, its latency and its zero
//                                 crossing are the control service's)
//   'C' 'P' u16 0, u32 length, u64 frame     RESAMPLE's slice starts to sound at this frame (exb_block's) and lasts so many;
//                                 length 0: it cannot be played now
//   'C' 'O' u8 tag, u8 n, u32 first, n of them     the outline's next columns (i16 lowest, i16 highest) or bins (i8 each, the
//                                 upper bytes), from number `first` on
//   'C' 'H' u8 n, n x u24 frame   where its notes play now: at once, then 20 times a second while any does, and as they end
// The voice keeps the last ten rows' maps (kMaps, as upstream).
#include <new>
#include <math.h>
#include <string.h>

#include "svc.h"
#include "noise.h"
#include "row_slots.h"
#include "../../upstream/core/chop/slicemap.h"

namespace {

using core::chop::Map;
using core::chop::Slice;
using core::chop::kLoopFwd;
using core::chop::kLoopOff;
using core::chop::kLoopPing;
using core::chop::kMaxAlts;
using core::chop::kMaxSlices;
using core::chop::kMinSlice;
using core::chop::kTapeSpin;
using core::chop::kTapeStop;
using svc::clamp01;
constexpr int kN = svc::kBlock;
inline int zone(float p, int n) { return svc::eng_zone(p, n); }
constexpr int kLane = 17;
constexpr int kNotes = 8;                 // slice players
constexpr int kMaps = 10;                 // slice maps held
constexpr uint32_t kFrames = 1u << 22;    // a sample's frames at most (upstream's kSlotFrames)
constexpr uint32_t kMs = 48;
constexpr uint32_t kLate = 250 * kMs;
constexpr uint32_t kMapWait = 200 * kMs;  // a trig waits so long for LIBRARY's word on the map
constexpr int kDefaultGrid = 16, kKeyRoot = 60;
constexpr float kEdge = 48.0f;            // a jump's fade: 1 ms
constexpr float kKillFrames = 96.0f;      // a cut note's: 2 ms
constexpr float kRelFrames = 1440.0f;     // a looped slice's release: 30 ms
constexpr uint32_t kGateRelMs = 5;        // GATE with DEC HOLD
constexpr uint32_t kStaleOffMs = 3;       // a release this soon after a GATE note is the trig before's
constexpr uint32_t kChordMs = 8;          // the lane's notes this close together are one step's
constexpr uint32_t kBin = 256;            // the outline's (upstream's kBins)
constexpr int kLookData = 24;             // and a message's bytes of it: process() sends 32 at most
constexpr int kLookBins = 2, kLookCols = 2;   // looked at in a chunk: a column is 64 frames at most
constexpr int kWatch = 6000, kHeadsEvery = 200;   // chunks: 1.5 s, 50 ms

inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
inline uint32_t le16(const uint8_t* d) { return d[0] | (uint32_t)d[1] << 8; }
inline uint32_t le32(const uint8_t* d) { return le16(d) | le16(d + 2) << 16; }

struct Ref {                              // a source: a pool slot and the frames it holds (0: none)
  uint16_t slot;
  uint32_t frames;
};
struct Start {
  Ref src, src2;                          // src2: MORPH's partner
  uint8_t rev, loop, tape, stut;
  uint8_t choke, poly, gate;
  bool lazy, keep;                        // keep: RESAMPLE's, which no hit, release or new note cuts
  uint32_t a, b, a2, b2;                  // frames of the sources
  float inc, gain;
  float stut_len, stut_g;                 // a repeat's frames, the level a repeat keeps
  float tape_r0;                          // the tape ramp's source frames
  float atk, dec_k;                       // the attack's step a frame, the decay's factor a frame (1 hold)
  float rel_frames;                       // GATE: the release's frames to -60 dB
};
struct Tail {                             // a note cut by a new start on its player: its last read faded out
  Ref src;
  double pos;
  float inc, g, fade;
  bool on;
};
struct Note {
  Start st;                               // the newest start
  bool posted, kill, rel;                 // since the last chunk
  bool held, live, cut;                   // live: the lane's, not yet released by its note; cut: a kill is on its way
  bool lane;                              // started by the lane
  uint8_t key;
  uint64_t at;                            // the frame it started
  uint32_t order;
  bool on, r_rel, r_kill;                 // the player's
  Start r;
  double u;                               // travelled in the slice (source frames, along its direction)
  int dir, rep;                           // PING's direction, STUTTER's repeat
  float rep_g, env, rel_k, kill_g;
  uint8_t stage;                          // 0 attack 1 on (decaying) 2 release
  Tail tail;
  bool free() const { return !on && !posted; }
};
struct MapSlot {
  uint16_t row;                           // 0 free
  uint8_t voice;
  bool sent, fit;                         // sent: by LIBRARY (else GRID 16); fit: to the sample's frames
  uint32_t id;                            // LIBRARY's, 0 none
  uint32_t used;
  Ref alt[kMaxAlts];
  Map m;
};

inline float rd(const rows::Pcm& p, double pos, float* r) {
  if (pos < 0) pos = 0;
  uint32_t i = (uint32_t)pos;
  float f = (float)(pos - (double)i);
  uint32_t j = i + 1 < p.frames ? i + 1 : i;
  if (i >= p.frames) i = j = p.frames - 1;
  const int16_t* d = p.data;
  if (p.ch == 2) {
    float l = (float)d[2 * i] + f * (float)(d[2 * j] - d[2 * i]);
    *r = (float)d[2 * i + 1] + f * (float)(d[2 * j + 1] - d[2 * i + 1]);
    return l;
  }
  float m = (float)d[i] + f * (float)(d[j] - d[i]);
  *r = m;
  return m;
}
inline float edge(float x, float len) {   // 1 inside, a 1 ms ramp at both ends of a segment (0 outside)
  if (x < 0 || x > len) return 0;
  float a = x / kEdge, b = (len - x) / kEdge;
  float e = a < b ? a : b;
  return e > 1 ? 1 : e;
}

struct Chop {
  const void* sh;                         // the shared part: stress()'s noise
  float p[16];
  bool lane, trig_seen;
  rows::RowSlots rs;
  int row;                                // the SAMPLES row SRC plays, 0 none
  int map;                                // its map slot, -1 none yet
  uint32_t use_n;
  MapSlot maps[kMaps];
  MapSlot next;                           // the map being sent
  uint32_t hits[kMaxSlices];              // NEIGHBOUR CHANCE's draws: each slice's hits since the row was chosen
  uint32_t shuf_seed;
  int shuf_n;
  uint8_t shuf[kMaxSlices];
  float morph;
  Note note[kNotes];
  uint32_t order_n;
  bool pend, pend_seq;
  uint8_t pend_note, pend_vel;
  uint32_t pend_frames;
  bool lazy;
  uint32_t lazy_u;                        // LAZY's player: the frames played
  bool map_ask;                           // a 'C' 'R' to send
  int map_wait;                           // chunks until it is sent again, 0: LIBRARY has answered
  uint32_t map_frames;                    // since the row was chosen, while it has not
  uint32_t tap;                           // a 'C' 'T' to send
  bool tap_due;
  bool take_due;                          // a 'C' 'P' to send
  uint32_t take_len;
  uint64_t take_at;
  struct {                                // the outline LIBRARY asked for
    bool on;
    uint8_t tag, n;                       // n: of buf
    uint16_t row, slot;
    uint32_t a, b, at, end, cols;         // the next column or bin, and where they end; cols 0: bins
    uint8_t buf[kLookData];
  } look;
  int watch, heads_in;                    // the playheads are wanted so long yet; until the next are due
  bool heads_due, heads_on;               // asked for; the last ones sent were some
  Ref got;                                // the pool slot asked for last this chunk, and what it gave
  rows::Pcm got_pcm;
  bool got_ok;

  void init(const void* s) {
    memset((void*)this, 0, sizeof *this);
    sh = s;
    rs.init();
    p[2] = 64, p[6] = 64, p[7] = 100;
    map = -1, shuf_n = -1;
  }
  // a source's frames for this chunk (most notes read one sample: the last answer is kept)
  bool pcm(const Ref& s, rows::Pcm* o) {
    if (!s.frames) return false;
    if (got_ok && got.slot == s.slot && got.frames == s.frames) {
      *o = got_pcm;
      return true;
    }
    if (s.slot == noise::kSlot) *o = noise::pcm(sh);
    else if (!rows::RowSlots::slot_pcm(s.slot, s.frames, o)) return false;
    if (o->frames > kFrames) o->frames = kFrames;
    got = s, got_pcm = *o, got_ok = true;
    return true;
  }
  // ---- the source and its map
  Ref main_ref() const {
    if (row < 1) return Ref{0, 0};
    if (rs.slot_of[row] == rows::kNoSlot) return Ref{0, 0};
    return Ref{rs.slot_of[row], rs.frames_of[row]};
  }
  int map_slot(int r) {   // the row's, -1 not held
    for (int k = 0; k < kMaps; ++k)
      if (maps[k].row == r) return k;
    return -1;
  }
  int map_new() {   // a free slot, else the least recently used one the voice does not play
    int b = -1;
    for (int k = 0; k < kMaps; ++k) {
      if (!maps[k].row) return k;
      if (k != map && (b < 0 || (int32_t)(maps[k].used - maps[b].used) < 0)) b = k;
    }
    return b;
  }
  // the map as the sample allows it (upstream map_fit), once the sample is in
  void fit(MapSlot& x, const rows::Pcm& q) {
    if (x.fit && x.m.frames == q.frames) return;
    x.m.frames = q.frames, x.m.rate = (uint32_t)q.rate, x.m.ch = (uint8_t)q.ch;
    x.fit = true;
    if (x.sent)
      for (int k = x.m.n - 1; k >= 0; --k) {   // a map of a longer file: inside it
        Slice& s = x.m.s[k];
        if (s.alt >= 0) continue;
        if (s.start + kMinSlice > q.frames) {
          memmove(x.m.s + k, x.m.s + k + 1, sizeof(Slice) * (size_t)(x.m.n - k - 1)), --x.m.n;
          continue;
        }
        if (s.end > q.frames) s.end = q.frames;
      }
    if (!x.sent || !x.m.n) core::chop::grid(&x.m, kDefaultGrid, q.data, q.ch);
    shuf_n = -1;
  }
  void set_source() {
    int r = rows::row_of(p[0]);
    rs.select(r);
    if (r == row) return;
    row = r, map = -1, shuf_n = -1;
    memset(hits, 0, sizeof hits);
    if (row) map = map_slot(row);
    ask_map();
  }
  void ask_map() { map_ask = row > 0, map_wait = 0, map_frames = 0; }
  // what LIBRARY says of the row's map: a slot for it, the row's own if it has one
  MapSlot& map_of(int r) {
    int k = map_slot(r);
    if (k < 0) k = map_new();
    if (r == row) map = k, shuf_n = -1, map_ask = false, map_wait = 0;
    return maps[k];
  }
  void forget(int r) {                    // 0: every row
    for (MapSlot& x : maps)
      if (!r || x.row == r) x.row = 0;
    if (row && (!r || r == row)) map = -1, shuf_n = -1, ask_map();
  }
  bool ready() {   // the sample and its map in hand
    if (row < 1) return false;
    rows::Pcm q;
    if (!rs.pcm(row, &q)) return false;
    if (q.frames > kFrames) q.frames = kFrames;
    if (map < 0) map = map_slot(row);
    if (map < 0) {   // none sent: GRID 16
      if ((map_ask || map_wait) && map_frames < kMapWait) return false;
      map = map_new();
      MapSlot& x = maps[map];
      memset((void*)&x, 0, sizeof x);
      x.row = (uint16_t)row;
    }
    maps[map].used = ++use_n;
    fit(maps[map], q);
    return maps[map].m.n > 0;
  }
  // ---- notes
  void knob_overrides(Slice* s, uint32_t rate) const {   // P9..P16: fully down the slice's own
    int z = zone(p[8], 16);   // STUT: SLC, then 2..16
    if (z > 0) s->stut = (uint8_t)(z + 1);
    if (p[9] >= 1) {          // SLEN: 5 ms .. 1 s as a share of the slice
      float ms = 5.0f * powf(200.0f, clamp01((p[9] - 1) / 126.0f));
      uint32_t len = s->end > s->start ? s->end - s->start : 1;
      int pct = (int)(ms * (float)(rate ? rate : 48000) / 1000.0f * 100.0f / (float)len + 0.5f);
      s->stut_len = (uint8_t)clampi(pct, 1, 100);
    }
    z = zone(p[10], 4);       // TAPE: SLC OFF STOP SPIN
    if (z > 0) s->tape = (uint8_t)(z - 1);
    if (p[11] >= 1) s->tape_ms = (uint16_t)(20.0f * powf(200.0f, clamp01((p[11] - 1) / 126.0f)));
    if (p[12] >= 1) s->atk_ms = (uint16_t)(0.5f + 2000.0f * powf(clamp01((p[12] - 1) / 126.0f), 2.0f));
    if (p[13] >= 1) s->dec_ms = p[13] >= 127 ? 0 : (uint16_t)(10.0f * powf(1000.0f, clamp01((p[13] - 1) / 125.0f)));
    z = zone(p[14], 3);       // DIR: SLC FWD REV
    if (z > 0) s->rev = z == 2;
    z = zone(p[15], 4);       // LOOP: SLC OFF FWD PING
    if (z > 0) s->loop = (uint8_t)(z - 1);
  }
  // slice k's source and span there; false: not playable now
  bool span(const MapSlot& x, int k, const Ref& main, Ref* src, rows::Pcm* q, uint32_t* a, uint32_t* b) {
    const Slice& s = x.m.s[k];
    *src = s.alt >= 0 ? (s.alt < x.m.nalt ? x.alt[(int)s.alt] : Ref{0, 0}) : main;
    if (!pcm(*src, q)) return false;
    if (s.alt >= 0) *a = 0, *b = q->frames;
    else core::chop::slice_span(x.m, k, a, b);
    if (*b > q->frames) *b = q->frames;
    return *a + 2 <= *b;
  }
  bool make_start(int k, int vel, bool knobs, Start* o) {
    const MapSlot& x = maps[map];
    const Map& mp = x.m;
    if (k < 0 || k >= mp.n) return false;
    const Ref main = main_ref();
    Slice s = mp.s[k];
    Ref src;
    rows::Pcm q;
    uint32_t a, b;
    if (!span(x, k, main, &src, &q, &a, &b)) return false;
    if (knobs) knob_overrides(&s, (uint32_t)q.rate);
    memset((void*)o, 0, sizeof *o);
    o->src = src;
    o->a = a, o->b = b;
    o->rev = s.rev, o->loop = s.loop, o->tape = s.tape, o->stut = s.stut < 1 ? 1 : s.stut, o->choke = s.choke;
    float tune = knobs ? (float)clampi((int)roundf((p[2] - 64.0f) * 24.0f / 63.0f), -24, 24) : 0.0f;
    float semis = (float)s.pitch + (float)s.fine / 100.0f + tune;
    o->inc = (float)(uint32_t)q.rate / 48000.0f * powf(2.0f, semis / 12.0f);
    float vv = (vel < 1 ? 1 : vel > 127 ? 127 : vel) / 127.0f;
    float sens = knobs ? clamp01(p[6] / 127.0f) : 0.5f;
    float lev = knobs ? p[7] / 127.0f : 0.8f;
    o->gain = powf(10.0f, (float)s.gain / 20.0f) * (1.0f - sens + sens * vv * vv) * lev;
    uint32_t len = b - a;
    o->stut_len = (float)len * (float)(s.stut_len ? s.stut_len : 25) / 100.0f;
    if (o->stut_len < 64) o->stut_len = 64;
    o->stut_g = 1.0f - (float)s.stut_dec / 100.0f;
    o->tape_r0 = o->inc * (float)s.tape_ms * 48.0f * 0.5f;
    if (o->tape_r0 > (float)len * 0.95f) o->tape_r0 = (float)len * 0.95f;
    float af = (float)(s.atk_ms ? s.atk_ms : 0) * 48.0f;
    o->atk = af < 24.0f ? 1.0f / 24.0f : 1.0f / af;
    o->poly = s.poly, o->gate = s.gate;
    if (s.gate) {   // GATE: the level holds while the note is held; DEC is the fade after its note-off
      o->dec_k = 1.0f;
      o->rel_frames = (float)(s.dec_ms ? s.dec_ms : kGateRelMs) * 48.0f;
    } else {
      o->dec_k = s.dec_ms ? expf(-6.9077553f / ((float)s.dec_ms * 48.0f)) : 1.0f;
    }
    if (mp.n > 1) {   // MORPH's partner: the right-hand neighbour (the last slice: its left one)
      Ref src2;
      uint32_t a2, b2;
      if (span(x, k + 1 < mp.n ? k + 1 : k - 1, main, &src2, &q, &a2, &b2)) o->src2 = src2, o->a2 = a2, o->b2 = b2;
    }
    return true;
  }
  static void release_note(Note& n) {
    if (n.held && !n.free()) n.rel = true;
    n.held = false;
  }
  static void kill_note(Note& n) {
    n.held = n.live = false;
    n.cut = true;
    if (!n.free()) n.kill = true;
  }
  uint32_t ms_since(const Note& n) const { return (uint32_t)(svc::cur()->frame / kMs - n.at / kMs); }
  void start_note(const Start& s, bool live, int key) {
    if (s.choke)   // CHOKE: the voice's other notes of the group cut
      for (Note& n : note)
        if (!n.free() && !n.st.keep && n.st.choke == s.choke) kill_note(n);
    if (!s.poly && !s.lazy)   // MONO: the voice's playing notes cut, but POLY ones and the lane's of this step
      for (Note& n : note) {
        if (n.free() || n.cut || n.st.poly || n.st.lazy) continue;
        if (live && n.lane && ms_since(n) <= kChordMs) continue;
        kill_note(n);
      }
    int b = -1;
    for (int k = 0; k < kNotes && b < 0; ++k)
      if (note[k].free()) b = k;
    for (int pass = 0; pass < 2 && b < 0; ++pass)   // the oldest released one, else the oldest
      for (int k = 0; k < kNotes; ++k)
        if ((pass || !note[k].held) && (b < 0 || (int32_t)(note[k].order - note[b].order) < 0)) b = k;
    Note& n = note[b];
    n.st = s, n.posted = true, n.kill = n.rel = false;
    n.held = true, n.cut = false, n.live = n.lane = live, n.key = (uint8_t)key;
    n.at = svc::cur()->frame;
    n.order = ++order_n;
  }
  // the slice a hit plays: the lane's note is the slice, a trig's SLC + (note - 60); then SHUFFLE and NEIGHBOUR CHANCE
  int choose(int key, bool seq) {
    const MapSlot& x = maps[map];
    const int n = x.m.n;
    int k = (seq ? key : zone(p[1], 64) + (key - kKeyRoot)) % n;
    if (k < 0) k += n;
    uint32_t seed = (uint32_t)zone(p[4], 128);
    if (shuf_n != n || shuf_seed != seed) core::chop::shuffle(seed, n, shuf), shuf_n = n, shuf_seed = seed;
    int j = shuf[k];
    int knob = (int)(clamp01(p[5] / 127.0f) * 100.0f + 0.5f);
    int pct = 100 - (100 - (int)x.m.s[j].nbr) * (100 - knob) / 100;
    if (pct > 0) j = core::chop::neighbour(seed ? seed : 0x5EEDu, x.voice, j, n, hits[j]++, pct);
    return j;
  }
  void play(int key, int vel, bool seq, bool live) {
    Start s;
    if (make_start(choose(key, seq), vel, true, &s)) start_note(s, live, key);
  }
  // RESAMPLE's: the slice as a hit at full velocity plays it, once
  void take(int k, int vel) {
    Start s;
    take_len = 0, take_due = true;
    if (lazy || !ready() || !make_start(k, vel, true, &s)) return;
    s.keep = true, s.poly = 1, s.gate = s.choke = 0, s.loop = kLoopOff;
    const float len = (float)(s.b - s.a), part = s.stut_len < len ? s.stut_len : len;
    float way = len + (float)(s.stut - 1) * part;
    if (s.tape == kTapeStop || s.tape == kTapeSpin) way += s.tape_r0;   // the ramp takes twice its frames' time
    const float t = way / (s.inc > 0.01f ? s.inc : 0.01f);
    take_len = t < 1.0f ? 1 : t > 1e9f ? 1000000000u : (uint32_t)t;
    for (Note& x : note) kill_note(x);
    start_note(s, false, 0);
    take_due = false;                     // (once it sounds: players())
  }
  void lazy_tap() {
    for (const Note& n : note)
      if (!n.free() && n.st.lazy) tap = lazy_u, tap_due = true;
  }
  void hit(int key, int vel) {
    if (lazy && !lane) return lazy_tap();   // LAZY: a trig is a tap
    if (ready()) play(key, vel, lane, lane);
    else if (row) pend = true, pend_note = (uint8_t)key, pend_vel = (uint8_t)vel, pend_seq = lane, pend_frames = 0;
  }
  void release(int key) {
    pend = false;
    bool any = false;
    for (Note& n : note)   // the lane's: by its note
      if (n.live && n.key == key) n.live = false, release_note(n), any = true;
    if (any) return;
    // a trig's: the newest held note; a GATE note younger than kStaleOffMs keeps its gate (the release is the trig before's)
    int b = -1;
    for (int k = 0; k < kNotes; ++k) {
      const Note& n = note[k];
      if (n.live || !n.held || n.free() || n.st.keep) continue;
      if (b < 0 || (int32_t)(n.order - note[b].order) > 0) b = k;
    }
    if (b < 0) return;
    if (note[b].st.gate && ms_since(note[b]) < kStaleOffMs) {
      int c = -1;
      for (int k = 0; k < kNotes; ++k) {
        const Note& n = note[k];
        if (k == b || n.live || !n.held || n.free() || n.st.keep || !n.st.gate) continue;
        if (c < 0 || (int32_t)(n.order - note[c].order) > 0) c = k;
      }
      if (c < 0) return;
      b = c;
    }
    release_note(note[b]);
  }
  void event(const svc::Ev& e) {
    switch (e.type) {
      case EXB_EV_PARAM:
        if (e.a < 16) p[e.a] = (float)e.b / 128.0f;
        else if (e.a == kLane) lane = e.b >= 8192;
        break;
      case EXB_EV_TRIG:
        trig_seen = rs.ask = true;   // (LIBRARY: used now)
        report();
        hit(e.a, (int)e.b);
        break;
      case EXB_EV_RELEASE: release(e.a); break;
      case EXB_EV_RESET:
        pend = lazy = false;
        for (Note& n : note) kill_note(n);
        break;
      default: break;
    }
  }
  void report() { morph = clamp01(p[3] / 127.0f), set_source(); }
  void settle() {
    if (!trig_seen) report();
    trig_seen = false;
  }
  // ---- messages
  void msg(int, const uint8_t* d, int n) {
    if (rs.msg(d, n)) return;
    if (n == 2 && d[0] == 'S' && d[1] == 'N') {   // a new LIBRARY: it numbers its maps anew, and LAZY was the one before's
      for (MapSlot& x : maps) x.id = 0;
      if (row) ask_map();
      for (Note& x : note)
        if (lazy) kill_note(x);
      lazy = false;
      return;
    }
    if (n == 2 && d[0] == 'C' && d[1] == 'H') watch = kWatch, heads_due = true;
    if (n < 3 || d[0] != 'C') return;
    const int r = n >= 4 ? (int)le16(d + 2) : 0;
    const bool a_row = r >= 1 && r <= rows::kRows;
    switch (d[1]) {
      case 'B':
        next.row = 0;
        if (n < 11 || !a_row || d[4] < 1 || d[4] > kMaxSlices || d[5] > kMaxAlts || n < 11 + 6 * d[5]) return;
        memset((void*)&next, 0, sizeof next);
        next.row = (uint16_t)r, next.sent = true, next.voice = d[10] & 7;
        next.m.n = d[4], next.m.nalt = d[5], next.m.frames = le32(d + 6);
        for (int k = 0; k < d[5]; ++k) next.alt[k] = Ref{(uint16_t)le16(d + 11 + 6 * k), le32(d + 13 + 6 * k)};
        for (int k = 0; k < next.m.n; ++k) core::chop::slice_defaults(&next.m.s[k], 0, 0);
        break;
      case 'S': {
        if (n < 6 || r != next.row || !a_row || d[4] + d[5] > next.m.n || n < 6 + 30 * d[5]) return;
        const uint8_t* q = d + 6;
        for (int k = d[4]; k < d[4] + d[5]; ++k, q += 30) next.m.s[k] = slice_of(q, next.m.nalt);
        break;
      }
      case 'E': {
        if (!a_row || r != next.row) return;
        MapSlot& x = map_of(r);
        x = next, next.row = 0;
        x.id = n >= 8 ? le32(d + 4) : 0, x.used = ++use_n;
        break;
      }
      case 'K': {
        if (n < 9 || !a_row) return;
        const uint32_t id = le32(d + 4);
        const int k = map_slot(r);
        if (id && (k < 0 || maps[k].id != id)) {   // it went meanwhile
          map_ask = map_ask || r == row;
          return;
        }
        MapSlot& x = map_of(r);
        if (k >= 0 && (id || !x.sent)) return;
        memset((void*)&x, 0, sizeof x);
        x.row = (uint16_t)r, x.voice = d[8] & 7, x.used = ++use_n;
        break;
      }
      case 'X':
        if (n >= 4) forget(r);
        break;
      case 'A': {
        Start s;
        if (n >= 5 && d[4] == 1) return take(d[2], d[3]);
        if (n >= 4 && !lazy && ready() && make_start(d[2], d[3], false, &s)) {
          start_note(s, false, 0);
          for (Note& x : note) x.held = x.held && x.order != order_n;   // plays to its end: no release
        }
        break;
      }
      case 'O':
        if (n < 16 || !a_row_of(le16(d + 4))) return;
        look.on = true, look.tag = d[2], look.n = 0, look.cols = d[3], look.row = (uint16_t)le16(d + 4), look.slot = (uint16_t)le16(d + 6);
        look.a = le32(d + 8), look.b = le32(d + 12), look.at = look.cols ? 0 : look.a;
        break;
      case 'L':
        if (d[2] == 2) {
          if (lazy) lazy_tap();
          break;
        }
        for (Note& x : note)
          if (d[2] || lazy) kill_note(x);
        lazy = false;
        if (d[2] && ready()) {
          rows::Pcm q;
          Start s;
          memset((void*)&s, 0, sizeof s);
          s.src = main_ref();
          if (!pcm(s.src, &q)) return;
          s.b = q.frames, s.inc = (float)(uint32_t)q.rate / 48000.0f, s.gain = 0.8f, s.stut = 1;
          s.atk = 1.0f / 24.0f, s.dec_k = 1.0f, s.lazy = lazy = true;
          lazy_u = 0;
          start_note(s, false, 0);
        }
        break;
      default: break;
    }
  }
  static Slice slice_of(const uint8_t* q, int nalt) {
    Slice s;
    memset(&s, 0, sizeof s);
    s.start = le32(q), s.end = le32(q + 4);
    s.pitch = (int8_t)clampi((int8_t)q[8], -24, 24), s.fine = (int8_t)clampi((int8_t)q[9], -50, 50);
    s.gain = (int8_t)clampi((int8_t)q[10], -24, 12), s.rev = q[11] != 0;
    s.atk_ms = (uint16_t)clampi((int)le16(q + 12), 0, 2000), s.dec_ms = (uint16_t)clampi((int)le16(q + 14), 0, 10000);
    s.loop = (uint8_t)clampi(q[16], 0, 2), s.choke = (uint8_t)clampi(q[17], 0, 4);
    s.nudge = (int16_t)clampi((int16_t)le16(q + 18), -2400, 2400);
    s.stut = (uint8_t)clampi(q[20], 1, 16), s.stut_len = (uint8_t)clampi(q[21], 1, 100);
    s.stut_dec = (uint8_t)clampi(q[22], 0, 90), s.tape = (uint8_t)clampi(q[23], 0, 2);
    s.tape_ms = (uint16_t)clampi((int)le16(q + 24), 20, 4000), s.nbr = (uint8_t)clampi(q[26], 0, 100);
    s.alt = (int8_t)q[27] >= 0 && q[27] < nalt ? (int8_t)q[27] : (int8_t)-1;
    s.poly = q[28] != 0, s.gate = q[29] != 0;
    return s;
  }
  static bool a_row_of(uint32_t r) { return r >= 1 && r <= (uint32_t)rows::kRows; }
  // ---- the editor's page: the outline, upstream's (outline() and overview_step()), a little of it a chunk
  void look_step() {
    rows::Pcm q;
    if (rs.slot_of[look.row] != look.slot || !rows::RowSlots::slot_pcm(look.slot, rs.frames_of[look.row], &q)) return (void)(look.on = false);
    if (q.frames > kFrames) q.frames = kFrames;
    const uint32_t b = look.b < q.frames ? look.b : q.frames;
    look.end = look.cols ? look.cols : (q.frames + kBin - 1) / kBin;
    if (look.at >= look.end || (look.cols && look.a >= b)) return (void)(look.on = false);
    const int size = look.cols ? 4 : 2, room = kLookData / size;
    const double span = look.cols ? (double)(b - look.a) / look.cols : 0;
    for (int k = 0; k < (look.cols ? kLookCols : kLookBins) && look.n < room && look.at < look.end; ++k, ++look.at) {
      uint32_t i0 = look.at * kBin, i1 = i0 + kBin < q.frames ? i0 + kBin : q.frames, stp = 1;
      if (look.cols) {
        i0 = look.a + (uint32_t)(span * look.at), i1 = look.a + (uint32_t)(span * (look.at + 1));
        if (i1 <= i0) i1 = i0 + 1;
        if (i1 > b) i1 = b;
        stp = (i1 - i0) / 64 + 1;
      }
      int lo = 0, hi = 0;
      for (uint32_t i = i0; i < i1; i += stp) {
        const int x = q.ch == 2 ? ((int)q.data[2 * i] + q.data[2 * i + 1]) >> 1 : q.data[i];
        lo = x < lo ? x : lo, hi = x > hi ? x : hi;
      }
      uint8_t* o = look.buf + size * look.n++;
      if (look.cols) o[0] = (uint8_t)lo, o[1] = (uint8_t)(lo >> 8), o[2] = (uint8_t)hi, o[3] = (uint8_t)(hi >> 8);
      else o[0] = (uint8_t)(lo >> 8), o[1] = (uint8_t)(hi >> 8);
    }
    if (look.n < room && look.at < look.end) return;
    uint8_t m[8 + kLookData] = {'C', 'O', look.tag, look.n};
    const uint32_t first = look.at - look.n;
    memcpy(m + 4, &first, 4), memcpy(m + 8, look.buf, (size_t)(size * look.n));
    if (exb_send(svc::control_of(), EXB_EV_MSG, 0, 0, m, 8 + size * look.n, 0) == 0) look.n = 0, look.on = look.at < look.end;
  }
  void heads() {
    if (watch) --watch;
    if (heads_in) --heads_in;
    if (!watch || (heads_in && !heads_due)) return;
    uint8_t m[3 + 3 * kNotes] = {'C', 'H'};
    int k = 0;
    for (const Note& n : note) {
      const int32_t at = n.on ? (int32_t)(n.r.rev ? (double)n.r.b - 1.0 - n.u : (double)n.r.a + n.u) : -1;
      if (at >= 0) m[3 + 3 * k] = (uint8_t)at, m[4 + 3 * k] = (uint8_t)(at >> 8), m[5 + 3 * k++] = (uint8_t)(at >> 16);
    }
    m[2] = (uint8_t)k;
    if (!k && !heads_on && !heads_due) return;
    if (exb_send(svc::control_of(), EXB_EV_MSG, 0, 0, m, 3 + 3 * k, 0) == 0) heads_due = false, heads_on = k > 0, heads_in = kHeadsEvery;
  }
  bool to_tell() const { return map_ask || map_wait || tap_due || take_due || look.on || (watch && (heads_due || heads_on)); }
  void tell() {   // once a chunk; what the runtime has no room for waits for the next
    rs.tell();
    if (map_ask || map_wait) map_frames += kN;
    if (map_wait && !--map_wait) map_ask = true;
    if (map_ask) {
      const uint32_t id = map >= 0 && maps[map].row == row ? maps[map].id : 0;
      const uint8_t m[8] = {'C', 'R', (uint8_t)row, (uint8_t)(row >> 8), (uint8_t)id, (uint8_t)(id >> 8), (uint8_t)(id >> 16), (uint8_t)(id >> 24)};
      if (exb_send(svc::control_of(), EXB_EV_MSG, 0, 0, m, 8, 0) == 0) map_ask = false, map_wait = svc::kAskAgain;
    }
    if (tap_due) {
      const uint8_t m[6] = {'C', 'T', (uint8_t)tap, (uint8_t)(tap >> 8), (uint8_t)(tap >> 16), (uint8_t)(tap >> 24)};
      if (exb_send(svc::control_of(), EXB_EV_MSG, 0, 0, m, 6, 0) == 0) tap_due = false;
    }
    if (take_due) {
      uint8_t m[16] = {'C', 'P'};
      memcpy(m + 4, &take_len, 4), memcpy(m + 8, &take_at, 8);
      if (exb_send(svc::control_of(), EXB_EV_MSG, 0, 0, m, 16, 0) == 0) take_due = false;
    }
    if (look.on) look_step();
    heads();
  }
  bool sounding() const {
    if (pend || rs.to_tell() || to_tell()) return true;
    for (const Note& n : note)
      if (!n.free() || n.tail.on) return true;
    return false;
  }

  // ---- the players (upstream's render core)
  // one note's frames added into l / r (r null: mono, the pair summed); false when it ended
  bool render_note(Note& n, const rows::Pcm& p1, const rows::Pcm* p2, float* l, float* r) {
    const Start& s = n.r;
    const float len = (float)(s.b - s.a);
    const float len2 = p2 ? (float)(s.b2 - s.a2) : 0;
    float m = p2 ? morph : 0.0f;
    float gm1 = 1.0f, gm2 = 0.0f;
    if (m > 0.0005f) gm1 = cosf(m * 1.5707963f), gm2 = sinf(m * 1.5707963f);
    const float sc = 1.0f / 32768.0f;
    for (int i = 0; i < kN; ++i) {
      if (n.r_kill) {
        n.kill_g -= 1.0f / kKillFrames;
        if (n.kill_g <= 0) return false;
      }
      if (n.stage == 0) {
        n.env += s.atk;
        if (n.env >= 1) n.env = 1, n.stage = 1;
      } else if (n.stage == 1) {
        if (s.dec_k < 1) {
          n.env *= s.dec_k;
          if (n.env < 0.001f) return false;
        }
      } else {
        n.env *= n.rel_k;
        if (n.env < (s.gate ? 0.001f : 0.0001f)) return false;
      }
      // where it reads: u along the slice (STUTTER's repeats over its first part)
      bool last_seg = n.rep >= (int)s.stut - 1;
      float seg = last_seg ? len : (s.stut_len < len ? s.stut_len : len);
      float u = (float)n.u;
      float g = s.gain * n.env * n.kill_g * n.rep_g;
      if (s.loop != kLoopPing || !last_seg) g *= edge(u, seg);
      double pos = s.rev ? (double)s.b - 1.0 - n.u : (double)s.a + n.u;
      float xr, xl = rd(p1, pos, &xr);
      if (gm2 > 0) {   // MORPH: the neighbour at the same place (time-aligned starts), equal power
        float yr = 0, yl = 0;
        if (u < len2) {
          double at2 = s.rev ? (double)s.b2 - 1.0 - n.u : (double)s.a2 + n.u;
          float e2 = edge(u, len2);
          yl = rd(*p2, at2, &yr) * e2, yr *= e2;
        }
        xl = xl * gm1 + yl * gm2, xr = xr * gm1 + yr * gm2;
      }
      xl *= g * sc, xr *= g * sc;
      if (r) l[i] += xl, r[i] += xr;
      else l[i] += 0.5f * (xl + xr);
      // the speed: TAPE STOP falls to zero over the end, SPIN-UP rises from zero at the start
      float spd = s.inc;
      if (s.tape == kTapeStop && s.loop == kLoopOff && last_seg) {
        float rem = len - u;
        if (rem < s.tape_r0) {
          spd = s.inc * sqrtf(rem > 0 ? rem / s.tape_r0 : 0);
          if (spd < s.inc * 0.004f) return false;
        }
      } else if (s.tape == kTapeSpin && n.rep == 0 && u < s.tape_r0) {
        float q = sqrtf(u / s.tape_r0);
        spd = s.inc * (q < 0.03f ? 0.03f : q);
      }
      if (s.loop == kLoopPing && last_seg) {
        n.u += n.dir * spd;
        if (n.u >= len - 1) n.u = 2.0 * (len - 1) - n.u, n.dir = -1;
        if (n.u <= 0) n.u = -n.u, n.dir = 1;
        if (n.u > len - 1) n.u = len - 1;
      } else {
        n.u += spd;
        if (n.u >= seg) {
          if (!last_seg) {
            n.u -= seg, ++n.rep, n.rep_g *= s.stut_g;
          } else if (s.loop == kLoopFwd) {
            n.u -= len;
            if (n.u < 0) n.u = 0;
          } else {
            return false;
          }
        }
      }
    }
    return true;
  }
  void render_tail(Tail& t, float* l, float* r) {
    const float sc = 1.0f / 32768.0f;
    rows::Pcm q;
    if (!pcm(t.src, &q)) t.on = false;
    for (int i = 0; i < kN && t.on; ++i) {
      t.g -= t.fade;
      if (t.g <= 0) { t.on = false; break; }
      float xr, xl = rd(q, t.pos, &xr);
      t.pos += t.inc;
      if (t.pos >= q.frames - 1 || t.pos < 0) { t.on = false; break; }
      xl *= t.g * sc, xr *= t.g * sc;
      if (r) l[i] += xl, r[i] += xr;
      else l[i] += 0.5f * (xl + xr);
    }
  }
  void players(float* l, float* r) {
    for (Note& n : note) {
      if (n.posted) {
        n.posted = false;
        if (n.st.keep) take_at = svc::cur()->frame, take_due = true;
        if (n.on) {   // the player was busy: its sound fades out as a tail
          Tail& t = n.tail;
          t.src = n.r.src;
          t.pos = n.r.rev ? (double)n.r.b - 1.0 - n.u : (double)n.r.a + n.u;
          t.inc = n.r.rev ? -n.r.inc : n.r.inc;
          t.g = n.r.gain * n.env * n.kill_g * n.rep_g, t.fade = t.g / kKillFrames, t.on = t.g > 0;
        }
        n.r = n.st;
        n.u = 0, n.dir = 1, n.rep = 0, n.rep_g = 1, n.env = 0, n.stage = 0, n.kill_g = 1;
        n.r_rel = n.r_kill = false;
        n.rel_k = n.r.gate ? expf(-6.9077553f / n.r.rel_frames) : expf(-9.2103404f / kRelFrames);
        n.on = n.r.b > n.r.a;
      }
      if (n.tail.on) render_tail(n.tail, l, r);
      if (!n.on) {
        n.kill = n.rel = false;
        continue;
      }
      if (n.kill) n.r_kill = true, n.kill = false;
      if (n.rel && !n.r_rel) {
        n.r_rel = true;
        if (n.r.loop != kLoopOff || n.r.gate) n.stage = 2;   // (a one-shot plays on to its end / its decay)
      }
      n.rel = false;
      rows::Pcm p1, p2;
      bool on = pcm(n.r.src, &p1);
      const bool two = on && n.r.src2.frames && morph > 0.0005f && pcm(n.r.src2, &p2);
      if (on) on = render_note(n, p1, two ? &p2 : nullptr, l, r);
      if (n.r.lazy) lazy_u = (uint32_t)n.u;
      n.on = on;
    }
  }
  bool render(int16_t* l, int16_t* r, bool st) {
    got_ok = false;
    if (pend) {
      if (ready()) pend = false, play(pend_note, pend_vel, pend_seq, false);
      else if ((pend_frames += kN) > kLate) pend = false;
    }
    float a[kN] = {0}, b[kN] = {0};
    players(a, st ? b : nullptr);
    rs.held = rows::kNoSlot;   // the slot it plays, for LIBRARY's pin: the newest note's
    uint32_t o = 0;
    for (const Note& n : note)
      if (!n.free() && n.order >= o && n.r.src.slot < rows::kNoSlot) o = n.order, rs.held = n.r.src.slot;
    tell();
    if (st) svc::soft_rows2(a, b, l, r, kN);
    else svc::soft_rows(a, l, r, kN);
    return sounding();
  }
};

using Inst = svc::Runner<Chop>;

void* make(const exb_make* m) {
  if (m->rate != 48000 || !m->shared || m->mem_bytes < sizeof(Inst)) return nullptr;
  void* mem = exb_alloc(sizeof(Inst));
  if (!mem) return nullptr;
  Inst* x = new (mem) Inst();
  x->ctx.seed();
  x->m.init(m->shared);
  return x;
}
int process(void* inst, const exb_block* b) { return static_cast<Inst*>(inst)->process(b); }
// The worst state (Q32): eight POLY slices looping forward, each with MORPH, of a stereo sample. No pool slot can be read
// here, so they read the shared part's noise.
void stress(void* inst) {
  Chop& v = static_cast<Inst*>(inst)->m;
  v.morph = 0.5f, v.p[3] = 64;
  for (int k = 0; k < kNotes; ++k) {
    Note& n = v.note[k];
    Start& s = n.st;
    memset((void*)&s, 0, sizeof s);
    s.src = s.src2 = Ref{noise::kSlot, noise::kFrames};
    s.a = (uint32_t)k * 1000, s.b = s.a + 8000, s.a2 = s.a + 300, s.b2 = s.a2 + 8000;
    s.loop = kLoopFwd, s.rev = k & 1, s.poly = 1, s.stut = 1;
    s.inc = 1.1f + 0.1f * k, s.gain = 0.5f, s.stut_len = 64, s.stut_g = 1, s.atk = 1.0f / 24.0f, s.dec_k = 1.0f - 1e-7f;
    n.posted = n.held = true, n.order = ++v.order_n;
  }
}

const exb_render kRender = {EXB_IF, noise::init, make, process, stress, nullptr};

}  // namespace

EXB_DESC = {.name = "CHOP", .version = 1, .kind = EXB_KIND_RENDER, .out_count = 2, .queue = 64,
            .inst_bytes = sizeof(Inst) + 64, .shared_bytes = noise::kSharedBytes};
EXB_PORTS = {{"OUT L", 0}, {"OUT R", EXB_PORT_PAIR}};
#define P(n, d) {.name = n, .def = (uint16_t)((d) * 128), .mod = EXB_MOD_CONT, .lo = 0, .hi = 16383}
#define S(n, d, k) {.name = n, .def = (uint16_t)((d) * 128), .mod = EXB_MOD_STEP, .steps = k, .lo = 0, .hi = 16383}
EXB_PARAMS = {{.name = "SRC", .def = 0, .mod = EXB_MOD_OFF, .lo = 0, .hi = 16383}, S("SLC", 0, 64), P("TUNE", 64),
              P("MRPH", 0), S("SEED", 0, 128), P("NBR", 0), P("VEL", 64), P("LEV", 100), S("STUT", 0, 16), P("SLEN", 0),
              S("TAPE", 0, 4), P("TTIM", 0), P("ATK", 0), P("DEC", 0), S("DIR", 0, 3), S("LOOP", 0, 4),
              {.name = "OUT ST", .def = 0, .mod = EXB_MOD_OFF, .steps = 2, .lo = 0, .hi = 16383},
              {.name = "LANE", .def = 0, .mod = EXB_MOD_OFF, .steps = 2, .lo = 0, .hi = 16383}};
EXB_ENTRY { return &kRender; }
