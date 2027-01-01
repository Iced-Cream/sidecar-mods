// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/svc.h - what every Sidecar machine render service shares (port plan WP1.1, D1).
//
// A machine service is one upstream machine (core/voices.cpp's per-machine branch of voice_report and render_voices,
// sidecar-firmware ace19d7) as a render blob: one instance per track, the track's instances forming a voice group.
//
// Parameters 0..15 are the Rytm's P1..P16 as upstream reads them: value / 128, so 0..127.99 in 1/128 steps, exactly
// upstream's decode_params of a report's two bytes. Parameter 16 is OUT ST: 1 when the track's OUT is PRE or POST
// (upstream out::stereo), so the sample machines render their stereo pair; the mono machines ignore it, but for a UNISON stack's sides (Stack below).
//
// Several notes of a track are as many instances, and upstream turns their sum down and limits it: Together below.
//
// Output: two ports, L and R. Each sample is upstream's voice row, the int16 render_voices writes before the INSERT
// chain, as row / 32768 (exact in a float). kVoiceGain, the chain and the silence ramp come after this service, as
// they come after the row upstream. A mono machine writes R = L.
//
// The 12-frame grid. Upstream's engines render kBlock = 12 frames a call and a report lands between two calls. The
// runtime's block is another length (14 frames for the Rytm), so a service renders 12-frame chunks into a small queue
// and hands out what the block asks; up to 11 frames rendered ahead wait for the next block. An event at stream
// frame F applies before the first chunk that starts at F or later, so a trig lands at most 11 frames late, as an
// upstream report lands at the next block. The grid starts at the first block and again after blocks the instance was not
// called for. Nothing is delayed beyond that: the header's latency is 0.
//
// Audio in (LIVE IN, GRANULAR's live sources). A chunk at stream frame F is due before the block that brings F + 11 may
// have come, so its input is the twelve frames before it, [F - 12, F): always there, whatever the block's length. A
// service whose output is its input therefore states latency 12 (kBlock).
//
// Per-instance state the engines find through a global (decided 2026-12-17: per instance, through exb_core):
// stmlib's Random, newlib's rand() state, Plaits' DX7 hand-over bank and slot. Upstream keeps them per render core;
// here each instance has its own, so a voice's noise depends on nothing else on its core. process() sets
// cur[exb_core()] to its instance first; make() (exb_core() is -1 there) sees a scratch context.
#pragma once
#include <math.h>
#include <string.h>

#include "exb_desc.h"
#include "requests.h"

#ifndef EXB_CORES
#define EXB_CORES 16   // expander-runtime's bound on exb_core()'s result (blob/exb.h, with the import)
extern "C" int exb_core(void);
#endif

namespace svc {

constexpr int kBlock = 12;            // upstream core::kBlock, plaits::kBlockSize
constexpr int kParams = 17;           // P1..P16, OUT ST
constexpr int kOutSt = 16;
constexpr float kRow = 1.0f / 32768.0f;

struct Ctx {
  uint32_t rng;                       // stmlib::Random's state (upstream starts it at 0x21)
  uint64_t rand_next;                 // newlib rand()'s (starts at 1)
  const uint8_t* fm_bank;             // plaits::fm_user_bank
  int fm_slot;                        // plaits::fm_user_slot
  uint64_t frame;                     // the stream frame of the chunk being made (its events land there)
  void seed() { rng = 0x21, rand_next = 1, fm_bank = nullptr, fm_slot = 0, frame = 0; }
};

extern Ctx* g_cur[EXB_CORES];
extern Ctx g_make;                    // make()'s: the runtime's own loop, one make at a time, no process() reads it
inline Ctx* cur() {
  int c = exb_core();
  return c >= 0 && c < EXB_CORES ? g_cur[c] : &g_make;
}
inline void enter(Ctx* x) {
  int c = exb_core();
  if (c >= 0 && c < EXB_CORES) g_cur[c] = x;
}

inline int16_t clip16(float y) { return (int16_t)(y > 32767 ? 32767 : y < -32768 ? -32768 : y); }
// simd::clip_rows: a machine's float output into its row, o * 0.7 * 32767, clipped (core/simd.h)
inline void rows07(const float* o, int16_t* l, int16_t* r, int n) {
  for (int s = 0; s < n; ++s) l[s] = r[s] = clip16(o[s] * 0.7f * 32767.0f);
}
// voices.cpp soft_out: o (-1..1 before the 0.7 headroom) into rows through the poly voices' soft limiter (linear up
// to kSoftKnee of full scale, a tanh knee above it towards kSoftCeil); a block under the knee as rows07
constexpr float kSoftKnee = 0.8f, kSoftCeil = 0.98f;
inline bool soft_rows(const float* o, int16_t* l, int16_t* r, int n) {
  float m = 0.0f;
  for (int s = 0; s < n; ++s) {
    float y = o[s] * 0.7f, a = y < 0 ? -y : y;
    if (a > m) m = a;
  }
  if (!(m > kSoftKnee)) {
    rows07(o, l, r, n);
    return false;
  }
  for (int s = 0; s < n; ++s) {
    float y = o[s] * 0.7f, a = y < 0 ? -y : y;
    if (a > kSoftKnee) {
      a = kSoftKnee + (kSoftCeil - kSoftKnee) * tanhf((a - kSoftKnee) / (kSoftCeil - kSoftKnee));
      y = y < 0 ? -a : a;
    }
    l[s] = r[s] = clip16(y * 32767.0f);
  }
  return true;
}
// voices.cpp soft_out2: soft_rows for a stereo pair, each side with its own knee
inline void soft_rows2(const float* o, const float* p, int16_t* l, int16_t* r, int n) {
  int16_t other[kBlock];
  soft_rows(o, l, other, n);
  soft_rows(p, r, other, n);
}
// machines.h eng_zone: the zone (0..n - 1) of a knob whose range is cut into n
inline int eng_zone(float p, int n) {
  int v = (int)p;
  v = v < 0 ? 0 : v > 127 ? 127 : v;
  int z = (v * n) >> 7;
  return z >= n ? n - 1 : z;
}
// UNISON (upstream core/inst.cpp's stack): a machine that has a `Stack stack` plays one note of several at once, each
// instance its own detune and side. PLAY sends the three before the trig they are for, which takes them: parameter 17
// DETUNE (8192 the centre, 8192 a semitone), 18 SIDE (8192 the centre; heard on a stereo track only), 19 POOL (on from
// 8192: the note is one of several the track may play, upstream's instance; else the voice's own one). At their defaults
// the rows go out as they are.
constexpr int kStackParam = 17, kStackParams = 3;
struct Stack {
  float semis = 0, pan = 0;             // the sounding note's
  bool pool = false;
  float next[kStackParams] = {0, 0, 0};
  void param(int k, uint32_t v) { next[k] = k == 2 ? (float)(v >= 8192) : ((float)v - 8192.0f) / 8192.0f; }
  void trig() { semis = next[0], pan = next[1], pool = next[2] != 0; }
  void rows(float* l, float* r, bool st) {   // render_add's balance, the centre at unity
    if (!st || pan == 0) return;
    const float gl = pan > 0 ? 1.0f - pan : 1.0f, gr = pan < 0 ? 1.0f + pan : 1.0f;
    for (int s = 0; s < kBlock; ++s) l[s] *= gl, r[s] *= gr;
  }
};
// The machines with a note pool of their own upstream (6-OP FM, MULTISAMPLE, WAVETABLE, GRANULAR) play a note of the
// sequencer, the arpeggiator, a pad or a keyboard softer than a trig of the Rytm's (core/poly.cpp seq_on, live_start):
// their last parameter, NOTE GAIN, which PLAY sends before the trig that takes it. 16383 all. A machine that has it has
// kGainParam and a `Gain gain`.
struct Gain {
  float now = 1, next = 1;
  void param(uint32_t v) { next = v >= 16383 ? 1.0f : (float)v / 16384.0f; }
};

// The notes of one track together, as upstream's render_add and soft_out have them (core/inst.cpp, core/poly.cpp,
// core/voices.cpp). Each note's weight is 1 while it is held, then its peak over its peak while held, or on WAVETABLE,
// GRANULAR and MULTISAMPLE its envelope. The notes' sum plays at 1 / sqrt(the weights' sum), smoothed (3 ms down, 15 ms
// up), and its overs go through the soft limiter.
//
// Here the notes are instances, and only the runtime adds them up. But a track's are a voice group: one after the other on
// one render core in every block, in one loaded copy. So each adds its rows to the track's sums here and puts out what the
// track's sound, worked out with it, has more than without it. What the runtime adds up is then the whole's, to a float's
// rounding, whichever instances play and in whichever order, and nobody has to be the last. An instance alone puts out its
// rows as they are. It adds no delay: the gain and the limiter are of this very block.
constexpr int kTogether = 32;           // frames a block at most (the Rytm's has 14); in a longer one the notes only add up
struct alignas(64) Together {
  bool used;
  uint64_t frame, next;                 // the block these sums are of, and the one after it
  int notes;                            // of a pool, in this block so far
  bool raw;                             // one of them has not been through a limiter of its own
  float weight, from, gain;             // the weights' sum; the gain as the block starts, and as it ends
  float own[2][kTogether], pool[2][kTogether], out[2][kTogether];   // the sums, and the track's sound of them
};
template <class M>
Together g_tracks[req::kTracks];        // (one table a loaded copy, and only in the machines that use it)
struct Part {                           // an instance's
  bool held = false;
  float ref = 0;                        // its peak while held
};
inline int track_of() {                 // in make(): the track whose voice group this instance is in, -1 none
  int mine, first, n;
  for (int p = 0; p < 16; ++p) {
    if (exb_part(-1, p, &mine, &n)) continue;
    for (int t = 0; t < req::kTracks; ++t)
      if (!exb_part(t, p, &first, &n) && first == mine) return t;
    return -1;
  }
  return -1;
}
// A block of n frames at `frame`. pooled: a note of a pool, else the voice's own sound (upstream limits that with the
// pool's, and turns only the pool's down). raw: its rows come without a limiter of their own. weight: -1 by the peak
void together(Together& x, Part& me, float* l, float* r, int n, uint64_t frame, bool pooled, bool raw, float weight);
inline float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
// Where a machine sends what it asks or says (exb_send from process(), at most 32 bytes): the one control service of
// samples and presets, which serves every track. It is named by its request, so it may be granted after the voice, or be
// made again; while it is not there a message is lost and nobody is told, so what needs an answer is sent again every
// kAskAgain chunks until the answer comes.
constexpr int control_of() { return EXB_CONTROL_OF(req::kLibrary); }
constexpr int kAskAgain = 200;        // 50 ms

// Events kept for the chunk they belong to
struct Ev {
  uint64_t frame;
  uint16_t type, a;
  uint32_t b;                         // a PARAM's: what plays, the LFOs and MORPH on it (exb_mod_scale)
  uint32_t n;                         // a PARAM's: the value that arrived, before them (upstream's mod::base_of)
};
constexpr int kQueue = 64;

// A machine: what voices.cpp does for it, on one voice. The service's process() drives it through Runner.
//   void event(const Ev&)     an event in order (PARAM, TRIG, RELEASE, RESET, MSG handled by msg())
//   void settle()             after the events at one point: upstream's apply() of a report
//   bool render(int16_t* l, int16_t* r, bool st)   one chunk of kBlock rows; false: nothing sounds (rows zero)
//   bool sounding() const     the voice may still make sound: the instance cannot be skipped
//   bool waits() const        (if it has one) events are kept until it is over: what they pick is not known yet
// With kIn input ports, render(l, r, st, in): in[port], the kBlock frames before the chunk's
template <class M>
auto waits(const M& m, int) -> decltype(m.waits()) { return m.waits(); }
template <class M>
bool waits(const M&, long) { return false; }
template <class M, class = void>
constexpr bool kGains = false;
template <class M>
constexpr bool kGains<M, decltype((void)M::kGainParam)> = true;
// One of several instances a track: with a Stack, or a NOTE GAIN and pooled()
template <class M>
bool pooled(const M& m) {
  if constexpr (kGains<M>) return m.pooled();
  else return m.stack.pool;
}
template <class M>
auto weight_of(const M& m, int) -> decltype((float)m.weight) { return m.weight; }
template <class M>
float weight_of(const M&, long) { return -1.0f; }
struct NoStack {
  void param(int, uint32_t) {}
  void trig() {}
  void rows(float*, float*, bool) {}
};
template <class M>
auto stack_of(M& m, int) -> decltype((m.stack)) { return m.stack; }
template <class M>
NoStack stack_of(M&, long) { return {}; }
template <class M, class = void>
constexpr bool kStacks = false;
template <class M>
constexpr bool kStacks<M, decltype((void)((M*)nullptr)->stack)> = true;

template <class M, int kIn = 0>
struct Runner {
  M m;
  Ctx ctx;
  float l[kBlock], r[kBlock];
  int have = 0, pos = 0;              // rendered rows not yet handed out: [pos, have)
  bool started = false;
  uint64_t next = 0;                  // the stream frame of the next chunk
  uint64_t after = 0;                 // the stream frame after the last block
  Ev q[kQueue];
  int nq = 0;
  float tail[kIn ? kIn : 1][kBlock];  // each input's last kBlock frames of the blocks before
  Part part;
  int track = kGains<M> || kStacks<M> ? track_of() : -1;

  void take(const exb_event& e, uint64_t at) {
    if (e.type == EXB_EV_MSG) {       // bytes (a voice's data): at once, its pointer dies with the call
      m.msg(e.a, (const uint8_t*)e.data, (int)e.n);
      return;
    }
    if (nq == kQueue) {               // full: the oldest goes now (cannot happen with the header's queue)
      apply_upto(q[0].frame);
    }
    q[nq++] = Ev{at, e.type, e.a, e.b, e.n};
  }
  bool gain_param(const Ev& e) {
    if constexpr (kGains<M>)
      if (e.type == EXB_EV_PARAM && e.a == M::kGainParam) return m.gain.param(e.b), true;
    return false;
  }
  void apply_upto(uint64_t frame) {   // the events before `frame` (inclusive of it)
    int k = 0;
    bool any = false;
    while (k < nq && q[k].frame <= frame) {
      if (kStacks<M> && q[k].type == EXB_EV_PARAM && q[k].a >= kStackParam) {   // (no knob: nothing to settle)
        if (q[k].a < kStackParam + kStackParams) stack_of(m, 0).param(q[k].a - kStackParam, q[k].b);
      } else if (gain_param(q[k])) {
      } else {
        if (q[k].type == EXB_EV_TRIG) {
          stack_of(m, 0).trig(), part = {true, 0.0f};
          if constexpr (kGains<M>) m.gain.now = m.gain.next;
        } else if (q[k].type == EXB_EV_RELEASE || q[k].type == EXB_EV_RESET) {
          part.held = false;
        }
        m.event(q[k]);
        any = true;
      }
      ++k;
    }
    if (any) m.settle();
    for (int i = k; i < nq; ++i) q[i - k] = q[i];
    nq -= k;
  }
  int process(const exb_block* b) {
    enter(&ctx);
    // The stream went on without this instance (silent, so skipped, or resting in its voice group): the grid starts
    // again here. Kept on the old frames, it would play every event late by the time it was not called.
    if (!started || b->frame != after) {
      started = true, next = b->frame, pos = have = 0;
      ctx.frame = next;                 // (a message that woke it is taken before the first chunk)
      memset(tail, 0, sizeof tail);
    }
    after = b->frame + b->frames;
    for (uint32_t i = 0; i < b->n_events; ++i) take(b->events[i], b->frame + b->events[i].frame);
    float* ol = b->out[0];
    float* orr = b->out[1];
    const bool st = b->param ? b->param[kOutSt] >= 8192.0f : false;
    int live = 0;
    for (uint32_t f = 0; f < b->frames;) {
      if (pos == have) {
        ctx.frame = next;
        if (!waits(m, 0)) apply_upto(next);
        int16_t rl[kBlock], rr[kBlock];
        bool on;
        if constexpr (kIn > 0) {
          float in[kIn][kBlock];
          const int at = (int)(next - b->frame) - kBlock;   // the first input frame, from this block's start
          for (int c = 0; c < kIn; ++c)
            for (int s = 0; s < kBlock; ++s) in[c][s] = at + s < 0 ? tail[c][kBlock + at + s] : b->in[c][at + s];
          on = m.render(rl, rr, st, in);
        } else {
          on = m.render(rl, rr, st);
        }
        for (int s = 0; s < kBlock; ++s) l[s] = rl[s] * kRow, r[s] = rr[s] * kRow;
        stack_of(m, 0).rows(l, r, st);
        live |= on;
        have = kBlock, pos = 0, next += kBlock;
      }
      int n = have - pos;
      if (n > (int)(b->frames - f)) n = (int)(b->frames - f);
      for (int s = 0; s < n; ++s) ol[f + s] = l[pos + s], orr[f + s] = r[pos + s];
      pos += n, f += (uint32_t)n;
    }
    for (int c = 0; c < kIn; ++c) {
      const int fr = (int)b->frames, keep = fr < kBlock ? kBlock - fr : 0;
      for (int s = 0; s < keep; ++s) tail[c][s] = tail[c][s + fr];
      for (int s = keep; s < kBlock; ++s) tail[c][s] = b->in[c][fr - kBlock + s];
    }
    if constexpr (kGains<M> || kStacks<M>)
      if (track >= 0 && b->frames <= kTogether)
        together(g_tracks<M>[track], part, ol, orr, (int)b->frames, b->frame, pooled(m), !kGains<M>, weight_of(m, 0));
    return live || m.sounding() || nq;
  }
};

}  // namespace svc
