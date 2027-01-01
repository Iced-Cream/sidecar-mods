// SPDX-License-Identifier: GPL-3.0-or-later
// services/sendfx/sendfx_svc.cpp - SEND FX: one FX slot (port plan WP4.1): upstream's fx::SendFx (core/fx/send_fx.h,
// sidecar-firmware ace19d7, unchanged) with the return's insert chain, upstream's bus B1 / B2 (core/fx/insert.h), in it.
// Replaces the Pi's sendfx_pi around them. Built twice (services/Makefile):
//   SEND FX      the return's insert slots take the INSERT TYPEs (no AMP, as upstream's buses)
//   SEND FX INS  they take the send TYPEs too (SVC_SENDS): asked for only where the kit has one there
//
// Inputs: IN, the send bus (the box return service's, mono); STEMS, the plain sum of the eight stems, which STUTTER alone
// plays; KEY, the return chain's sidechain; USER L and R, the return of the plugin a user slot plays (TYPE 64..67, UFX1..UFX4):
// an instance of its own, which has the send bus and this slot's P2..P5 from the box. Outputs: the PRE pair and the POST pair, one of them silent by ROUTE (a change
// crosses over in 8 ms), each through upstream's soft limits (-6 dBFS PRE, -12 dBFS POST; STUTTER, an insert, past them).
// Upstream limits the two FX together, here each has its own.
//
// Nothing is delayed (latency 0), and a return keeps its send's polarity and time: in phase on PRE as in 0.5.3.
// Parameters: 0 TYPE (upstream's ids: 1 CHORUS 2 COMB 5 SPACE 6 RINGS 8 CLOUD 15 STUTTER 16 CRUSH 17 RINGMOD 18 HALO, 64..67
// the user slots; another one is silent), 1 ROUTE (0..63 PRE, 64..127 POST), 2..5 P2..P5, 6 BASE 7 WIDTH 8 LOW 9 HIGH (the return's EQ), then
// the return's insert slots and sidechain, numbered as chain.h's without the EQ, then 31 and 32: what Modulation moves the
// return's HPF and LPF by, 127 nothing (BASE and WIDTH are both of them at once, upstream's B1:E1 and B1:E2 one). One STUTTER at a time is the box's to keep.
// All Sound Off is the one-byte message 01. SPACE and STUTTER take their clock from the runtime's.
#include "chain.h"
#include "clock.h"
#include "fx/send_fx.h"
#include "meters.h"
#include "tap.h"

namespace {

namespace fx = core::fx;
enum { kType = 0, kRoute = 1, kBase = 6, kWidth, kLow, kHigh, kSlots = 10, kSc = kSlots + fxs::kEqAt, kMoved = kSc + 9, kStill = 127 };

struct Inst {
  fxs::Chains<1> c;
  fxs::Quiet quiet;
  fxs::Clock clock;
  fx::SendFx* f;
  fx::Control k;               // slot 0's knobs, kill and clock; its sends stay 0: the bus comes in mixed
  uint8_t base, width;
  int moved[2];                // of the return's HPF and LPF, in steps
  meters::Peaks peaks;         // of the return's pairs
  tap::Tap tap;                // for the web page's spectrum: the return, wherever it goes; of POST, that pair
};

// the return through the chain, where upstream's bus_hook has it: before the TYPE fade, the ROUTE and the limits
void bus(fxs::Host* h, float (*y)[2], int n) {
  Inst& x = *(Inst*)h->self;
  if (x.c.e.Active(0, x.c.k)) x.c.e.ProcessStereo(0, y, n, x.c.k);
}

void base_width(Inst& x) {     // insert.cpp set_eq_bw, and eq_mod_offset on what it gives
  const int k[2] = {x.base, x.base + x.width >= 127 ? 0 : 127 - x.base - x.width};
  for (int j = 0; j < 2; ++j) {
    const int v = k[j] + x.moved[j];
    x.c.eq(0, j, (uint32_t)(v < 0 ? 0 : v));
  }
}

void* make(const exb_make* m) {
  if (m->rate != 48000) return nullptr;
  Inst* x = (Inst*)exb_alloc(sizeof(Inst));
  void* f = exb_alloc(sizeof(fx::SendFx));
  if (!x || !f) return nullptr;
  new (x) Inst();
  if (!x->c.init()) return nullptr;
  x->f = new (f) fx::SendFx(48000.0f);
  memset((void*)&x->k, 0, sizeof x->k);
  for (int j = 2; j < fx::kKnobs; ++j) x->k.knob[0][j] = 64;
  x->width = 127;
  x->c.h.bus = bus, x->c.h.self = x;
  return x;
}

void kill(Inst& x) {
  ++x.k.kill;
#ifdef SVC_SENDS
  ++x.c.sends.kill;
#endif
}

void param(Inst& x, int j, uint32_t v) {
  if (j < kBase) x.k.knob[0][j] = fxs::knob(v);
  else if (j == kBase) x.base = fxs::knob(v), base_width(x);
  else if (j == kWidth) x.width = fxs::knob(v), base_width(x);
  else if (j < kSlots) x.c.eq(0, j - kBase, v);
  else if (j < kSc) x.c.set(0, j - kSlots, v);
  else if (j < kMoved) x.c.sc(0, j - kSc, v);
  else if (j < kMoved + 2) x.moved[j - kMoved] = (int)(v > 254 ? 254 : v) - kStill, base_width(x);
}

int process(void* inst, const exb_block* b) {
  Inst& x = *(Inst*)inst;
  fxs::enter(&x.c.h);
  for (uint32_t i = 0; i < b->n_events; ++i) {
    const exb_event& e = b->events[i];
    if (e.type == EXB_EV_MSG) {
      if (x.peaks.asked(e) || x.tap.asked(e)) continue;
      if (e.n == 1 && *(const uint8_t*)e.data == 1) kill(x);
    } else if (e.type == EXB_EV_RESET) {
      kill(x);                 // (5.9 MB: upstream's own way to clear it, a little a block)
      x.c.reset();
    } else if (e.type == EXB_EV_PARAM) {
      param(x, e.a, e.b);
    }
  }
  const uint32_t word = x.clock.word(b->frame, b->frames);
  x.k.clock = word;
#ifdef SVC_SENDS
  x.c.sends.clock = word;
#endif
  const uint32_t n = b->frames;
  const bool stutter = x.k.knob[0][kType] == fx::kStutter;
  bool sounds = stutter || !fxs::Quiet::silent(b->in[0], n);
  if (x.k.knob[0][kType] >= fx::kFirstUser) sounds = sounds || !fxs::Quiet::silent(b->in[3], n) || !fxs::Quiet::silent(b->in[4], n);
  fxs::pieces(b, [&](uint32_t) { ++x.c.h.trigs; }, [&](uint32_t at, uint32_t left) {
    while (left) {
      const int m = left < (uint32_t)fx::SendFx::kMaxFrames ? (int)left : fx::SendFx::kMaxFrames;
      float stems[fx::SendFx::kMaxFrames][fx::kStems], send[fx::SendFx::kMaxFrames][3];
      float pre[fx::SendFx::kMaxFrames][2], post[fx::SendFx::kMaxFrames][2];
      memset(stems, 0, sizeof stems[0] * (size_t)m);
      for (int i = 0; i < m; ++i) stems[i][0] = b->in[1][at + i], send[i][0] = b->in[0][at + i], send[i][1] = send[i][2] = 0.0f;
      x.c.h.key_end = b->in[2] + at + m;
      x.c.h.user[0] = b->in[3] + at, x.c.h.user[1] = b->in[4] + at;
      x.f->Process(stems, m, pre, x.k, post, nullptr, send);
      for (int i = 0; i < m; ++i)
        b->out[0][at + i] = pre[i][0], b->out[1][at + i] = pre[i][1], b->out[2][at + i] = post[i][0], b->out[3][at + i] = post[i][1];
      at += (uint32_t)m, left -= (uint32_t)m;
    }
  });
  for (int p = 0; p < 4; ++p) sounds = sounds || !fxs::Quiet::silent(b->out[p], n);
  if (x.peaks.on()) {
    for (int p = 0; p < 4; ++p) x.peaks.add(p & 1, b->out[p], n, 1.0f);
    x.peaks.block(n);
  }
  if (x.tap.left) {
    const float *pl = b->out[0], *pr = b->out[1], *ql = b->out[2], *qr = b->out[3];
    if (x.tap.on(tap::kPost)) x.tap.add(b->frame, n, [&](uint32_t i) { return 0.5f * (ql[i] + qr[i]); });
    else x.tap.add(b->frame, n, [&](uint32_t i) { return 0.5f * (pl[i] + pr[i] + ql[i] + qr[i]); });
    x.tap.block(n);
  }
  return x.quiet.live(sounds, n);
}

// The worst state (Q32; tests/refs/stress_fx.py finds the dearest TYPEs): the effect, both of the return's slots, DUCK with
// its key band and the EQ
void stress(void* inst) {
  Inst& x = *(Inst*)inst;
  x.k.knob[0][kType] = fx::kCloudSeed;
  for (int j = 2; j < fx::kKnobs; ++j) x.k.knob[0][j] = 100;
#ifdef SVC_SENDS
  x.c.stress_chain(0, fxs::ins::kMCloud, fxs::ins::kMCloud);
#else
  x.c.stress_chain(0, fxs::ins::kSat, fxs::ins::kSat);
#endif
}

int view(void* inst, int id, struct exb_view* v) { return ((const Inst*)inst)->tap.view(id, v); }

const exb_render kRender = {EXB_IF, nullptr, make, process, stress, view};
#ifdef SVC_SENDS
constexpr uint32_t kBytes = sizeof(Inst) + 2 * sizeof(fx::SendFx) + 256;
#else
constexpr uint32_t kBytes = sizeof(Inst) + sizeof(fx::SendFx) + 128;
#endif

}  // namespace

EXB_DESC = {.name = SVC_NAME, .version = 1, .kind = EXB_KIND_RENDER, .in_count = 5, .out_count = 4, .queue = 128,
            .inst_bytes = kBytes};
EXB_PORTS = {{"IN", 0}, {"STEMS", 0}, {"KEY", 0}, {"USER L", 0}, {"USER R", EXB_PORT_PAIR}, {"PRE L", 0}, {"PRE R", EXB_PORT_PAIR}, {"POST L", 0}, {"POST R", EXB_PORT_PAIR}};
EXB_PARAMS = {FX_STEP("TYPE", 0, 67), FX_P("ROUTE", 0, EXB_MOD_CONT), FX_P("P2", 64, EXB_MOD_CONT), FX_P("P3", 64, EXB_MOD_CONT),
              FX_P("P4", 64, EXB_MOD_CONT), FX_P("P5", 64, EXB_MOD_CONT), FX_P("BASE", 0, EXB_MOD_CONT), FX_P("WIDTH", 127, EXB_MOD_CONT),
              FX_P("LOW", 64, EXB_MOD_CONT), FX_P("HIGH", 64, EXB_MOD_CONT), FX_SLOT("A"), FX_SLOT("B"), FX_SC("SC"),
              {.name = "HPF BY", .def = kStill, .mod = EXB_MOD_CONT, .lo = 0, .hi = 254},
              {.name = "LPF BY", .def = kStill, .mod = EXB_MOD_CONT, .lo = 0, .hi = 254}};
EXB_ENTRY { return &kRender; }
