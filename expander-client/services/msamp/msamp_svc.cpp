// SPDX-License-Identifier: GPL-3.0-or-later
// services/msamp/msamp_svc.cpp - MULTISAMPLE as a render service (port plan WP1.1): an instrument's regions played by key and
// velocity, with layers, round robin, release regions, loops, envelopes and the chord parameters. Replaces, for one voice,
// sidecar-firmware ace19d7 core/msamp/msamp.cpp's trig, play_key, start_region, release_voice and render core. msamp.h and
// sfz.h have what the parameters and a region's numbers do.
//
// What is not here is LIBRARY's (../library/instruments.h): the .sfz and .elmulti readers, the INSTRUMENTS list, the
// loading. It sends an instrument as numbers and pool slots, once every sample of it is in expander-core's box pool, whole
// or its start, and keeps them there until it takes the instrument back. It also lets the voice read the pool
// (exb_pool_from); without that every region is silent. A trig whose instrument is not here yet waits up to 250 ms (kLate).
//
// Of a slot that holds a sample's start only, a note reads the rest from the card while it plays: upstream's stream_step
// and ring, with exb_pool_fetch for its card queue. Each note has a ring in the instance's memory and one read under way,
// straight into the ring; the runtime reads the most urgent of all voices' first. As upstream: 300 ms read ahead, STRT
// stays inside the start, a loop that is not whole in the pool does not play, a note that runs dry fades out and in over
// 1 ms and keeps its time, and one about to (30 ms) takes the reads of the voice's oldest released note.
//
// Parameters P1..P16: INST VEL LEV RTRG ATK DEC SUS REL TUN FIN STRT LOOP CHD INV SPR VOI; OUT ST (16).
//
// Messages (numbers little endian; row is INST's: bank * 127 + 1..127). From LIBRARY:
//   'M' 'B' u16 row, u16 regions, u16 samples      an instrument begins (1024 and 512 at most, as upstream)
//   'M' 'S' u16 row, u16 first, u16 count, count x 14 bytes
//           samples: u16 pool slot (0x3FFF: missing, its regions are silent), u32 frames (the file's), u32 loop start, u32 loop end
//           (inclusive; end 0xFFFFFFFF: none). The loop is the file's own, else the first region's on that sample that
//           has a loop_end (upstream plan_sample)
//   'M' 'R' u16 row, u16 first, u16 count, count x 92 bytes
//           regions, sfz.h Region's fields: u16 sample, u8 lokey, hikey, keycenter, lovel, hivel, trigger (1 release),
//           loop_mode (0 the file's 1 no_loop 2 one_shot 3 loop_continuous 4 loop_sustain), u8 0, i16 transpose, i16
//           pitch_keytrack, u16 seq_length, u16 seq_position, u16 0, u32 offset, end, loop_start, loop_end (0xFFFFFFFF
//           unset), f32 tune, volume, amplitude, pan, width, position, amp_veltrack, lorand, hirand, attack, hold, decay,
//           sustain, release
//   'M' 'E' u16 row                                it is whole: the row's trigs play it from here. (When a part of
//                                                  it is missing the voice drops it and asks again)
//   'M' 'X' u16 row                                it is taken back (its samples may leave the pool)
//   'M' 'A' u16 row, u8 state                      the answer to 'M' 'W': 0 no instrument in the row, 1 on its way, 2 here
//   'M' 'P' u16 row, u8 key, u8 velocity            heard from a page: this row's instrument, every knob in its middle; a note that
//                                                  comes first waits for it. Until velocity 0, or the track's own next trig: then
//                                                  the voice has its own knobs again
//   'S' 'N'                                        a new LIBRARY: the voice's instruments no longer count
// To LIBRARY:
//   'M' 'W' u16 row, u8 here                       the row INST has (0 none) and whether its instrument is here: at each new
//                                                  row, and at a trig that waits; again every kAskAgain chunks until 'M' 'A'
// The voice keeps eight instruments (kSlots, as upstream) in its wanted memory, two in the least.
#include <new>
#include <math.h>
#include <string.h>

#include "svc.h"
#include "look.h"
#include "chord.h"
#include "noise.h"
#include "row_slots.h"

namespace {

constexpr int kN = svc::kBlock;
constexpr int kNotes = 16, kLayers = 4;
constexpr int kRegions = 1024, kSamples = 512;
constexpr int kLeast = 2, kWanted = 8;    // instruments held
constexpr uint32_t kUnset = 0xFFFFFFFFu;
constexpr uint32_t kLate = 12000;         // 250 ms
constexpr int kSampleBytes = 14, kRegionBytes = 92;
constexpr uint32_t kRing = 65536, kLeastRing = 8192;   // values a note's ring holds, a power of two: in the wanted memory, in the least
constexpr uint32_t kChunk = 32768 / 2;    // values a read brings at most (upstream's kStreamChunk)
constexpr float kAheadMs = 300, kCriticalMs = 30;
constexpr uint32_t kMargin = 64;          // frames behind the reader that stay in the ring
constexpr int kTries = 8;                 // a read that brings nothing, so often: the note plays what it has
enum : uint8_t { kLoopAuto, kNoLoop, kOneShot, kLoopContinuous, kLoopSustain };
enum : uint8_t { kTrigAttack, kTrigRelease };

inline uint32_t le16(const uint8_t* d) { return d[0] | (uint32_t)d[1] << 8; }
inline uint32_t le32(const uint8_t* d) { return le16(d) | le16(d + 2) << 16; }

struct Sample {
  uint16_t slot;
  bool has_loop;
  uint32_t frames;
  uint32_t loop_s, loop_e;                // inclusive
};
struct Region {
  uint16_t sample;
  uint8_t lokey, hikey, keycenter, lovel, hivel, trigger, loop_mode;
  int16_t transpose, pitch_keytrack;
  uint16_t seq_length, seq_position;
  uint32_t offset, end, loop_start, loop_end;
  float tune, volume, amplitude, pan, width, position, amp_veltrack, lorand, hirand;
  float attack, hold, decay, sustain, release;
};
struct Instrument {
  int row;                                // 0 free
  bool ready;                             // 'M' 'E' came
  int nregions, nsamples;
  int parts;                              // regions and samples still to come
  uint32_t used;
  Region region[kRegions];
  Sample sample[kSamples];
  uint16_t seq[kRegions];                 // round robin counters
};
struct Start {
  uint16_t slot;                          // the sample: its pool slot and frames
  uint32_t frames;
  uint32_t head_n;                        // held in the slot, from the first on; less than frames: the note streams the rest
  float pl, pr, wd;                       // a pair's gains (pan, position) and its width
  uint32_t end;                           // exclusive
  double pos;
  float inc, gain;
  uint32_t loop_s, loop_e;                // exclusive end
  uint8_t mode;                           // 0 none, 1 continuous, 2 sustain (the loop while held)
  bool one_shot;                          // a note-off does not release it
  uint32_t att, hold;                     // samples
  float dcoef, sus, rcoef;
};
// A note's stream: the frames from head_n on, which the ring holds as frame & (its frames - 1)
struct Stream {
  bool on;
  uint32_t w0, wp, end;                   // the ring's frames came from w0 on and go up to wp; no more than up to end
  uint32_t asked;                         // the read under way
  int16_t fetch;                          // its number, -1 none
  bool drop;                              // it is of the note before this one
  uint8_t fails;
};
struct Note {
  Start st;                               // the newest start
  bool posted, kill, rel;                 // since the last chunk (rel: until it is taken)
  bool held;
  bool rtrig;                             // a release region's
  uint8_t key;
  uint32_t order;
  bool on, r_rel, sounded;                // the player's
  Start r;
  double pos;
  uint8_t stage;                          // 0 attack 1 hold 2 decay 3 sustain 4 release
  uint32_t n;                             // samples in the stage
  float lvl;
  float ug;                               // the fade of a note that runs dry (1 sounding)
  Stream s;
  bool free() const { return !on && !posted; }
};

inline float tscale(float v) { return exp2f((v - 64.0f) / 16.0f); }
inline float coef(float secs) {   // per sample, -60 dB after secs
  float n = secs * 48000.0f;
  return n < 48 ? expf(-6.9078f / 48.0f) : expf(-6.9078f / n);
}
inline float herm(float xm1, float x0, float x1, float x2, float t) {
  float c = (x1 - xm1) * 0.5f, w = x0 - x1, a = c + w + w + (x2 - x0) * 0.5f, b = c + w + a;
  return ((a * t - b) * t + c) * t + x0;
}

struct Multi {
  static constexpr int kGainParam = 17;
  svc::Gain gain;
  bool pooled() const { return true; }
  float weight = 0;                 // of its notes (svc::together): their envelopes
  const void* sh;                         // the shared part: stress()'s noise
  Instrument* inst;                       // [slots]
  int slots;
  float p[16];
  bool guest;                             // p is 'M' 'P''s, and `own` the voice's
  float own[16];
  bool trig_seen;
  int row;                                // the row INST has
  int cur;                                // its instrument, -1 not here
  int next;                               // the one being sent, -1 none
  bool ask;                               // a 'M' 'W' to send
  int wait;                               // chunks until it is sent again, 0 answered
  uint32_t use_n, order_n, rnd;
  uint8_t key_vel[128];                   // each key's last velocity (release regions)
  Note note[kNotes];
  int16_t* rings;                         // [kNotes * ring_n]
  uint32_t ring_n;
  int stolen;                             // chunks until another note may lose its reads
  bool pend;
  uint8_t pend_note, pend_vel;
  chord::Chord pend_chord;          // the trig's: CHD may have changed by the time its instrument is there
  uint32_t pend_frames;
  chord::Head head;
  look::Notes pic;                        // LIBRARY's picture of it (look.h)

  void init(const void* s, Instrument* in, int n, int16_t* r, uint32_t rn) {
    memset((void*)this, 0, sizeof *this);
    sh = s, inst = in, slots = n, rings = r, ring_n = rn;
    for (Note& x : note) x.s.fetch = -1;
    cur = next = -1, rnd = 22222;
    middle();
    head.g = 1.0f, gain = {};
  }
  void middle() {
    memset(p, 0, sizeof p);
    p[1] = 127, p[2] = 100;
    for (int k = 4; k < 10; ++k) p[k] = 64;
  }
  // ---- heard from a page
  void hear(int r, int key, int vel) {
    if (!vel) return leave();
    if (!guest) memcpy(own, p, sizeof own), guest = true;
    middle(), gain.now = 1.0f;
    p[0] = (float)((r - 1) % 127 + 1) + (float)((r - 1) / 127 * 16) / 128.0f;
    select();
    pend = false;
    if (cur >= 0) trig(key, vel, chord::of(p));
    else pend = ask = true, pend_note = (uint8_t)key, pend_vel = (uint8_t)vel, pend_chord = chord::of(p), pend_frames = 0;
  }
  void leave() {
    if (!guest) return;
    guest = pend = false;
    release_voice(false);
    memcpy(p, own, sizeof p);
    select();
  }
  // ---- the instruments
  int find(int r) const {
    for (int k = 0; k < slots; ++k)
      if (inst[k].row == r && inst[k].ready) return k;
    return -1;
  }
  void select() {
    const int r = rows::row_of(p[0]);
    if (r != row) row = r, ask = true;
    cur = row ? find(row) : -1;
    if (cur >= 0) inst[cur].used = ++use_n;
  }
  Instrument* sending(int r) { return next >= 0 && r && inst[next].row == r ? &inst[next] : nullptr; }
  void msg(int, const uint8_t* d, int n) {
    if (!n) return (void)(ask = row != 0);   // one the runtime had no room for: LIBRARY sends what is not here
    if (pic.a.msg(d, n)) return;
    if (n == 2 && d[0] == 'S' && d[1] == 'N') {
      leave();
      for (int k = 0; k < slots; ++k) inst[k].row = 0;
      cur = next = -1, ask = row != 0;
      return;
    }
    if (n < 4 || d[0] != 'M') return;
    if (d[1] == 'A' && (int)le16(d + 2) == row) wait = 0;
    const int r = (int)le16(d + 2);
    if (r < 1 || r > rows::kRows) return;
    switch (d[1]) {
      case 'B': {
        if (next >= 0) inst[next].row = 0;   // (an unfinished one)
        next = -1;
        if (n < 8 || le16(d + 4) < 1 || le16(d + 4) > (uint32_t)kRegions || le16(d + 6) > (uint32_t)kSamples) return;
        int b = -1;   // a free place, else the least recently used but the one the voice has
        for (int k = 0; k < slots; ++k) {
          if (!inst[k].row) { b = k; break; }
          if (k != cur && (b < 0 || (int32_t)(inst[k].used - inst[b].used) < 0)) b = k;
        }
        Instrument& x = inst[next = b];
        x.row = r, x.ready = false;
        x.nregions = (int)le16(d + 4), x.nsamples = (int)le16(d + 6), x.parts = x.nregions + x.nsamples;
        for (int k = 0; k < x.nregions; ++k) x.region[k].hikey = 0, x.region[k].lokey = 1, x.seq[k] = 0;   // (not sent: no key)
        for (int k = 0; k < x.nsamples; ++k) x.sample[k].frames = 0;
        break;
      }
      case 'S': case 'R': {
        Instrument* x = sending(r);
        const bool smp = d[1] == 'S';
        const int size = smp ? kSampleBytes : kRegionBytes;
        if (!x || n < 8) return;
        const int first = (int)le16(d + 4), count = (int)le16(d + 6);
        if (first + count > (smp ? x->nsamples : x->nregions) || n < 8 + count * size) return;
        for (int k = 0; k < count; ++k)
          if (smp) x->sample[first + k] = sample_of(d + 8 + k * size);
          else x->region[first + k] = region_of(d + 8 + k * size);
        x->parts -= count;
        break;
      }
      case 'E': {
        Instrument* x = sending(r);
        if (!x || x->parts) {
          if (x) x->row = 0, next = -1;
          if (r == row && cur < 0) ask = true;
          return;
        }
        const int old = find(r);
        if (old >= 0) inst[old].row = 0;
        x->ready = true, x->used = ++use_n;
        if (r == row) cur = next;
        next = -1;
        break;
      }
      case 'P':
        if (n >= 6) hear(r, d[4] & 127, d[5] & 127);
        break;
      case 'X':
        for (int k = 0; k < slots; ++k)
          if (inst[k].row == r) {
            inst[k].row = 0;
            if (k == cur) cur = -1;
            if (k == next) next = -1;
          }
        break;
      default: break;
    }
  }
  static Sample sample_of(const uint8_t* d) {
    Sample s;
    s.slot = (uint16_t)le16(d), s.frames = s.slot == rows::kNoSlot ? 0 : le32(d + 2);
    s.loop_s = le32(d + 6), s.loop_e = le32(d + 10);
    s.has_loop = s.loop_e != kUnset && s.loop_e > s.loop_s && s.loop_e < s.frames;
    return s;
  }
  static Region region_of(const uint8_t* d) {
    Region r;
    r.sample = (uint16_t)le16(d);
    r.lokey = d[2], r.hikey = d[3], r.keycenter = d[4], r.lovel = d[5], r.hivel = d[6], r.trigger = d[7], r.loop_mode = d[8];
    r.transpose = (int16_t)le16(d + 10), r.pitch_keytrack = (int16_t)le16(d + 12);
    r.seq_length = (uint16_t)le16(d + 14), r.seq_position = (uint16_t)le16(d + 16);
    r.offset = le32(d + 20), r.end = le32(d + 24), r.loop_start = le32(d + 28), r.loop_end = le32(d + 32);
    static_assert(sizeof(float) == 4, "f32");
    float* f[14] = {&r.tune, &r.volume, &r.amplitude, &r.pan, &r.width, &r.position, &r.amp_veltrack, &r.lorand, &r.hirand,
                    &r.attack, &r.hold, &r.decay, &r.sustain, &r.release};
    for (int k = 0; k < 14; ++k) {
      uint32_t v = le32(d + 36 + 4 * k);
      memcpy(f[k], &v, 4);
    }
    return r;
  }

  // ---- notes
  int pick() const {
    for (int k = 0; k < kNotes; ++k)
      if (note[k].free()) return k;
    int b = -1;
    for (int pass = 0; pass < 2 && b < 0; ++pass)   // the oldest released one, else the oldest
      for (int k = 0; k < kNotes; ++k)
        if ((pass || !note[k].held) && (b < 0 || (int32_t)(note[k].order - note[b].order) < 0)) b = k;
    return b;
  }
  // a slot's frames for this chunk, whole or a sample's start: frames are the file's
  static bool slot_data(int slot, uint32_t frames, rows::Pcm* o, uint32_t* head_n) {
    struct exb_pool_info i;
    const int16_t* d = exb_pool_head(slot, &i);
    if (!d || i.frames != frames) return false;
    *o = rows::Pcm{d, i.frames, i.rate, i.channels == 2 ? 2 : 1}, *head_n = i.head_frames;
    return true;
  }
  void start_region(const Instrument& in, const Region& r, int key, int vel, bool rtrig) {
    if (r.sample >= in.nsamples) return;
    const Sample& m = in.sample[r.sample];
    rows::Pcm q;
    uint32_t head_n;
    if (!m.frames || !slot_data(m.slot, m.frames, &q, &head_n)) return;   // missing: the region is silent
    Start x;
    memset((void*)&x, 0, sizeof x);
    x.slot = m.slot, x.frames = m.frames, x.head_n = head_n;
    uint32_t e = r.end == kUnset || r.end + 1 > m.frames ? m.frames : r.end + 1;
    uint32_t off = r.offset < e ? r.offset : e - 1;
    float strt = p[10] < 0 ? 0 : p[10] > 127 ? 127 : p[10];
    x.pos = off + (double)(e - off) * (strt / 128.0);
    const bool whole = head_n >= m.frames;
    if (!whole && strt > 0 && x.pos > (double)head_n - 4) x.pos = off < head_n - 4 ? head_n - 4 : off;   // STRT inside the start
    // the pair: a stereo sample's balance, a mono one's equal-power pan (centre = unity); width and position
    float pn = r.pan / 100.0f;
    if (q.ch == 2) pn += r.position / 100.0f;
    pn = pn < -1 ? -1 : pn > 1 ? 1 : pn;
    if (q.ch == 2) {
      x.pl = pn > 0 ? 1.0f - pn : 1.0f, x.pr = pn < 0 ? 1.0f + pn : 1.0f;
    } else {
      float th = (pn + 1.0f) * 0.78539816f;
      x.pl = 1.41421356f * cosf(th), x.pr = 1.41421356f * sinf(th);
      if (r.pan == 0) x.pl = x.pr = 1.0f;
    }
    x.wd = r.width / 100.0f;
    x.end = e;
    uint32_t ls = r.loop_start != kUnset ? r.loop_start : m.has_loop ? m.loop_s : off;
    uint32_t le = r.loop_end != kUnset ? r.loop_end + 1 : m.has_loop ? m.loop_e + 1 : e;
    if (le > e) le = e;
    bool can_loop = le > ls + 1;
    int lz = svc::eng_zone(p[11], 3);   // AUTO OFF ON
    uint8_t mode = r.loop_mode;
    if (mode == kLoopAuto) mode = (m.has_loop || r.loop_start != kUnset || r.loop_end != kUnset) ? kLoopContinuous : kNoLoop;
    x.one_shot = mode == kOneShot;
    if (lz == 1) mode = kNoLoop;
    else if (lz == 2 && mode != kLoopSustain) mode = kLoopContinuous;
    x.mode = !can_loop ? 0 : mode == kLoopContinuous ? 1 : mode == kLoopSustain ? 2 : 0;
    if (!whole && le > head_n) x.mode = 0;   // its loop is not here: a streamed loop does not play
    x.loop_s = ls, x.loop_e = le;
    float semis = (key - r.keycenter) * r.pitch_keytrack / 100.0f + r.transpose + r.tune / 100.0f + (p[8] - 64) +
                  (p[9] - 64) / 64.0f;
    x.inc = q.rate / 48000.0f * exp2f(semis / 12.0f);
    float vt = r.amp_veltrack / 100.0f * (p[1] < 0 ? 0 : p[1] > 127 ? 1 : p[1] / 127.0f);
    if (vt < 0) vt = 0;
    float v = (vel < 1 ? 1 : vel) / 127.0f;
    float vg = 1 - vt + vt * v * v;
    x.gain = powf(10.0f, r.volume / 20.0f) * r.amplitude / 100.0f * vg * (p[2] < 0 ? 0 : p[2] / 100.0f) * (rtrig ? 1.0f : gain.now);
    float att = r.attack * tscale(p[4]), hold = r.hold, dec = r.decay * tscale(p[5]), rel = r.release * tscale(p[7]);
    float sus = r.sustain / 100.0f, sv = p[6];
    sus = sv <= 64 ? sus * sv / 64.0f : sus + (1 - sus) * (sv - 64) / 63.0f;
    x.att = (uint32_t)(att > 30 ? 30 * 48000 : att * 48000);
    x.hold = (uint32_t)(hold > 30 ? 30 * 48000 : hold * 48000);
    x.dcoef = dec <= 0 ? 0 : coef(dec);
    x.sus = sus < 0 ? 0 : sus > 1 ? 1 : sus;
    x.rcoef = coef(rel);
    post(x, key, !x.one_shot && !rtrig, rtrig);
  }
  void post(const Start& x, int key, bool held, bool rtrig) {
    Note& n = note[pick()];
    n.st = x, n.posted = true, n.kill = n.rel = false;
    n.held = held, n.rtrig = rtrig;
    n.key = (uint8_t)key;
    n.order = ++order_n;
  }
  float frand() {
    rnd = rnd * 1664525u + 1013904223u;
    return (rnd >> 8) / 16777216.0f;
  }
  void play_key(int key, int vel, uint8_t trig) {   // the regions of key / vel / trigger, layers up to kLayers
    Instrument& in = inst[cur];
    float r01 = frand();
    int started = 0;
    for (int i = 0; i < in.nregions && started < kLayers; ++i) {
      const Region& r = in.region[i];
      if (r.trigger != trig || key < r.lokey || key > r.hikey || vel < r.lovel || vel > r.hivel) continue;
      uint16_t c = ++in.seq[i];
      if (r.seq_length > 1 && (c - 1) % r.seq_length != (uint32_t)(r.seq_position - 1) % r.seq_length) continue;
      if (r01 < r.lorand || r01 >= r.hirand) continue;
      start_region(in, r, key, vel, trig == kTrigRelease);
      ++started;
    }
  }
  void release_voice(bool rtrig) {
    uint8_t keys[kNotes];
    int nk = 0;
    for (Note& n : note) {
      if (!n.held || n.free()) {
        n.held = false;
        continue;
      }
      n.held = false, n.rel = true;
      bool seen = false;
      for (int j = 0; j < nk; ++j) seen = seen || keys[j] == n.key;
      if (!seen) keys[nk++] = n.key;
    }
    if (!rtrig || cur < 0) return;
    for (int j = 0; j < nk; ++j) play_key(keys[j], key_vel[keys[j]], kTrigRelease);
  }
  void trig(int key, int vel, const chord::Chord& c) {
    inst[cur].used = ++use_n;
    release_voice(false);   // the earlier notes: their tails go on (no release regions for a retrig)
    uint8_t ks[chord::kMaxNotes];
    int nk = chord::expand(key, c, ks);
    for (int i = 0; i < nk; ++i) key_vel[ks[i]] = (uint8_t)vel, play_key(ks[i], vel, kTrigAttack);
  }
  void event(const svc::Ev& e) {
    switch (e.type) {
      case EXB_EV_PARAM:
        if (e.a < 16) (guest ? own : p)[e.a] = (float)e.b / 128.0f;
        break;
      case EXB_EV_TRIG:
        trig_seen = true;
        leave();
        pic.trig(e.a & 127);
        select();
        if (cur >= 0) trig(e.a & 127, (int)e.b, chord::of(p));
        else if (row) pend = ask = true, pend_note = (uint8_t)(e.a & 127), pend_vel = (uint8_t)e.b, pend_chord = chord::of(p), pend_frames = 0;
        break;
      case EXB_EV_RELEASE:
        if (guest) break;
        pend = false;
        release_voice(p[3] >= 64);
        break;
      case EXB_EV_RESET:   // silence: every note gone now
        pend = false;
        for (Note& n : note) n.held = false, n.kill = true;
        break;
      default: break;
    }
  }
  void settle() {
    if (!trig_seen) select();
    trig_seen = false;
  }
  void tell() {   // what the runtime has no room for waits for the next chunk
    if (wait && !--wait) ask = true;
    if (!ask) return;
    const uint8_t m[5] = {'M', 'W', (uint8_t)row, (uint8_t)(row >> 8), cur >= 0};
    if (exb_send(svc::control_of(), EXB_EV_MSG, 0, 0, m, 5, 0) == 0) ask = false, wait = svc::kAskAgain;
  }
  bool sounding() const {
    if (pend || ask || wait || pic.busy() || head.g != 1.0f) return true;
    for (const Note& n : note)
      if (!n.free()) return true;
    return false;
  }

  // ---- the streams
  static uint32_t ring_frames(uint32_t ring, int ch) { return ring / (ch == 2 ? 2 : 1); }
  void stream_start(Note& n) {   // the note's start is taken: what its ring holds is the old one's
    Stream& x = n.s;
    if (x.fetch >= 0) x.drop = true;
    const Start& r = n.r;
    const uint32_t end = r.mode == 1 ? r.loop_e : r.end;
    x.on = r.head_n < r.frames && end > r.head_n;
    x.w0 = x.wp = (uint32_t)r.pos > r.head_n + 2 ? (uint32_t)r.pos - 2 : r.head_n;
    x.end = end, x.fails = 0;
    if (r.slot == noise::kSlot) x.wp = end;   // (stress())
  }
  uint32_t reader(const Note& n) const {   // the lowest frame it may still need of the ring
    const int64_t at = (int64_t)n.pos - 2;
    return at > (int64_t)n.s.w0 ? (uint32_t)at : n.s.w0;
  }
  static float ahead_ms(const Note& n) {
    const float f = (float)((double)n.s.wp - n.pos);
    return f <= 0 ? 0 : f / (n.r.inc > 1e-4f ? n.r.inc : 1e-4f) / 48.0f;
  }
  // The read under way taken in; false: it still runs, or its memory is not the note's again yet
  static bool stream_took(Stream& x) {
    if (x.fetch < 0) return true;
    if (x.drop) {
      if (exb_pool_fetch_end(x.fetch) != 0) return false;
      x.fetch = -1, x.drop = false;
      return true;
    }
    const int got = exb_pool_fetched(x.fetch);
    if (!got) return false;
    x.fetch = -1;
    if (got > 0) {
      x.wp += (uint32_t)got, x.fails = 0;
      if ((uint32_t)got < x.asked) x.end = x.wp;   // the file ended early
    } else if (++x.fails >= kTries) {
      x.end = x.wp;
    }
    return true;
  }
  void streams() {   // once a chunk, before its notes
    if (stolen) --stolen;
    for (int k = 0; k < kNotes; ++k) {
      Note& n = note[k];
      Stream& x = n.s;
      if (x.fetch >= 0 && !n.on) x.drop = true;
      if (!n.on) x.on = false;
      if (!stream_took(x) || !x.on || x.wp >= x.end) continue;
      const float ms = ahead_ms(n);
      if (ms >= kAheadMs) continue;
      if (ms < kCriticalMs && !stolen) steal(k);
      rows::Pcm d;
      uint32_t head_n;
      if (!slot_data(n.r.slot, n.r.frames, &d, &head_n)) continue;
      const uint32_t cap = ring_frames(ring_n, d.ch), at = x.wp & (cap - 1), rd = reader(n);
      uint32_t fr = rd + cap - kMargin > x.wp ? rd + cap - kMargin - x.wp : 0;
      if (fr > kChunk / d.ch) fr = kChunk / d.ch;
      if (fr > cap - at) fr = cap - at;
      if (fr > x.end - x.wp) fr = x.end - x.wp;
      if (!fr) continue;
      x.fetch = (int16_t)exb_pool_fetch(n.r.slot, x.wp, fr, rings + (size_t)k * ring_n + (size_t)at * d.ch, (uint32_t)(ms * 48.0f));
      x.asked = fr;
    }
  }
  void steal(int but) {   // the oldest released note that streams ends (upstream steal_stream)
    int b = -1;
    for (int k = 0; k < kNotes; ++k) {
      const Note& n = note[k];
      if (k == but || !n.on || n.held || !n.s.on || n.s.wp >= n.s.end) continue;
      if (b < 0 || (int32_t)(n.order - note[b].order) < 0) b = k;
    }
    if (b >= 0) note[b].on = note[b].s.on = false, stolen = (int)(kCriticalMs * 48 / kN);
  }

  // ---- the players
  template <int CH, bool STREAM = false>   // 1 mono, 2 stereo summed, 3 stereo as a pair
  bool play(Note& n, const rows::Pcm& d, float* out, float* outr) {
    const Start& r = n.r;
    const int16_t* pcm = d.data;
    constexpr int ch = CH == 1 ? 1 : 2;
    constexpr bool two = CH == 3;
    const float wa = 0.5f * (1.0f + r.wd), wb = 0.5f * (1.0f - r.wd);   // the width: L' = a l + b r, R' = b l + a r
    const int64_t end = r.end;
    const int64_t len = (int64_t)r.loop_e - r.loop_s;
    const uint32_t cap = STREAM ? ring_frames(ring_n, ch) : 0;
    const int16_t* ring = STREAM ? rings + (size_t)(&n - note) * ring_n : nullptr;
    const uint32_t lo = !STREAM ? 0 : n.s.wp > n.s.w0 + cap ? n.s.wp - cap : n.s.w0;
    for (int s = 0; s < kN; ++s) {
      bool miss = false;
      bool looping = r.mode == 1 || (r.mode == 2 && !n.r_rel);
      int64_t i = (int64_t)n.pos;
      float t = (float)(n.pos - (double)i);
      float x[4], xr[4] = {0, 0, 0, 0};
      for (int j = 0; j < 4; ++j) {
        int64_t f = i - 1 + j;
        if (looping && f >= r.loop_e) f -= len;
        f = f < 0 ? 0 : f >= end ? end - 1 : f;
        const int16_t* q = pcm + (size_t)f * ch;
        if (STREAM && f >= r.head_n) {
          if (f >= lo && f < n.s.wp) {
            q = ring + (size_t)(f & (cap - 1)) * ch;
          } else {
            x[j] = 0, miss = true;
            continue;
          }
        }
        if (two) x[j] = q[0], xr[j] = q[1];
        else if (ch == 2) x[j] = (float)(((int32_t)q[0] + (int32_t)q[1]) >> 1);
        else x[j] = q[0];
      }
      if (STREAM) {
        if (miss && !n.sounded) return true;   // its start is not in yet: no time passes for it
        n.ug += miss ? -1.0f / 48.0f : 1.0f / 48.0f;   // 1 ms fades out and in
        n.ug = n.ug < 0 ? 0 : n.ug > 1 ? 1 : n.ug;
      }
      switch (n.stage) {   // the envelope
        case 0:
          if (n.n >= r.att) { n.stage = 1, n.n = 0, n.lvl = 1; }
          else { n.lvl = (float)(n.n + 1) / (float)r.att; ++n.n; }
          break;
        case 1:
          if (n.n >= r.hold) n.stage = r.dcoef > 0 ? 2 : 3, n.lvl = r.dcoef > 0 ? 1 : r.sus;
          else ++n.n;
          break;
        case 2:
          n.lvl = r.sus + (n.lvl - r.sus) * r.dcoef;
          if (n.lvl - r.sus < 1e-4f) n.stage = 3, n.lvl = r.sus;
          break;
        case 3: n.lvl = r.sus; break;
        default:
          n.lvl *= r.rcoef;
          if (n.lvl < 1e-4f) return false;
          break;
      }
      n.sounded = true;
      float y = miss ? 0.0f : herm(x[0], x[1], x[2], x[3], t);
      if (outr) {
        float g = (1.0f / 32768.0f) * n.lvl * r.gain * n.ug;
        float yr = two ? miss ? 0.0f : herm(xr[0], xr[1], xr[2], xr[3], t) : y;
        float a = two ? wa * y + wb * yr : y, b = two ? wb * y + wa * yr : y;
        out[s] += a * g * r.pl;
        outr[s] += b * g * r.pr;
      } else {
        out[s] += y * (1.0f / 32768.0f) * n.lvl * r.gain * n.ug;
      }
      n.pos += r.inc;
      if (looping && n.pos >= r.loop_e) n.pos -= (double)len;
      else if (n.pos >= (double)end) return false;
    }
    return true;
  }
  void players(float* dst, float* dstr) {
    float acc[kN] = {0}, accr[kN] = {0};
    float wk[kNotes];   // the notes' weights (their envelopes), one a key
    uint8_t kk[kNotes];
    int nw = 0;
    rows::Pcm d = {nullptr, 0, 0, 1};
    uint32_t head_n;
    uint16_t had = rows::kNoSlot;
    for (Note& n : note) {
      if (n.posted) {
        n.posted = false;
        n.r = n.st, n.on = true, n.r_rel = n.sounded = false;
        n.pos = n.r.pos, n.stage = 0, n.n = 0, n.lvl = 0, n.ug = 1;
        stream_start(n);
      }
      if (n.kill) n.on = n.kill = false;
      if (!n.on) continue;
      // released: once it has sounded, so a trig released at once still plays a chunk
      if (n.rel && !n.r_rel && !n.r.one_shot && n.sounded) n.r_rel = true, n.stage = 4;
      const Start& r = n.r;
      if (!d.data || had != r.slot || d.frames != r.frames) {   // (a chord's notes often share a sample)
        had = r.slot;
        if (r.slot == noise::kSlot) d = noise::pcm(sh);
        else if (!slot_data(r.slot, r.frames, &d, &head_n)) d.data = nullptr;
      }
      if (d.data && n.s.on)
        n.on = d.ch != 2 ? play<1, true>(n, d, acc, dstr ? accr : nullptr)
                         : dstr ? play<3, true>(n, d, acc, accr) : play<2, true>(n, d, acc, nullptr);
      else n.on = d.data && (d.ch != 2 ? play<1>(n, d, acc, dstr ? accr : nullptr)
                        : dstr ? play<3>(n, d, acc, accr) : play<2>(n, d, acc, nullptr));
      if (n.on) {   // its weight: the envelope now, the loudest note of its key
        int j = 0;
        while (j < nw && kk[j] != n.key) ++j;
        if (j == nw) kk[nw] = n.key, wk[nw++] = 0;
        if (n.lvl > wk[j]) wk[j] = n.lvl;
      }
    }
    float e = 0, g0, dg;
    for (int j = 0; j < nw; ++j) e += wk[j];
    head.step(e, kN, &g0, &dg);
    weight = e;
    if (!nw) return;
    for (int s = 0; s < kN; ++s) dst[s] += acc[s] * (g0 + dg * (float)(s + 1));
    if (dstr)
      for (int s = 0; s < kN; ++s) dstr[s] += accr[s] * (g0 + dg * (float)(s + 1));
  }
  bool render(int16_t* l, int16_t* r, bool st) {
    if (pend) {
      if (cur >= 0) pend = false, trig(pend_note, pend_vel, pend_chord);
      else if ((pend_frames += kN) > kLate && !guest) pend = false;
    }
    tell();
    if (pic.a.till) {
      int k = 0;
      uint8_t keys[16] = {};
      for (const Note& n : note) {
        if (n.free()) continue;
        ++k;
        if (!n.rtrig) keys[n.key >> 3 & 15] |= (uint8_t)(1u << (n.key & 7));
      }
      pic.step(k, keys);
    }
    streams();
    float a[kN] = {0}, b[kN] = {0};
    players(a, st ? b : nullptr);
    if (st) svc::soft_rows2(a, b, l, r, kN);
    else svc::soft_rows(a, l, r, kN);
    return sounding();
  }
};

using Inst = svc::Runner<Multi>;
constexpr uint32_t bytes_for(int slots, uint32_t ring) {
  return sizeof(Inst) + (uint32_t)slots * sizeof(Instrument) + kNotes * ring * 2 + 64;
}
constexpr uint32_t kLeastBytes = bytes_for(kLeast, kLeastRing), kWantedBytes = bytes_for(kWanted, kRing);

void* make(const exb_make* m) {
  if (m->rate != 48000 || !m->shared || m->mem_bytes < kLeastBytes) return nullptr;
  const bool all = m->mem_bytes >= kWantedBytes;
  const int slots = all ? kWanted : kLeast;
  const uint32_t ring = all ? kRing : kLeastRing;
  void* mem = exb_alloc(sizeof(Inst));
  Instrument* in = (Instrument*)exb_alloc((size_t)slots * sizeof(Instrument));   // (zeroed: every place free)
  int16_t* rings = (int16_t*)exb_alloc((size_t)kNotes * ring * 2);
  if (!mem || !in || !rings) return nullptr;
  Inst* x = new (mem) Inst();
  x->ctx.seed();
  x->m.init(m->shared, in, slots, rings, ring);
  return x;
}
int process(void* inst, const exb_block* b) { return static_cast<Inst*>(inst)->process(b); }
// The worst state (Q32): sixteen held notes looping on stereo samples, each its own key, the pair rendered when OUT ST is on.
// No pool slot can be read here, so they read the shared part's noise, and all but its first frames in their rings, as notes
// that stream do.
void stress(void* inst) {
  Multi& v = static_cast<Inst*>(inst)->m;
  for (int k = 0; k < kNotes; ++k) {
    Start x;
    memset((void*)&x, 0, sizeof x);
    x.slot = noise::kSlot, x.frames = x.end = noise::kFrames, x.head_n = 4;
    x.pl = x.pr = x.wd = 1, x.pos = k * 500, x.inc = 0.9f + 0.05f * k, x.gain = 0.3f;
    x.loop_s = 100 * k, x.loop_e = noise::kFrames - 100, x.mode = 1;
    x.sus = 0.5f, x.dcoef = 1.0f - 1e-7f, x.rcoef = 0.99f;
    v.post(x, 40 + k, true, false);
  }
}

const exb_render kRender = {EXB_IF, noise::init, make, process, stress, nullptr};

}  // namespace

EXB_DESC = {.name = "MULTISAMPLE", .version = 1, .kind = EXB_KIND_RENDER, .out_count = 2, .queue = 64,
            .inst_bytes = kLeastBytes + 64, .shared_bytes = noise::kSharedBytes, .inst_want = kWantedBytes + 64};
EXB_PORTS = {{"OUT L", 0}, {"OUT R", EXB_PORT_PAIR}};
#define P(n, d) {.name = n, .def = (uint16_t)((d) * 128), .mod = EXB_MOD_CONT, .lo = 0, .hi = 16383}
#define S(n, d, k) {.name = n, .def = (uint16_t)((d) * 128), .mod = EXB_MOD_STEP, .steps = k, .lo = 0, .hi = 16383}
EXB_PARAMS = {{.name = "INST", .def = 0, .mod = EXB_MOD_OFF, .lo = 0, .hi = 16383}, P("VEL", 127), P("LEV", 100),
              S("RTRG", 0, 2), P("ATK", 64), P("DEC", 64), P("SUS", 64), P("REL", 64), P("TUN", 64), P("FIN", 64), P("STRT", 0),
              S("LOOP", 0, 3), S("CHD", 0, 16), S("INV", 0, 4), S("SPR", 0, 3), S("VOI", 0, 7),
              {.name = "OUT ST", .def = 0, .mod = EXB_MOD_OFF, .steps = 2, .lo = 0, .hi = 16383},
              {.name = "NOTE GAIN", .def = 16383, .mod = EXB_MOD_OFF, .lo = 0, .hi = 16383}};
EXB_ENTRY { return &kRender; }
