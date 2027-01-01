// SPDX-License-Identifier: GPL-3.0-or-later
// services/trackout/trackout_svc.cpp - TRACK OUT: the last stage of one Sidecar track, after its inserts (port plan WP4.3,
// R5): the voice gain, and LEV, PAN and WID for a track that plays past the Rytm's own channel. Replaces, for one voice,
// sidecar-firmware ace19d7 core/voices.cpp's kVoiceGain and real-stereo bit, core/fx/out_mix.h (out::Mixer's matrix, its
// smoothing and the feed) and pi/engine/output.cpp's limit on a voice's own channel (core/main_out.h MainOut::Limit).
//
//   IN L/R    the track as its machine or INSERT sends it, both sides also when it is mono (R = L)
//   OUT TRK   for OUT = TRK, the track's own channel: mono, kVoiceGain, the -12 dBFS soft limit. LEV, PAN and WID are not in it
//   PRE L/R   for OUT = PRE, into the box return's pair (which limits the sum): kVoiceGain, WID, PAN, LEV
//   POST L/R  the same for OUT = POST
//   BUS 1..3  the voice's sends to the insert buses, mono, whatever OUT, LEV, PAN and WID are: x kVoiceGain and (0..127 / 127)^2,
//             over about 5 ms and straight inside a block, as core/fx/insert.cpp's voice_sends
//   OUT FEED  for the send FX while OUT is PRE or POST, into the box return's STEM input: the half sum x kVoiceGain x LEV
//
// OUT says which of them play: a change fades over 5 ms, so the box routes all of them once and the OUT of a new kit can
// arrive with its first note, ahead of the TRIG. Left at ALL every port plays. The mute gate is the routes' gains.
//
// HIT, sent last in a PARAM, says that the values with it belong to a note that starts now (not upstream's, decided
// 2026-12-23): what was playing goes to them in about 1 ms, and a way out that was shut opens at once, so the note's
// attack is whole.
//
// LEV, PAN, WID are upstream's 0..127 x 128, as a machine's P1..P16, so the MODULATION service moves them as it moves those
// (exb_mod_scale). BUS 1..3 are whole steps, 0..127, and MODULATION's to set (chains.h): the Rytm sends none. The steps between two of upstream's values play. A move reaches the pair over a 3 ms one-pole; FEED takes LEV at once, as upstream.
#include <math.h>
#include <new>
#include <string.h>

#include "exb_desc.h"
#include "meters.h"
#include "tap.h"

namespace {

enum { P_LEV, P_PAN, P_WID, P_OUT, P_HIT, P_BUS, P_COUNT = P_BUS + 3 };
enum { BUSES = 3, O_BUS = 6 };
enum { VALUES = P_OUT };                                    // the first three are knobs
enum { OUT_ALL, OUT_TRK, OUT_PRE, OUT_POST, OUT_NONE };     // P_OUT
enum { G_TRK, G_PRE, G_POST, GATES };
constexpr int kStep = 128;
constexpr int kGainQ = (int)(0.35f * 32768.0f + 0.5f);      // voices.h kVoiceGain, as render_voices applies it (Q15)
constexpr float kGain = (float)kGainQ * (1.0f / 32768.0f);
constexpr float kSmoothMs = 3.0f;                           // out.h
constexpr float kHitMs = 0.25f;                             // a hit's: there in 1 ms (98 %)
constexpr float kFadeMs = 5.0f, kHitFadeMs = 1.0f;          // OUT's, linear: upstream's gate, and a hit's
constexpr float kSendGlide = 240.0f;                        // insert.cpp voice_sends: frames toward a new level
constexpr float kLimit = 0.25f, kKnee = 0.7f;               // main_out.h: -12 dBFS, linear to 70 % of it
constexpr float kLimitPre = 0.5f, kLimitPost = 0.25f;       // out.h: the box return's ceilings
constexpr uint32_t kTail = 4800;                            // silent this long: asleep

struct Inst {
  float v[VALUES];           // 0..127
  float tm[4], m[4];         // the matrix [L<-l, L<-r, R<-l, R<-r]: its target, and as it plays
  float ks, ks_hit, k;       // the glide's coefficient a sample: a knob's, a hit's, and the one that plays
  float g[GATES], gt[GATES]; // OUT's gates as they play, and their targets
  float dg, dg_hit, step;    // their step a sample: a knob's, a hit's, and the one that plays
  bool open;                 // every gate is open and stays so: nothing to multiply
  bool gating;               // some gate is under way
  bool set, settled;         // m holds a target (else it starts at one, no glide); m is its target
  bool moved, pair;          // a new target is due; the voice is a real stereo pair
  bool worst;                // stress(): every path every sample
  float send[BUSES], sg[BUSES];   // the buses' gains: the target, and as it plays
  uint32_t quiet;
  meters::Peaks peaks;       // of the pair as it goes to the box return, each side of its ceiling there; of TRK
  uint64_t next;             // the stream frame after the last block
  tap::Tap tap;              // for the web page's spectrum: the voice as it comes, x kVoiceGain; of POST, the pair
};

// The sample as upstream's int16 row has it after kVoiceGain: only the question whether L is R asks it
inline int row(float x) { return ((int)(x * 32768.0f) * kGainQ + 16384) >> 15; }

void target(Inst& x) {       // out::Mixer::Matrix
  const float w = x.v[P_WID] * (1.0f / 64.0f);            // 0 mono .. 1 as rendered .. ~2
  const float a = 0.5f * (1.0f + w), b = 0.5f * (1.0f - w);
  float p = (x.v[P_PAN] - 64.0f) * (1.0f / 63.0f), gl, gr;
  p = p < -1.0f ? -1.0f : p > 1.0f ? 1.0f : p;
  if (x.pair) {              // balance: the far side down, the near side as is
    gl = p > 0.0f ? 1.0f - p : 1.0f;
    gr = p < 0.0f ? 1.0f + p : 1.0f;
  } else {                   // equal power, centre = unity
    const float th = (p + 1.0f) * 0.78539816f;
    gl = 1.41421356f * cosf(th), gr = 1.41421356f * sinf(th);
    if (x.v[P_PAN] == 64.0f) gl = gr = 1.0f;
  }
  const float lv = x.v[P_LEV] * (1.0f / 100.0f);
  const float t[4] = {gl * a * lv, gl * b * lv, gr * b * lv, gr * a * lv};
  if (memcmp(t, x.tm, sizeof t)) memcpy(x.tm, t, sizeof t), x.settled = false;
  x.moved = false;
}

void out(Inst& x, uint32_t v) {
  x.gt[G_TRK] = v == OUT_ALL || v == OUT_TRK;
  x.gt[G_PRE] = v == OUT_ALL || v == OUT_PRE;
  x.gt[G_POST] = v == OUT_ALL || v == OUT_POST;
  x.gating = memcmp(x.g, x.gt, sizeof x.g) != 0;
  x.open = false;
  x.step = x.dg;
}

// A note starts now with the values as they are: see HIT above
void hit(Inst& x) {
  if (x.g[G_PRE] == 0.0f && x.g[G_POST] == 0.0f) x.set = false;   // the pair was silent: nothing to glide from
  for (int k = 0; k < GATES; ++k)
    if (x.gt[k] > x.g[k]) x.g[k] = x.gt[k];
  x.k = x.ks_hit, x.step = x.dg_hit;
}

inline float limit(float x, bool always) {
  float a = x < 0.0f ? -x : x;
  const float k = kKnee * kLimit;
  if (a <= k && !always) return x;
  a = k + (kLimit - k) * tanhf((a - k) / (kLimit - k));
  return x < 0.0f ? -a : a;
}

// A level into one bus (its output comes zeroed)
inline void sends(Inst& x, int k, const float* l, const float* r, float* out, int n) {
  const float g0 = x.sg[k], t = x.worst ? 1.0f - g0 : x.send[k];
  if (g0 == 0.0f && t == 0.0f) return;
  float g1 = g0 + (t - g0) * fminf(1.0f, (float)n / kSendGlide), g = g0;
  if (fabsf(g1 - t) < 1e-5f) g1 = t;
  const float dg = (g1 - g0) / (float)n;
  for (int i = 0; i < n; ++i) g += dg, out[i] = g * kGain * 0.5f * (l[i] + r[i]);
  x.sg[k] = g1;
}

void* make(const exb_make* m) {
  Inst* x = (Inst*)exb_alloc(sizeof(Inst));
  if (!x) return nullptr;
  new (x) Inst();
  x->v[P_LEV] = 100.0f, x->v[P_PAN] = x->v[P_WID] = 64.0f;
  x->k = x->ks = 1.0f - expf(-1.0f / (kSmoothMs * 0.001f * (float)m->rate));
  x->ks_hit = 1.0f - expf(-1.0f / (kHitMs * 0.001f * (float)m->rate));
  x->step = x->dg = 1000.0f / (kFadeMs * (float)m->rate);
  x->dg_hit = 1000.0f / (kHitFadeMs * (float)m->rate);
  for (int k = 0; k < GATES; ++k) x->g[k] = x->gt[k] = 1.0f;
  x->open = true;
  x->next = ~0ull;                                         // the first block has nothing to fade from
  x->moved = true;
  return x;
}

int process(void* inst, const exb_block* b) {
  Inst& x = *(Inst*)inst;
  const uint32_t n = b->frames;
  for (uint32_t i = 0; i < b->n_events; ++i) {
    const exb_event& e = b->events[i];
    if (e.type == EXB_EV_PARAM && e.a < VALUES) {
      const float v = (float)e.b * (1.0f / kStep);
      x.v[e.a] = v > 127.0f ? 127.0f : v, x.moved = true, x.k = x.ks;
    } else if (e.type == EXB_EV_PARAM && e.a == P_OUT) {
      out(x, e.b);
    } else if (e.type == EXB_EV_PARAM && e.a == P_HIT && e.b) {
      hit(x);
    } else if (e.type == EXB_EV_MSG) {
      if (!x.peaks.asked(e)) x.tap.asked(e);
    } else if (e.type == EXB_EV_PARAM && e.a >= P_BUS && e.a < P_COUNT) {
      const float v = (float)(e.b > 127 ? 127 : e.b) * (1.0f / 127.0f);
      x.send[e.a - P_BUS] = v * v;
    } else if (e.type == EXB_EV_RESET) {
      x.set = x.pair = false, x.moved = true;
    }
  }
  if (b->frame != x.next) x.set = false, memcpy(x.g, x.gt, sizeof x.g), memcpy(x.sg, x.send, sizeof x.sg), x.gating = false;   // not called for a while: nothing to glide from
  x.next = b->frame + n;

  const float *l = b->in[0], *r = b->in[1];
  bool diff = false, any = false, sounds = false;
  for (uint32_t i = 0; i < n; ++i) {
    const int a = row(l[i]);
    diff |= a != row(r[i]), any |= a != 0;
    sounds |= fabsf(l[i]) > 1e-7f || fabsf(r[i]) > 1e-7f;
  }
  // a silent block keeps the last answer: PAN's law does not flip at a note's start or in its tail
  if ((diff || any) && diff != x.pair) x.pair = diff, x.moved = true;
  if (x.moved || x.worst) target(x);
  if (!x.set) memcpy(x.m, x.tm, sizeof x.m), x.set = x.settled = true;

  float *trk = b->out[0], *ol = b->out[1], *orr = b->out[2], *feed = b->out[3], *pl = b->out[4], *pr = b->out[5];
  const float lv = x.v[P_LEV] * (1.0f / 100.0f);
  for (uint32_t i = 0; i < n; ++i) {
    if (!x.settled || x.worst) {
      bool at = true;
      for (int k = 0; k < 4; ++k) {
        const float d = x.tm[k] - x.m[k];
        x.m[k] = fabsf(d) < 1e-5f ? x.tm[k] : x.m[k] + d * x.k;
        at = at && x.m[k] == x.tm[k];
      }
      x.settled = at;
    }
    const float p = l[i] * kGain, q = r[i] * kGain, mono = (p + q) * 0.5f;
    trk[i] = limit(mono, x.worst);
    ol[i] = x.m[0] * p + x.m[1] * q, orr[i] = x.m[2] * p + x.m[3] * q;
    feed[i] = mono * lv;
    pl[i] = ol[i], pr[i] = orr[i];
    if (x.open) continue;
    if (x.gating) {
      x.gating = false;
      for (int k = 0; k < GATES; ++k) {
        const float d = x.gt[k] - x.g[k];
        x.g[k] = fabsf(d) <= x.step ? x.gt[k] : x.g[k] + (d > 0.0f ? x.step : -x.step);
        x.gating |= x.g[k] != x.gt[k];
      }
    }
    const float pre = x.g[G_PRE], post = x.g[G_POST], pair = pre + post;
    trk[i] *= x.g[G_TRK];
    ol[i] *= pre, orr[i] *= pre, pl[i] *= post, pr[i] *= post;
    feed[i] *= pair < 1.0f ? pair : 1.0f;                  // PRE to POST leaves the send FX's feed as it is
  }
  if (x.peaks.on()) {
    for (int k = 0; k < 2; ++k) x.peaks.add(k, b->out[1 + k], n, kLimitPre), x.peaks.add(k, b->out[4 + k], n, kLimitPost);
    x.peaks.add(2, trk, n, 1.0f);
    x.peaks.block(n);
  }
  if (x.tap.left) {
    if (x.tap.on(tap::kPost)) x.tap.add(b->frame, n, [&](uint32_t i) { return 0.5f * (pl[i] + pr[i]); });
    else x.tap.add(b->frame, n, [&](uint32_t i) { return 0.5f * kGain * (l[i] + r[i]); });
    x.tap.block(n);
  }
  for (int k = 0; k < BUSES; ++k) sends(x, k, l, r, b->out[O_BUS + k], (int)n);
  x.open = !x.gating && x.g[G_TRK] == 1.0f && x.g[G_PRE] == 1.0f && x.g[G_POST] == 1.0f;
  x.quiet = sounds ? 0 : x.quiet < kTail ? x.quiet + n : x.quiet;
  return x.quiet < kTail;
}

// The worst state (Q32): PAN off the centre with its law worked out every block, the matrix gliding, the limit's knee on
// every sample, and a gate that never arrives
void stress(void* inst) {
  Inst& x = *(Inst*)inst;
  x.v[P_LEV] = 127.0f, x.v[P_PAN] = 90.0f, x.v[P_WID] = 100.0f;
  x.worst = x.moved = true;
  x.sg[0] = x.sg[1] = x.sg[2] = 0.3f;
  x.open = false, x.gating = true, x.gt[G_POST] = 0.0f, x.dg = x.dg_hit = x.step = 1e-9f;
}

int view(void* inst, int id, struct exb_view* v) { return ((const Inst*)inst)->tap.view(id, v); }

const exb_render kRender = {EXB_IF, nullptr, make, process, stress, view};

}  // namespace

EXB_DESC = {.name = "TRACK OUT", .version = 3, .kind = EXB_KIND_RENDER, .in_count = 2, .out_count = 9, .queue = 32,
            .inst_bytes = sizeof(Inst) + 64};
EXB_PORTS = {{"IN L", 0}, {"IN R", EXB_PORT_PAIR}, {"TRK", 0}, {"PRE L", 0}, {"PRE R", EXB_PORT_PAIR}, {"FEED", 0},
             {"POST L", 0}, {"POST R", EXB_PORT_PAIR}, {"BUS 1", 0}, {"BUS 2", 0}, {"BUS 3", 0}};
EXB_PARAMS = {{.name = "LEV", .def = 100 * kStep, .mod = EXB_MOD_CONT, .lo = 0, .hi = 127 * kStep},
              {.name = "PAN", .def = 64 * kStep, .mod = EXB_MOD_CONT, .lo = 0, .hi = 127 * kStep},
              {.name = "WID", .def = 64 * kStep, .mod = EXB_MOD_CONT, .lo = 0, .hi = 127 * kStep},
              {.name = "OUT", .def = OUT_ALL, .mod = EXB_MOD_OFF, .hi = OUT_NONE},
              {.name = "HIT", .def = 0, .mod = EXB_MOD_OFF, .hi = 1},
              {.name = "BUS 1", .def = 0, .mod = EXB_MOD_CONT, .hi = 127},
              {.name = "BUS 2", .def = 0, .mod = EXB_MOD_CONT, .hi = 127},
              {.name = "BUS 3", .def = 0, .mod = EXB_MOD_CONT, .hi = 127}};
EXB_ENTRY { return &kRender; }
