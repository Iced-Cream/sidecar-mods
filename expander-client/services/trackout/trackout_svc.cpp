// SPDX-License-Identifier: GPL-3.0-or-later
// services/trackout/trackout_svc.cpp - TRACK OUT: the last stage of one Sidecar track, after its inserts (port plan WP4.3,
// R5): the voice gain, and LEV, PAN and WID for a track that plays past the Rytm's own channel. Replaces, for one voice,
// sidecar-firmware ace19d7 core/voices.cpp's kVoiceGain and real-stereo bit, core/fx/out_mix.h (out::Mixer's matrix, its
// smoothing and the feed) and pi/engine/output.cpp's limit on a voice's own channel (core/main_out.h MainOut::Limit).
//
//   IN L/R    the track as its machine or INSERT sends it, both sides also when it is mono (R = L)
//   OUT TRK   for OUT = TRK, the track's own channel: mono, kVoiceGain, the -12 dBFS soft limit. LEV, PAN and WID are not in it
//   OUT L/R   for OUT = PRE or POST, into the box return's pair (which limits the sum): kVoiceGain, WID, PAN, LEV
//   OUT FEED  for the send FX while OUT is PRE or POST, into the box return's STEM input: the half sum x kVoiceGain x LEV
//
// All of them play all the time, and the box routes the ones its OUT choice needs. The crossfade of an OUT change and the
// mute gate are those routes' gains.
//
// LEV, PAN, WID are upstream's 0..127 x 128, as a machine's P1..P16, so the MODULATION service moves them as it moves those
// (exb_mod_scale). The steps between two of upstream's values play. A move reaches the pair over a 3 ms one-pole; FEED takes LEV at once, as upstream.
#include <math.h>
#include <new>
#include <string.h>

#include "exb_desc.h"

namespace {

enum { P_LEV, P_PAN, P_WID, P_COUNT };
constexpr int kStep = 128;
constexpr int kGainQ = (int)(0.35f * 32768.0f + 0.5f);      // voices.h kVoiceGain, as render_voices applies it (Q15)
constexpr float kGain = (float)kGainQ * (1.0f / 32768.0f);
constexpr float kSmoothMs = 3.0f;                           // out.h
constexpr float kLimit = 0.25f, kKnee = 0.7f;               // main_out.h: -12 dBFS, linear to 70 % of it
constexpr uint32_t kTail = 4800;                            // silent this long: asleep

struct Inst {
  float v[P_COUNT];          // 0..127
  float tm[4], m[4];         // the matrix [L<-l, L<-r, R<-l, R<-r]: its target, and as it plays
  float ks;
  bool set, settled;         // m holds a target (else it starts at one, no glide); m is its target
  bool moved, pair;          // a new target is due; the voice is a real stereo pair
  bool worst;                // stress(): every path every sample
  uint32_t quiet;
  uint64_t next;             // the stream frame after the last block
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

inline float limit(float x, bool always) {
  float a = x < 0.0f ? -x : x;
  const float k = kKnee * kLimit;
  if (a <= k && !always) return x;
  a = k + (kLimit - k) * tanhf((a - k) / (kLimit - k));
  return x < 0.0f ? -a : a;
}

void* make(const exb_make* m) {
  Inst* x = (Inst*)exb_alloc(sizeof(Inst));
  if (!x) return nullptr;
  new (x) Inst();
  x->v[P_LEV] = 100.0f, x->v[P_PAN] = x->v[P_WID] = 64.0f;
  x->ks = 1.0f - expf(-1.0f / (kSmoothMs * 0.001f * (float)m->rate));
  x->moved = true;
  return x;
}

int process(void* inst, const exb_block* b) {
  Inst& x = *(Inst*)inst;
  const uint32_t n = b->frames;
  for (uint32_t i = 0; i < b->n_events; ++i) {
    const exb_event& e = b->events[i];
    if (e.type == EXB_EV_PARAM && e.a < P_COUNT) {
      const float v = (float)e.b * (1.0f / kStep);
      x.v[e.a] = v > 127.0f ? 127.0f : v, x.moved = true;
    } else if (e.type == EXB_EV_RESET) {
      x.set = x.pair = false, x.moved = true;
    }
  }
  if (b->frame != x.next) x.set = false;                  // not called for a while: nothing to glide from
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

  float *trk = b->out[0], *ol = b->out[1], *orr = b->out[2], *feed = b->out[3];
  const float lv = x.v[P_LEV] * (1.0f / 100.0f);
  for (uint32_t i = 0; i < n; ++i) {
    if (!x.settled || x.worst) {
      bool at = true;
      for (int k = 0; k < 4; ++k) {
        const float d = x.tm[k] - x.m[k];
        x.m[k] = fabsf(d) < 1e-5f ? x.tm[k] : x.m[k] + d * x.ks;
        at = at && x.m[k] == x.tm[k];
      }
      x.settled = at;
    }
    const float p = l[i] * kGain, q = r[i] * kGain, mono = (p + q) * 0.5f;
    trk[i] = limit(mono, x.worst);
    ol[i] = x.m[0] * p + x.m[1] * q, orr[i] = x.m[2] * p + x.m[3] * q;
    feed[i] = mono * lv;
  }
  x.quiet = sounds ? 0 : x.quiet < kTail ? x.quiet + n : x.quiet;
  return x.quiet < kTail;
}

// The worst state (Q32): PAN off the centre with its law worked out every block, the matrix gliding, the limit's knee on
// every sample
void stress(void* inst) {
  Inst& x = *(Inst*)inst;
  x.v[P_LEV] = 127.0f, x.v[P_PAN] = 90.0f, x.v[P_WID] = 100.0f;
  x.worst = x.moved = true;
}

const exb_render kRender = {EXB_IF, nullptr, make, process, stress, nullptr};

}  // namespace

EXB_DESC = {.name = "TRACK OUT", .version = 1, .kind = EXB_KIND_RENDER, .in_count = 2, .out_count = 4, .queue = 32,
            .inst_bytes = sizeof(Inst) + 64};
EXB_PORTS = {{"IN L", 0}, {"IN R", EXB_PORT_PAIR}, {"TRK", 0}, {"OUT L", 0}, {"OUT R", EXB_PORT_PAIR}, {"FEED", 0}};
EXB_PARAMS = {{.name = "LEV", .def = 100 * kStep, .mod = EXB_MOD_CONT, .lo = 0, .hi = 127 * kStep},
              {.name = "PAN", .def = 64 * kStep, .mod = EXB_MOD_CONT, .lo = 0, .hi = 127 * kStep},
              {.name = "WID", .def = 64 * kStep, .mod = EXB_MOD_CONT, .lo = 0, .hi = 127 * kStep}};
EXB_ENTRY { return &kRender; }
