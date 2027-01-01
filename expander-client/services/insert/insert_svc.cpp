// SPDX-License-Identifier: GPL-3.0-or-later
// services/insert/insert_svc.cpp - INSERT: one track's insert chain (port plan WP4.1; D1 e and g: one insert request a
// track). The DSP is upstream's ins::Engine (core/fx/insert.h, sidecar-firmware ace19d7, unchanged); this file replaces
// core/fx/insert.cpp's voice_out() and bus3(). Built three times (services/Makefile):
//   INSERT      a voice's chain, every TYPE but AMP
//   INSERT AMP  the same with AMP (SVC_AMP): asked for only where the kit or pattern has an AMP, so only that track is
//               charged for it. AMP on an INSERT is dry
//   INSERT BUS  a bus's chain, upstream's B3 (SVC_BUS, SVC_SENDS): stereo, with the send FX's TYPEs, no AMP. Its LIMIT is upstream's
//               bus3() soft limit, by the pair it returns to: 1 PRE (-6 dBFS), 2 POST (-12), 0 none
//
// Inputs: IN L/R, the machine's row as rendered (upstream's kVoiceGain, 0.35, comes after the chain); KEY, the sidechain's source (chain.h, shim/fx/
// sidechain.h). Outputs line up with the inputs, so the runtime's INSERT flag passes the voice on when this stops.
// OUT ST as on the machine services: 1 runs the chain in stereo, 0 on L with R = L.
//
// While the chain has nothing to do the voice passes untouched, but a bus then plays nothing once it has a LIMIT: its input is
// no more than the voices' sends, which upstream returns only through a chain. Else it ends in upstream's soft limiter (linear to 0.8, a
// tanh knee to 0.98 of full scale); upstream then rounds to its int16 row, this keeps the float.
#include "chain.h"
#ifdef SVC_SENDS
#include "clock.h"
#endif
#ifdef SVC_BUS
#include "meters.h"
#include "tap.h"
#endif

namespace {

constexpr int kOutSt = fxs::kChainParams;

inline float knee(float y) {
  const float knee = 0.8f, ceil_ = 0.98f;
  float a = y < 0 ? -y : y;
  if (a > knee) {
    a = knee + (ceil_ - knee) * tanhf((a - knee) / (ceil_ - knee));
    y = y < 0 ? -a : a;
  }
  return y * 32767.0f * (1.0f / 32768.0f);
}

struct Inst {
  fxs::Chains<1> c;
  fxs::Quiet quiet;
#ifdef SVC_SENDS
  fxs::Clock clock;
#endif
  bool stereo;
#ifdef SVC_BUS
  float limit;                // 0 none
  meters::Peaks peaks;        // of what the voices send into the bus, upstream's meter of B3
  tap::Tap tap;               // for the web page's spectrum: the chain's output, before LIMIT; of POST, after it
#endif
};

void* make(const exb_make* m) {
  if (m->rate != 48000) return nullptr;
  Inst* x = (Inst*)exb_alloc(sizeof(Inst));
  if (!x) return nullptr;
  new (x) Inst();
  if (!x->c.init()) return nullptr;
#ifdef SVC_BUS
  x->stereo = true;
#endif
  return x;
}

int process(void* inst, const exb_block* b) {
  Inst& x = *(Inst*)inst;
  fxs::enter(&x.c.h);
  for (uint32_t i = 0; i < b->n_events; ++i) {
    const exb_event& e = b->events[i];
    if (e.type == EXB_EV_MSG) {
#ifdef SVC_BUS
      if (x.peaks.asked(e) || x.tap.asked(e)) continue;
#endif
      x.c.msg((const uint8_t*)e.data, (int)e.n);
#ifdef SVC_SENDS
      if (e.n == 1 && *(const uint8_t*)e.data == 1) ++x.c.sends.kill;
#endif
    } else if (e.type == EXB_EV_RESET) {
      x.c.reset();
    } else if (e.type == EXB_EV_PARAM) {
      if (e.a < fxs::kChainParams) x.c.set(0, e.a, e.b);
#ifndef SVC_BUS
      else if (e.a == kOutSt) x.stereo = e.b != 0;
#else
      else if (e.a == kOutSt) x.limit = e.b == 1 ? core::fx::kLimitFx : e.b ? core::fx::kLimitMain : 0.0f;
#endif
    }
  }
#ifdef SVC_SENDS
  x.c.sends.clock = x.clock.word(b->frame, b->frames);
#endif
  const uint32_t n = b->frames;
#ifdef SVC_BUS
  if (x.peaks.on()) {
    for (int k = 0; k < 2; ++k) x.peaks.add(k, b->in[k], n, 1.0f);
    x.peaks.block(n);
  }
#endif
  float *l = b->out[0], *r = b->out[1];
  memcpy(l, b->in[0], sizeof(float) * n);
  memcpy(r, b->in[x.stereo ? 1 : 0], sizeof(float) * n);
  bool sounds = !fxs::Quiet::silent(l, n) || !fxs::Quiet::silent(r, n);
  x.c.begin();
  if (!x.stereo) x.c.e.MarkMono(0);
  if (x.c.e.Active(0, x.c.k)) {
    fxs::pieces(b, [&](uint32_t) { ++x.c.h.trigs; }, [&](uint32_t at, uint32_t m) {
      x.c.h.key_end = b->in[2] + at + m;
      if (x.stereo) x.c.e.ProcessVoiceStereo(0, l + at, r + at, (int)m, x.c.k);
      else x.c.e.ProcessMono(0, l + at, (int)m, x.c.k);
    });
#ifndef SVC_BUS
    for (uint32_t i = 0; i < n; ++i) l[i] = knee(l[i]);
    if (x.stereo)
      for (uint32_t i = 0; i < n; ++i) r[i] = knee(r[i]);
#else
    if (x.tap.on(tap::kStrip)) x.tap.add(b->frame, n, [&](uint32_t i) { return 0.5f * (l[i] + r[i]); });
    for (uint32_t i = 0; x.limit > 0.0f && i < n; ++i)
      l[i] = core::fx::soft_limit(l[i], x.limit), r[i] = core::fx::soft_limit(r[i], x.limit);
#endif
    if (!x.stereo) memcpy(r, l, sizeof(float) * n);
    sounds = sounds || !fxs::Quiet::silent(l, n) || !fxs::Quiet::silent(r, n);
#ifdef SVC_BUS
  } else if (x.limit > 0.0f) {
    memset(l, 0, sizeof(float) * n), memset(r, 0, sizeof(float) * n);
#endif
  }
#ifdef SVC_BUS
  if (x.tap.left) {
    if (x.tap.on(tap::kPost)) x.tap.add(b->frame, n, [&](uint32_t i) { return 0.5f * (l[i] + r[i]); });
    x.tap.block(n);
  }
#endif
  const bool work = x.c.end((int)n);
  return x.quiet.live(sounds || work, n);
}

// The worst state (Q32; tests/refs/stress.py finds the dearest TYPE): both slots, DUCK with its key band, the POST EQ, in
// stereo
void stress(void* inst) {
  Inst& x = *(Inst*)inst;
  x.stereo = true;
#ifdef SVC_BUS
  x.limit = core::fx::kLimitMain;
#endif
#if defined(SVC_AMP)
  x.c.stress_chain(0, fxs::ins::kAmp, fxs::ins::kAmp);
#elif defined(SVC_SENDS)
  x.c.stress_chain(0, fxs::ins::kMCloud, fxs::ins::kMCloud);
#else
  x.c.stress_chain(0, fxs::ins::kSat, fxs::ins::kSat);
#endif
}

#ifdef SVC_BUS
int view(void* inst, int id, struct exb_view* v) { return ((const Inst*)inst)->tap.view(id, v); }
#else
constexpr auto view = nullptr;
#endif

const exb_render kRender = {EXB_IF, nullptr, make, process, stress, view};

#ifdef SVC_BUS
constexpr uint32_t kBytes = sizeof(Inst) + sizeof(core::fx::SendFx) + 256;
#else
constexpr uint32_t kBytes = sizeof(Inst) + 64;
#endif

}  // namespace

#ifdef SVC_BUS
#define SVC_VERSION 2
#else
#define SVC_VERSION 1
#endif
EXB_DESC = {.name = SVC_NAME, .version = SVC_VERSION, .kind = EXB_KIND_RENDER, .in_count = 3, .out_count = 2, .queue = 128,
            .inst_bytes = kBytes};
EXB_PORTS = {{"IN L", 0}, {"IN R", EXB_PORT_PAIR}, {"KEY", 0}, {"OUT L", 0}, {"OUT R", EXB_PORT_PAIR}};
EXB_PARAMS = {FX_SLOT("A"), FX_SLOT("B"), FX_EQ(""), FX_SC("SC"),
#ifdef SVC_BUS
              {.name = "LIMIT", .def = 0, .mod = EXB_MOD_OFF, .steps = 3, .lo = 0, .hi = 2}};
#else
              {.name = "OUT ST", .def = 0, .mod = EXB_MOD_OFF, .steps = 2, .lo = 0, .hi = 1}};
#endif
EXB_ENTRY { return &kRender; }
