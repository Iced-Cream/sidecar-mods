// SPDX-License-Identifier: GPL-3.0-or-later
// services/granular/granular_svc.cpp - GRANULAR as a render service (port plan WP1.1): clouds of short windowed grains
// read from a live input, a built-in or a sample. Replaces, for one voice, sidecar-firmware ace19d7
// core/granular/granular.cpp (set_knobs, select, the notes, fill_ring, render_impl, gen_builtin) and voices.cpp's
// GRANULAR branch; granular.h has what every parameter does, and it holds here.
//
// Sources. SRC is a row of Sidecar's SAMPLES pool. What the row is, the voice knows by message ('G' 'K' below); until it
// is told otherwise H001..H012 are upstream's template: the ten live sources, PAD, BELLS. Every other row is a file,
// read from expander-core's box pool as DSP SAMPLE does (common/row_slots.h; a trig waits up to 250 ms for it,
// kLateMs). A file plays its first 2^22 frames, as upstream's pool RAM held it.
//
// Live sources. The twelve input ports are the Rytm's channels: AUDIO IN L/R, then the rest in the order of its stream,
// MAIN L/R, BD SD RS BT LT MT CH CY. AUDIO IN is on LIVE IN's two ports, because the mod routes channels into a track's
// voice group, where a port's number is the same for every machine the track has loaded. The voice records its source
// into its own ring while it has a live row (so it renders then, note or none), in upstream's 16 bits. The ring is
// wanted memory: without it live rows are silent and the rest plays.
//
// ANIM runs on CLOCK (exb_clock) while the box plays, and on at the last tempo when it does not, as upstream's LFO clock.
//
// The grain cap is upstream's default, 64 a voice; its console line gr=grains:N and its 24-notes total over all voices
// are not here: an instance's cost is its own.
//
// Parameters P1..P16: SRC POS SPRY SIZE DENS PRND REV WIN ATK REL HOLD ANIM CHD INV SPR VOI; OUT ST (16); WID (17), the
// OUT page's width of a PRE / POST pair (upstream out::control.wid: 64 is SPRY's own spread).
//
// Messages: LIBRARY's (library/library_svc.cpp), and to a voice:
//   'G' 'K' u14 row, u8 kind     what the row is: 0 a file, 1..10 live source 1..10, 11 PAD, 12 BELLS, 13 nothing
#include <new>
#include <math.h>
#include <string.h>

#include "svc.h"
#include "look.h"
#include "chord.h"
#include "row_slots.h"

namespace {

using svc::clamp01;
constexpr int kN = svc::kBlock;
constexpr int kWidParam = 17;
constexpr int kIns = 12;                    // the box's channels
constexpr int kLive = 10;                   // live sources
constexpr int kNotes = 6;                   // notes a voice
constexpr int kGrains = 64;                 // grains a voice (upstream's kDefaultCap)
constexpr uint32_t kRing = 1u << 18;        // the live ring (5.46 s)
constexpr uint32_t kFrames = 1u << 22;      // a file's frames at most
constexpr uint32_t kBuiltinFrames = 4 * 48000;
constexpr uint32_t kLate = 12000;           // 250 ms
constexpr int kHoldFreeze = 120;            // P11 HOLD at or above: FREEZE
constexpr int kWin = 512, kWins = 4;
// every grain fades in and out over 2 ms on top of its window; one cut off fades over 3 ms; the ring's seams over kSeam
constexpr float kEdge = 96.0f, kOrphan = 144.0f, kEnvSmooth = 0.03f;
constexpr uint32_t kSeam = 96;
enum : uint8_t { kFile, kLive0, kPad = kLive0 + kLive, kBells, kEmpty, kNothing, kStress };   // kNothing: no source yet

// ---- the shared part: PAD, BELLS and the windows, the same for every instance
struct Shared {
  int16_t pad[kBuiltinFrames], bells[kBuiltinFrames];
  float win[kWins][kWin + 1];
};
// upstream gen_builtin: d is kBuiltinFrames floats, out may start where d does
void gen_builtin(int b, int16_t* out, float* d) {
  const float f0 = 261.6256f, sr = 48000.0f, tw = 6.2831853f;
  for (uint32_t i = 0; i < kBuiltinFrames; ++i) d[i] = 0;
  if (b == 0) {   // PAD: two detuned band-limited saws, their brightness swelling and falling over the 4 s
    constexpr int kH = 24;
    float xr[2][kH], xi[2][kH], cr[2][kH], ci[2][kH];
    for (int c = 0; c < 2; ++c)
      for (int h = 0; h < kH; ++h) {
        float w = tw * f0 * (c ? 1.004f : 0.996f) * (h + 1) / sr;
        xr[c][h] = 1, xi[c][h] = 0, cr[c][h] = cosf(w), ci[c][h] = sinf(w);
      }
    for (uint32_t i0 = 0; i0 < kBuiltinFrames; i0 += 64) {
      float bright = 0.5f - 0.5f * cosf(tw * (float)i0 / sr / 4.0f);
      float a[kH];
      for (int h = 0; h < kH; ++h) a[h] = expf(-(float)h / (2.0f + 10.0f * bright)) / (h + 1);
      for (int c = 0; c < 2; ++c)
        for (int h = 0; h < kH; ++h) {
          float r = xr[c][h], q = xi[c][h];
          for (uint32_t i = i0; i < i0 + 64 && i < kBuiltinFrames; ++i) {
            d[i] += a[h] * q;
            float nr = r * cr[c][h] - q * ci[c][h];
            q = r * ci[c][h] + q * cr[c][h], r = nr;
          }
          float m = 1.0f / sqrtf(r * r + q * q);
          xr[c][h] = r * m, xi[c][h] = q * m;
        }
    }
  } else {   // BELLS: eight strikes of a bell's inharmonic partials
    const float kRatio[5] = {1.0f, 2.756f, 5.404f, 8.933f, 13.34f}, kAmp[5] = {1.0f, 0.6f, 0.4f, 0.25f, 0.15f};
    for (uint32_t i = 0; i < kBuiltinFrames; ++i) {
      float t = (float)i / sr, ts = fmodf(t, 0.5f);
      for (int k = 0; k < 5; ++k) d[i] += kAmp[k] * expf(-ts * (1.5f + 2.0f * k)) * sinf(tw * f0 * kRatio[k] * t);
    }
  }
  float pk = 0;   // to 0.9 of full scale
  for (uint32_t i = 0; i < kBuiltinFrames; ++i) pk = fabsf(d[i]) > pk ? fabsf(d[i]) : pk;
  float g = pk > 0 ? 0.9f * 32767.0f / pk : 0.0f;
  char* o = (char*)out;   // (in place: a sample's two bytes never pass its float's four)
  for (uint32_t i = 0; i < kBuiltinFrames; ++i) {
    float x;
    memcpy(&x, (char*)d + 4 * (size_t)i, 4);
    int16_t y = (int16_t)(x * g);
    memcpy(o + 2 * (size_t)i, &y, 2);
  }
}
// the floats of the second built-in end past the windows: what init() needs of the shared part
constexpr uint32_t kSharedBytes = sizeof(int16_t) * kBuiltinFrames + sizeof(float) * kBuiltinFrames + 64;
static_assert(kSharedBytes > sizeof(Shared), "the floats cover the tables");
const void* init(void*) {
  Shared* s = (Shared*)exb_alloc(kSharedBytes - 32);
  if (!s) return nullptr;
  gen_builtin(0, s->pad, (float*)(void*)s->pad);
  gen_builtin(1, s->bells, (float*)(void*)s->bells);
  for (int w = 0; w < kWins; ++w)
    for (int i = 0; i <= kWin; ++i) {
      float x = (float)i / kWin, y;
      if (w == 0) y = 0.5f - 0.5f * cosf(6.2831853f * x);                          // HANN
      else if (w == 1) y = 1.0f - fabsf(2 * x - 1);                                // TRI
      else if (w == 2) y = x < 0.25f ? 0.5f - 0.5f * cosf(6.2831853f * 2 * x)      // TUKEY: flat half
                         : x > 0.75f ? 0.5f - 0.5f * cosf(6.2831853f * 2 * (1 - x)) : 1.0f;
      else y = x < 0.05f ? 0.5f - 0.5f * cosf(3.14159265f * x / 0.05f)             // PERC: a raised cosine, a fall
                         : expf(-5.0f * (x - 0.05f) / 0.95f);
      s->win[w][i] = i == kWin ? 0 : y;
    }
  return s;
}

inline float tsec(float v) {
  v = v < 0 ? 0 : v > 127 ? 127 : v;
  return 0.001f * powf(10.0f, v / 127.0f * 4.0f);
}
inline float soft(float x) {
  x = x < -3 ? -3 : x > 3 ? 3 : x;
  float x2 = x * x;
  return x * (27 + x2) / (27 + 9 * x2);
}
inline uint32_t lcg(uint32_t& s) { return s = s * 1664525u + 1013904223u; }
inline float u01(uint32_t& s) { return (float)(lcg(s) >> 8) * (1.0f / 16777216.0f); }
inline int16_t mono_at(const int16_t* p, uint32_t k) { return (int16_t)(((int32_t)p[2 * k] + (int32_t)p[2 * k + 1]) / 2); }
inline int32_t s32(float x) {   // full scale, as the box's stream has it
  float y = x * 2147483648.0f;
  return y >= 2147483648.0f ? 2147483647 : y <= -2147483648.0f ? -2147483647 - 1 : (int32_t)y;
}

struct Knobs {
  int src;                          // the row
  float pos, spray_s, spr, size_s, dens, prnd, rev, atk, rel, fb;
  float scan;                       // a file: the playhead's speed (1 = 1x)
  float anim, anim_beats;
  int win;
  bool freeze;
};
struct Source {
  uint8_t kind;
  uint16_t slot;                    // kFile: the pool slot and its frames
  uint32_t frames;
  bool operator==(const Source& o) const { return kind == o.kind && slot == o.slot && frames == o.frames; }
  bool live() const { return kind >= kLive0 && kind < kLive0 + kLive; }
};
struct Note {
  bool posted, kill, rel;           // since the last chunk: a start, a kill, a release
  bool held;
  uint32_t order;
  float st_key, st_gain;            // the posted start
  uint32_t st_seed;
  bool on, r_rel;
  float key, gain;
  float env, envs;                  // the envelope, and as played (smoothed)
  uint8_t stage;                    // 0 attack 1 held 2 release
  double scan;                      // a file: the playhead's offset from POS (source frames)
  float next;                       // samples to the next grain
  uint32_t rnd;
  bool free() const { return !on && !posted; }
};
struct Grain {
  double pos;                       // source frame (live: absolute ring frame)
  float inc, wph, winc, gain;
  float ek;                         // the edge fades' slope
  float oenv, ofade, odec;          // cut off (odec > 0): its note's envelope then, fading 1 -> 0
  uint8_t note, win;
  uint16_t s0;                      // the chunk's sample it starts at
  bool on, old;                     // old: reads the voice's previous source
  float pl, pr;
};
struct Data {                       // what a source's grains read this chunk
  const int16_t* pcm;
  uint32_t len;
  float rate;
  int ch;
};

struct Gran {
  static constexpr int kGainParam = 18;
  svc::Gain gain;
  bool pooled() const { return true; }
  float weight = 0;                 // of its notes (svc::together): their envelopes
  const Shared* sh;
  float* ring;                      // kRing floats, null without the wanted memory
  float p[16];
  Knobs k;
  float wid;
  bool trig_seen, seen;             // seen: a report came
  rows::RowSlots rs;
  uint8_t kind[rows::kRows + 1];
  Source sel, last, old;            // the source, the last chunk's, the one before a switch
  Note note[kNotes];
  Grain g[kGrains];
  int ngrains;
  uint32_t order_n, rnd, pan_rnd;
  bool pend;                        // a trig waits for its sample
  uint8_t pend_note, pend_vel;
  chord::Chord pend_chord;          // the trig's: CHD may have changed by the time its sample is there
  uint32_t pend_frames;
  uint32_t ring_w;
  int ring_src;
  uint32_t seam_in;
  bool was_frozen;
  float fbb[kN];                    // the last chunk (feedback)
  double ticks;                     // ANIM's place, 24 a quarter
  uint64_t ticks_at;                // the frame it was at
  bool ticks_any;
  chord::Head head;
  struct {                          // LIBRARY's picture of it (look.h): the head, and what is on its way
    look::Asked a;
    float head, back;               // upstream's g_head, g_back
    float a_pos;                    // ANIM's now
    uint8_t st, tag, at, n;         // st: 0 nothing, 1 the outline, 2 the touchscreen's, 3 the grains and the end
    bool redo, redo_wide;           // the outline, the touchscreen's: once more
    bool wide;                      // the touchscreen's is due after the other
    Source of, page_of, wide_of;    // the picture's source; those whose outlines LIBRARY has
    uint32_t w, filled;             // the live ring as the outline is read
    uint32_t sum;                   // of the last picture
    struct { uint16_t at; uint8_t amp, rev; } g[kGrains];
  } pic;
  bool stressing;                   // stress(): outside process(), no clock and no pool

  void init(const Shared* s, float* r) {
    memset((void*)this, 0, sizeof *this);
    gain = {};
    sh = s, ring = r;
    rs.init();
    for (int i = 0; i < kLive + 2; ++i) kind[7 * 127 + 1 + i] = (uint8_t)(kLive0 + i);
    p[0] = 11 + (7 << 4) / 128.0f, p[3] = 64, p[4] = 64;
    wid = 64;
    sel = last = old = pic.of = pic.page_of = pic.wide_of = Source{kNothing, 0, 0};
    rnd = 0x2545f491u, pan_rnd = 0x9e3779b9u;
    ring_src = -1;
    head.g = 1.0f;
    set_knobs();
  }
  void set_knobs() {
    k.src = rows::row_of(p[0]);
    k.pos = clamp01(p[1] / 127.0f);
    float s = clamp01(p[2] / 127.0f);
    k.spray_s = 2.0f * s * s;
    k.spr = s;
    k.size_s = 0.005f * powf(200.0f, clamp01(p[3] / 127.0f));
    k.dens = powf(200.0f, clamp01(p[4] / 127.0f));
    k.prnd = 12.0f * clamp01(p[5] / 127.0f);
    k.rev = clamp01(p[6] / 127.0f);
    k.win = svc::eng_zone(p[7], kWins);
    k.atk = tsec(p[8]);
    k.rel = tsec(p[9]);
    k.freeze = p[10] >= kHoldFreeze;
    float hold = k.freeze ? 1.0f : clamp01(p[10] / (float)(kHoldFreeze - 1));
    k.fb = k.freeze ? 0.0f : 0.95f * hold;
    k.scan = k.freeze ? 0.0f : 1.0f - hold;
    k.anim = clamp01(p[11] / 127.0f);
    int z = p[11] < 1 ? -1 : (int)p[11] / 16;
    k.anim_beats = z < 0 ? 0.0f : 32.0f / (float)(1 << (z > 7 ? 7 : z));
  }
  bool silent(int row) const { return row < 1 || kind[row] == kEmpty; }
  // the source the row plays now, false when it is not here (a file not in the pool, no row)
  bool resident(int row, Source* s) {
    if (silent(row)) return false;
    if (kind[row] != kFile) {
      *s = Source{kind[row], 0, 0};
      return true;
    }
    rows::Pcm q;
    if (!rs.pcm(row, &q)) return false;
    *s = Source{kFile, rs.slot_of[row], q.frames};
    return true;
  }
  bool select() {   // the row's source, when it is here; else the voice keeps the one it has
    rs.select(k.src);
    Source s;
    if (!resident(k.src, &s)) return false;
    sel = s;
    rs.held = s.kind == kFile ? s.slot : rows::kNoSlot;
    return true;
  }
  // ---- notes
  void start_note(int key, int vel) {
    int b = -1;
    for (int i = 0; i < kNotes && b < 0; ++i)
      if (note[i].free()) b = i;
    for (int i = 0; i < kNotes && b < 0; ++i) {   // the oldest released one, else the oldest
      if (note[i].held) continue;
      b = i;
      for (int j = i + 1; j < kNotes; ++j)
        if (!note[j].held && (int32_t)(note[j].order - note[b].order) < 0) b = j;
    }
    if (b < 0) {
      b = 0;
      for (int j = 1; j < kNotes; ++j)
        if ((int32_t)(note[j].order - note[b].order) < 0) b = j;
    }
    Note& n = note[b];
    float vv = (vel < 1 ? 1 : vel) / 127.0f;
    n.st_key = (float)key, n.st_gain = gain.now * (0.25f + 0.75f * vv * vv), n.st_seed = lcg(rnd);
    n.posted = true, n.kill = n.rel = false;
    n.held = true;
    n.order = ++order_n;
  }
  void release_all() {
    for (Note& n : note) {
      if (n.held && !n.free()) n.rel = true;
      n.held = false;
    }
  }
  void trig(int key, int vel, const chord::Chord& c) {
    release_all();
    if (silent(k.src)) return;
    uint8_t ks[chord::kMaxNotes];
    int nk = chord::expand(key, c, ks);
    for (int i = 0; i < nk; ++i) start_note(ks[i], vel);
  }
  void event(const svc::Ev& e) {
    switch (e.type) {
      case EXB_EV_PARAM:
        if (e.a < 16) p[e.a] = (float)e.b / 128.0f;
        else if (e.a == kWidParam) wid = (float)(int)(e.b / 128);
        break;
      case EXB_EV_TRIG:
        trig_seen = seen = rs.ask = true;   // (LIBRARY: used now)
        set_knobs();
        if (!select() && !silent(k.src)) pend = true, pend_note = (uint8_t)e.a, pend_vel = (uint8_t)e.b, pend_chord = chord::of(p), pend_frames = 0;
        else trig(e.a, (int)e.b, chord::of(p));
        break;
      case EXB_EV_RELEASE:
        pend = false;
        release_all();
        break;
      case EXB_EV_RESET:   // every note gone, its grains fading (silence)
        pend = false;
        for (Note& n : note) n.held = false, n.kill = true;
        rs.held = rows::kNoSlot;
        break;
      default: break;
    }
  }
  void settle() {
    if (!trig_seen) seen = true, set_knobs(), select();
    trig_seen = false, pic.a.stale = true;
  }
  void msg(int, const uint8_t* d, int n) {
    if (pic.a.msg(d, n)) {
      const bool all = d[2] & look::kAll, touch = d[2] & look::kTouch;
      pic.redo |= all && !touch, pic.redo_wide |= all && touch;
      return;
    }
    if (n >= 5 && d[0] == 'G' && d[1] == 'K') {
      const uint32_t row = rows::get14(d + 2);
      if (row >= 1 && row <= (uint32_t)rows::kRows && d[4] <= kEmpty) kind[row] = d[4];
      return;
    }
    const int row = rs.msg(d, n);
    pic.a.stale = pic.a.stale || row;
    if (row && rs.slot_of[row] != rows::kNoSlot) kind[row] = kFile;   // (LIBRARY has a file there)
  }
  bool idle() const {
    if (ngrains || pend) return false;
    for (const Note& n : note)
      if (!n.free()) return false;
    return true;
  }
  bool sounding() const {
    if (ngrains || pend || rs.to_tell() || head.g != 1.0f || (sel.live() && ring) || pic.a.busy() || pic.st) return true;
    for (const Note& n : note)
      if (!n.free()) return true;
    return false;
  }

  // ---- the live ring
  void seam() {   // the frames before it fade out over kSeam, the new ones fade in
    uint32_t n = ring_w < kSeam ? ring_w : kSeam;
    for (uint32_t j = 0; j < n; ++j) {
      float u = (float)(j + 1) / (float)(kSeam + 1);
      ring[(ring_w - 1 - j) & (kRing - 1)] *= u * u * (3.0f - 2.0f * u);
    }
    seam_in = kSeam;
  }
  void fill_ring(int src, const float (*in)[kN]) {
    if (ring_src != src) {   // a new source: this chunk's input is not taken
      ring_src = src;
      seam();
      return;
    }
    if (k.freeze) {
      was_frozen = true;
      return;
    }
    if (was_frozen) was_frozen = false, seam();
    for (int j = 0; j < kN; ++j) {
      int16_t c = src < 2 ? (int16_t)(((s32(in[2 * src][j]) >> 1) + (s32(in[2 * src + 1][j]) >> 1)) >> 16)
                          : (int16_t)(s32(in[src + 2][j]) >> 16);
      float x = c * (1.0f / 32768.0f);
      if (k.fb > 0) x = soft(x + k.fb * fbb[j]);
      if (seam_in) {
        float u = 1.0f - (float)seam_in / (float)(kSeam + 1);
        x *= u * u * (3.0f - 2.0f * u);
        --seam_in;
      }
      ring[ring_w++ & (kRing - 1)] = x;
    }
  }
  Data data_of(const Source& s) const {
    if (s.kind == kPad) return Data{sh->pad, kBuiltinFrames, 48000.0f, 1};
    if (s.kind == kBells) return Data{sh->bells, kBuiltinFrames, 48000.0f, 1};
    if (s.kind == kStress) return Data{sh->pad, kBuiltinFrames, 48000.0f, 2};   // both built-ins, read as a stereo file
    rows::Pcm q;
    if (s.kind != kFile || !rows::RowSlots::slot_pcm(s.slot, s.frames, &q)) return Data{nullptr, 0, 48000.0f, 1};
    return Data{q.data, q.frames < kFrames ? q.frames : kFrames, q.rate, q.ch};
  }

  // One grain's samples into acc from s0 on: interpolated, x its window, its edge fades, its gain and its note's envelope
  // (cut off: its own fade). accr (a pair): L into acc x pl, R into accr x pr, a mono source on both. False: it ended.
  template <bool LIVE, int CH = 1>
  bool play_grain(Grain& g, const Data& d, const float* eb, float* acc, float* accr) const {
    const float* wt = sh->win[g.win];
    const int16_t* data = d.pcm;
    const uint32_t len = d.len;
    double pos = g.pos;
    float wph = g.wph, ofade = g.ofade;
    const bool cut = g.odec > 0;
    int s = g.s0;
    g.s0 = 0;
    for (; s < kN && wph < 1.0f; ++s) {
      float a, b, t, ar = 0.0f, br = 0.0f;
      if (LIVE) {
        int64_t i = (int64_t)pos;
        t = (float)(pos - (double)i);
        a = ring[(uint32_t)i & (kRing - 1)], b = ring[(uint32_t)(i + 1) & (kRing - 1)];
        ar = a, br = b;
      } else {
        uint32_t i = (uint32_t)pos;
        t = (float)(pos - (double)i);
        uint32_t i1 = i + 1 >= len ? 0 : i + 1;
        if (CH == 2 && accr) {
          a = data[2 * i] * (1.0f / 32768.0f), b = data[2 * i1] * (1.0f / 32768.0f);
          ar = data[2 * i + 1] * (1.0f / 32768.0f), br = data[2 * i1 + 1] * (1.0f / 32768.0f);
        } else if (CH == 2) {
          a = mono_at(data, i) * (1.0f / 32768.0f), b = mono_at(data, i1) * (1.0f / 32768.0f);
        } else {
          a = data[i] * (1.0f / 32768.0f), b = data[i1] * (1.0f / 32768.0f);
          ar = a, br = b;
        }
      }
      float x = wph * kWin;
      int wi = (int)x;
      float wv = wt[wi] + (wt[wi + 1] - wt[wi]) * (x - (float)wi);
      float e = (wph < 1.0f - wph ? wph : 1.0f - wph) * g.ek;
      if (e < 1.0f) wv *= e * e * (3.0f - 2.0f * e);
      float m;
      if (cut) {
        m = g.oenv * ofade * ofade * (3.0f - 2.0f * ofade);
        ofade -= g.odec;
        if (ofade <= 0) {
          wph = 1.0f;
          break;
        }
      } else {
        m = eb[s];
      }
      if (accr) {
        float gm = wv * g.gain * m;
        acc[s] += (a + (b - a) * t) * gm * g.pl;
        accr[s] += (ar + (br - ar) * t) * gm * g.pr;
      } else {
        acc[s] += (a + (b - a) * t) * wv * g.gain * m;
      }
      pos += g.inc;
      if (!LIVE) {
        if (pos >= len) pos -= len;
        else if (pos < 0) pos += len;
      }
      wph += g.winc;
    }
    g.pos = pos, g.wph = wph, g.ofade = ofade;
    return wph < 1.0f;
  }
  bool play(Grain& g, bool live, const Data& d, const float* eb, float* acc, float* accr) const {
    if (live) return play_grain<true>(g, d, eb, acc, accr);
    if (!d.pcm) return false;
    return d.ch == 2 ? play_grain<false, 2>(g, d, eb, acc, accr) : play_grain<false, 1>(g, d, eb, acc, accr);
  }
  static void orphan(Grain& g, float env) {
    if (g.odec > 0) return;
    g.oenv = env, g.ofade = 1.0f, g.odec = 1.0f / kOrphan;
  }
  void orphan_note(int ni) {
    for (Grain& x : g)
      if (x.on && !x.old && x.note == ni) orphan(x, note[ni].envs);
  }
  // ANIM's place on the clock (upstream lfo::clock_now): the box's ticks while it plays, else on at the last tempo
  void clock() {
    const uint64_t now = svc::cur()->frame;
    const double gone = ticks_any ? (double)(now - ticks_at) : (double)kN;
    ticks_any = true, ticks_at = now;
    struct exb_clock c;
    c.state = EXB_STOP, c.tempo = 0;
    if (!stressing) exb_clock(&c);
    if (c.state == EXB_PLAY && c.tempo) {
      const double tf = 1200000.0 / (double)c.tempo;   // frames a tick
      const double t = (double)((int64_t)c.step * 6) + (double)(int64_t)(now - c.step_frame) / tf;
      const double w = floor(t);
      const float f = (float)(t - w);
      ticks = (float)fmod(fmod(w, 2304.0) + 2304.0, 2304.0) + (f > 0.999f ? 0.999f : f);
    } else {
      const float tus = c.tempo && c.tempo != 1200 ? 2.5e7f / (float)c.tempo : 20833.3f;
      ticks = fmod(ticks + gone * (1e6 / 48000.0) / tus, 2304.0);
    }
  }

  bool render(int16_t* l, int16_t* r, bool st, const float (*in)[kN]) {
    if (seen && !stressing) {
      const bool here = select();
      if (pend) {
        if (here) pend = false, trig(pend_note, pend_vel, pend_chord);
        else if ((pend_frames += kN) > kLate) pend = false;
      }
    }
    if (!stressing) rs.tell();
    if (pic.a.till) picture();
    float out[kN] = {0}, outr[kN] = {0};
    cloud(out, st ? outr : nullptr, in);
    if (st) svc::soft_rows2(out, outr, l, r, kN);
    else svc::soft_rows(out, l, r, kN);
    return sounding();
  }
  // Upstream's viz() and viz_wave(), a message a chunk
  void picture() {
    if (pic.a.on() && idle()) select();                    // its row's file may have come meanwhile; the next note asks the same
    const bool live = sel.live() && ring;
    const Data d = live ? Data{nullptr, 0, 48000.0f, 1} : data_of(sel);
    if (pic.st && !(pic.of == sel)) pic.st = 0, pic.a.now = true;   // another source meanwhile
    if (!pic.st) {
      if (!pic.a.due()) return;
      begin_picture(live, d, pic.a.page() && (pic.redo || !(pic.page_of == sel)), pic.a.wide() && (pic.redo_wide || !(pic.wide_of == sel)));
      if (!pic.st) pic.a.told(83);
      return;
    }
    uint8_t m[32] = {'V', 0, pic.tag, pic.at};
    if (pic.st < 3) {
      const int cols = pic.st == 1 ? look::kGrCols : look::kGrTouch;
      m[1] = pic.st == 1 ? 'O' : 'W';
      int k = 0;
      for (; k < look::kGrPiece && pic.at + k < cols; ++k) {
        int16_t e[2];
        column(live, d, pic.at + k, cols, e);
        memcpy(m + 4 + 4 * k, e, 4);
      }
      if (!look::say(m, 4 + 4 * k)) return;
      pic.at = (uint8_t)(pic.at + k);
      if (pic.at < cols) return;
      (pic.st == 1 ? pic.page_of : pic.wide_of) = sel;
      pic.st = pic.st == 1 && pic.wide ? 2 : 3, pic.at = 0;
    } else if (pic.at < pic.n) {
      m[1] = 'G';
      const int k = pic.n - pic.at < look::kGrPiece ? pic.n - pic.at : look::kGrPiece;
      memcpy(m + 4, pic.g + pic.at, 4 * (size_t)k);
      if (look::say(m, 4 + 4 * k)) pic.at = (uint8_t)(pic.at + k);
    } else {
      m[1] = 'E';
      if (look::say(m, 3)) pic.st = 0;
    }
  }
  void begin_picture(bool live, const Data& d, bool outline, bool wide) {
    bool notes_on = false;
    for (const Note& n : note) notes_on |= n.on;
    if (!live && d.len && !notes_on) {       // no note: where the next would start
      const double span = 0.25 < 4.0 * d.rate / d.len ? 0.25 : 4.0 * d.rate / d.len;
      pic.head = (float)fmod(k.pos + pic.a_pos * span + 1.0, 1.0);
    }
    pic.w = ring_w, pic.filled = ring_w < kRing ? ring_w : kRing;
    pic.n = 0;
    for (const Grain& x : g) {
      if (!x.on || x.old) continue;
      float at;
      if (live) {
        if (!pic.filled) continue;
        at = (float)(1.0 - ((double)pic.w - x.pos) / (double)pic.filled);
      } else {
        if (!d.len) continue;
        at = (float)(x.pos / (double)d.len);
      }
      if (at < 0 || at > 1) continue;
      const float w = clamp01(x.wph), a = clamp01(sh->win[x.win][(int)(w * kWin)] * (x.odec > 0 ? x.oenv * x.ofade : note[x.note].envs));
      pic.g[pic.n++] = {(uint16_t)(at * 65535.0f + 0.5f), (uint8_t)(a * 255.0f + 0.5f), (uint8_t)(x.inc < 0)};
    }
    uint8_t m[12] = {'V', 'S', (uint8_t)(pic.tag + 1), 0, pic.n, 0};
    const bool there = live || d.pcm;
    m[3] = (uint8_t)((there ? look::kGrSource : 0) | (live ? look::kGrLive : 0) | (k.freeze ? look::kGrFrozen : 0) | (k.anim_beats > 0 && k.anim > 0 ? look::kGrAnim : 0));
    const uint16_t src = (uint16_t)(sel.kind == kFile ? sel.slot : 0x8000 | sel.kind);
    const float h = live ? 1.0f - pic.back * 0.97f : pic.head;   // (the room is some 97 % of what the ring holds)
    memcpy(m + 6, &src, 2), memcpy(m + 8, &h, 4);
    uint32_t sum = 2166136261u;
    const auto mix = [&](uint32_t v) { sum = (sum ^ v) * 16777619u; };
    mix(m[3] | (uint32_t)m[4] << 8 | (uint32_t)src << 16), mix((uint32_t)(h * 4096.0f));
    for (int i = 0; i < pic.n; ++i) mix(pic.g[i].at | (uint32_t)pic.g[i].amp << 16 | (uint32_t)pic.g[i].rev << 24);
    if (live && !k.freeze) outline = pic.a.page(), wide = pic.a.wide();
    outline = outline && there, wide = wide && there;
    if (sum == pic.sum && !outline && !wide && !pic.a.now) return;   // as the last one
    if (!look::say(m, sizeof m)) return;
    pic.sum = sum, ++pic.tag, pic.at = 0, pic.st = outline ? 1 : wide ? 2 : 3, pic.wide = wide, pic.of = sel;
    if (outline) pic.redo = false;
    if (wide) pic.redo_wide = false;
    pic.a.told(83);
  }
  void column(bool live, const Data& d, int c, int cols, int16_t e[2]) const {
    constexpr uint32_t kPeek = 48;           // upstream's: frames looked at a column
    const uint32_t len = live ? pic.filled : d.len;
    e[0] = e[1] = 0;
    if (!len) return;
    uint32_t a = (uint32_t)((uint64_t)len * c / cols), b = (uint32_t)((uint64_t)len * (c + 1) / cols);
    if (b <= a) b = a + 1;
    const uint32_t step = (b - a) / kPeek ? (b - a) / kPeek : 1;
    float lo = 1, hi = -1;
    for (uint32_t i = a; i < b; i += step) {
      const uint32_t at = i < len ? i : len - 1;
      const float y = live ? ring[(pic.w - pic.filled + i) & (kRing - 1)] : (float)(d.ch == 2 ? mono_at(d.pcm, at) : d.pcm[at]) * (1.0f / 32768.0f);
      lo = y < lo ? y : lo, hi = y > hi ? y : hi;
    }
    const auto q = [](float y) { return (int16_t)(y > 0.99996f ? 32767 : y < -1.0f ? -32768 : (int)(y * 32768.0f)); };
    e[0] = q(lo), e[1] = q(hi);
  }
  void cloud(float* out, float* outr, const float (*in)[kN]) {   // render_impl
    if (!(sel == last)) {   // another source: the grains reading the old one fade out on it
      if (last.kind != kNothing) {
        for (Grain& x : g) {
          if (!x.on) continue;
          if (x.old) {   // a second switch while the first still fades: those go now
            x.on = false;
            continue;
          }
          x.old = true;
          orphan(x, note[x.note].envs);
        }
        old = last;
      }
      last = sel;
    }
    const bool live = sel.live() && ring;
    if (live) fill_ring(sel.kind - kLive0, in);
    else ring_src = -1;
    Data d = {nullptr, 0, 48000.0f, 1};
    if (!sel.live()) d = data_of(sel);
    const float srate = d.rate;
    const uint32_t len = d.len;
    const float pan_amt = outr ? clamp01(k.spr * (wid * (1.0f / 64.0f))) : 0.0f;
    const uint32_t rw = ring_w, filled = rw < kRing ? rw : kRing;
    const float sr = 48000.0f;
    // ANIM: the head, size, density and spray moved by a quasi-periodic wave on the clock
    float a_pos = 0, a_size = 1, a_dens = 1, a_spray = 0;
    clock();
    if (k.anim_beats > 0) {
      double per = k.anim_beats * 24.0;
      float ph = (float)(fmod(ticks, per) / per) * 6.2831853f;
      float a = k.anim;
      a_pos = a * (0.8f * sinf(ph) + 0.2f * sinf(3 * ph + 0.4f));
      a_size = exp2f(0.6f * a * sinf(2 * ph + 1.3f));
      a_dens = exp2f(0.4f * a * sinf(3 * ph + 0.4f));
      a_spray = 0.15f * a;
    }
    pic.a_pos = a_pos;
    float spray_s = k.spray_s, spr = k.spr;
    if (a_spray > 0) {
      float s = clamp01(sqrtf(spray_s * 0.5f) + a_spray);
      spray_s = 2.0f * s * s, spr = s;
    }
    // the notes: their envelopes for this chunk, their new grains
    float envb[kNotes][kN];
    bool on[kNotes];
    float a_inc = 1.0f / (k.atk * sr), rcoef = expf(-6.9078f / (k.rel * sr));
    float size_s = k.size_s * a_size;
    float size_f = size_s * sr;
    float dens = k.dens * a_dens;
    float interval = sr / dens;
    float ggain = 1.6f / sqrtf(dens * size_s > 1 ? dens * size_s : 1.0f);   // the level kept even: 1 / sqrt(overlap)
    int ng = ngrains;
    float level = 0;
    for (int ni = 0; ni < kNotes; ++ni) {
      Note& n = note[ni];
      on[ni] = false;
      if (n.posted) {
        if (n.on) orphan_note(ni);   // a steal: the old note's grains fade out
        n.posted = false;
        n.key = n.st_key, n.gain = n.st_gain, n.on = true, n.r_rel = false;
        n.env = n.envs = 0, n.stage = 0, n.scan = 0, n.next = 0, n.rnd = n.st_seed | 1;
      }
      if (!n.on) {
        n.kill = n.rel = false;
        continue;
      }
      if (n.kill) {
        orphan_note(ni);
        n.on = n.kill = n.rel = false;
        continue;
      }
      if (!n.r_rel && n.rel) n.r_rel = true, n.stage = 2;
      bool fin = false;
      for (int s = 0; s < kN; ++s) {
        if (n.stage == 0) {
          n.env += a_inc;
          if (n.env >= 1) n.env = 1, n.stage = 1;
        } else if (n.stage == 2) {
          n.env *= rcoef;
          if (n.env < 1e-4f && n.envs < 2e-4f) fin = true;
        }
        n.envs += (n.env - n.envs) * kEnvSmooth;
        envb[ni][s] = n.envs;
      }
      if (fin) {
        n.on = false;
        continue;
      }
      on[ni] = true;
      level += n.envs;
      while (n.next < (float)kN) {   // new grains in this chunk (none once the note is nearly out)
        int s0 = (int)n.next;
        n.next += interval * (1.0f + (u01(n.rnd) - 0.5f) * spr);
        if (n.stage == 2 && n.env < 1e-3f) continue;
        if (!d.pcm && !live) continue;
        if (ng >= kGrains) continue;
        float semis = n.key - 60.0f + (k.prnd > 0 ? (2 * u01(n.rnd) - 1) * k.prnd : 0.0f);
        float rate = exp2f(semis / 12.0f) * srate / sr;
        bool rev = u01(n.rnd) < k.rev;
        float lsrc = size_f * rate;   // source frames the grain covers
        double pos;
        if (live) {
          if ((float)filled < lsrc + size_f + 512) continue;   // not enough recorded yet
          // behind the write head; ahead of the oldest frame by the grain's length always
          double newest = (double)rw - 3;
          double oldest = (double)rw - filled + 256 + size_f + 64;
          double room = newest - oldest - lsrc;
          if (room < 0) continue;
          double hb = k.pos + (a_pos + k.anim) * 0.5;
          hb = hb < 0 ? 0 : hb > 1 ? 1 : hb;
          pic.back = (float)hb;
          double back = hb * room + spray_s * sr * u01(n.rnd);
          if (back > room) back = room;
          double top = newest - back;
          pos = rev ? top : top - lsrc;
        } else {
          double span = 0.25 * len < 4.0 * srate ? 0.25 * len : 4.0 * srate;   // ANIM: +- a quarter, 4 s at most
          double hc = (double)k.pos * len + n.scan + a_pos * span;
          const double at = fmod(hc, (double)len);
          pic.head = (float)((at < 0 ? at + len : at) / len);
          double c = hc + (spray_s > 0 ? (2 * u01(n.rnd) - 1) * spray_s * srate : 0.0f);
          c = fmod(c, (double)len);
          if (c < 0) c += len;
          pos = rev ? c + lsrc * 0.5 : c - lsrc * 0.5;
          if ((double)len > lsrc + 4) {   // inside the sample: no grain reads across its end
            double lo = rev ? lsrc + 1 : 0, hi = rev ? len - 2 : len - 2 - lsrc;
            pos = pos < lo ? lo : pos > hi ? hi : pos;
          } else {
            pos = fmod(pos, (double)len);
            if (pos < 0) pos += len;
          }
        }
        int gi = 0;
        while (gi < kGrains && g[gi].on) ++gi;
        if (gi == kGrains) continue;
        Grain& x = g[gi];
        x.pos = pos, x.inc = rev ? -rate : rate;
        float gs = size_f < 16 ? 16 : size_f;
        x.wph = 0, x.winc = 1.0f / gs;
        x.ek = 1.0f / (x.winc * (kEdge < 0.5f * gs ? kEdge : 0.5f * gs));
        x.oenv = x.ofade = x.odec = 0;
        x.gain = n.gain * ggain;
        x.note = (uint8_t)ni, x.win = (uint8_t)k.win, x.s0 = (uint16_t)s0, x.on = true, x.old = false;
        x.pl = x.pr = 1.0f;
        if (pan_amt > 0.0f) {   // (its own random stream: a TRK voice's grains draw the same)
          float pn = (2.0f * u01(pan_rnd) - 1.0f) * pan_amt;
          float th = (pn + 1.0f) * 0.78539816f;
          x.pl = 1.41421356f * cosf(th), x.pr = 1.41421356f * sinf(th);
        }
        ++ng;
      }
      n.next -= (float)kN;
      if (!live) n.scan += kN * (double)srate / sr * k.scan;   // the playhead (HOLD slows it, FREEZE stops it)
      if (len && n.scan >= len) n.scan -= len;
    }
    // the grains
    float acc[kN] = {0}, accr[kN] = {0};
    int sounds = 0;
    bool old_any = false;
    for (const Grain& x : g) old_any = old_any || (x.on && x.old);
    const bool old_live = old.live() && ring;
    const Data od = old_any && !old_live ? data_of(old) : Data{nullptr, 0, 0, 1};
    for (Grain& x : g) {
      if (!x.on) continue;
      if (x.odec <= 0 && !on[x.note]) {   // its note ended (quiet by now)
        x.on = false;
        continue;
      }
      if (play(x, x.old ? old_live : live, x.old ? od : d, envb[x.note], acc, outr ? accr : nullptr)) ++sounds;
      else x.on = false;
    }
    ngrains = sounds;
    float g0, dg;
    head.step(level, kN, &g0, &dg);
    weight = level;
    for (int s = 0; s < kN; ++s) {
      float gs = g0 + dg * (float)(s + 1);
      float y = acc[s] * gs;
      out[s] += y;
      if (outr) {
        float yr = accr[s] * gs;
        outr[s] += yr;
        fbb[s] = 0.5f * (y + yr);
      } else {
        fbb[s] = y;
      }
    }
  }
};

using Inst = svc::Runner<Gran, kIns>;
constexpr uint32_t kRingBytes = kRing * sizeof(float);

void* make(const exb_make* m) {
  if (m->rate != 48000 || !m->shared || m->mem_bytes < sizeof(Inst)) return nullptr;
  void* mem = exb_alloc(sizeof(Inst));
  if (!mem) return nullptr;
  Inst* x = new (mem) Inst();
  float* ring = nullptr;
  if (m->mem_bytes >= sizeof(Inst) + kRingBytes + 64) ring = (float*)exb_alloc(kRingBytes);   // the wanted memory (zeroed)
  x->ctx.seed();
  x->m.init(static_cast<const Shared*>(m->shared), ring);
  return x;
}
int process(void* inst, const exb_block* b) { return static_cast<Inst*>(inst)->process(b); }
// The worst state (Q32): six held notes at the grain cap, SIZE 1 s and DENS 200 a second so no grain place stays free, PRND
// and REV up, WIN PERC, ANIM on, the pair, each grain reading a stereo file. No pool slot can be read here: the grains read
// the built-ins' memory as one stereo file (kStress). The cap is reached before it returns.
void stress(void* inst) {
  Inst* x = static_cast<Inst*>(inst);
  Gran& v = x->m;
  const float k[12] = {0, 64, 127, 127, 127, 127, 64, 127, 0, 127, 60, 127};
  for (int i = 0; i < 12; ++i) v.p[i] = k[i];
  v.set_knobs();
  v.sel = Source{kStress, 0, 0};
  v.seen = false, v.wid = 127;
  for (int i = 0; i < kNotes; ++i) v.start_note(60 + 5 * i, 127);
  svc::Ctx* saved = svc::cur();
  svc::enter(&x->ctx);
  float in[kIns][kN] = {{0}}, l[kN], r[kN];
  v.stressing = true;
  for (int i = 0; i < 1000 && v.ngrains < kGrains; ++i) v.cloud(l, r, in);
  v.stressing = v.ticks_any = false;
  svc::enter(saved);
}

const exb_render kRender = {EXB_IF, init, make, process, stress, nullptr};

}  // namespace

EXB_DESC = {.name = "GRANULAR", .version = 1, .kind = EXB_KIND_RENDER, .in_count = kIns, .out_count = 2, .queue = 64,
            .inst_bytes = sizeof(Inst) + 64, .shared_bytes = kSharedBytes,
            .inst_want = sizeof(Inst) + kRingBytes + 128};
constexpr uint32_t T = EXB_PORT_LATER;   // recorded, and heard as grains: so a track may take its own channel, or MAIN
EXB_PORTS = {{"AUDIO IN L", T}, {"AUDIO IN R", T | EXB_PORT_PAIR}, {"MAIN L", T}, {"MAIN R", T | EXB_PORT_PAIR}, {"BD", T},
             {"SD", T}, {"RS CP", T}, {"BT", T}, {"LT", T}, {"MT HT", T}, {"CH OH", T}, {"CY CB", T},
             {"OUT L", 0}, {"OUT R", EXB_PORT_PAIR}};
#define P(n, d) {.name = n, .def = (uint16_t)((d) * 128), .mod = EXB_MOD_CONT, .lo = 0, .hi = 16383}
#define S(n, d, k) {.name = n, .def = (uint16_t)((d) * 128), .mod = EXB_MOD_STEP, .steps = k, .lo = 0, .hi = 16383}
EXB_PARAMS = {{.name = "SRC", .def = 11 * 128 + (7 << 4), .mod = EXB_MOD_OFF, .lo = 0, .hi = 16383},
              P("POS", 0), P("SPRY", 0), P("SIZE", 64), P("DENS", 64), P("PRND", 0), P("REV", 0), P("WIN", 0),
              P("ATK", 0), P("REL", 0), P("HOLD", 0), P("ANIM", 0), S("CHD", 0, 16), S("INV", 0, 4), S("SPR", 0, 3),
              S("VOI", 0, 7), {.name = "OUT ST", .def = 0, .mod = EXB_MOD_OFF, .steps = 2, .lo = 0, .hi = 16383},
              {.name = "WID", .def = 64 * 128, .mod = EXB_MOD_OFF, .lo = 0, .hi = 16383},
              {.name = "NOTE GAIN", .def = 16383, .mod = EXB_MOD_OFF, .lo = 0, .hi = 16383}};
EXB_ENTRY { return &kRender; }
