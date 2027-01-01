// SPDX-License-Identifier: GPL-3.0-or-later
// services/master/master_svc.cpp - MASTER: the master FX on the POST return (port plan WP4.1). The chains are upstream's
// ins::Engine (core/fx/insert.h) and the limiter its fx::Limiter (core/fx/limiter.h, sidecar-firmware ace19d7), both
// unchanged; this file replaces core/fx/master.cpp's render() and pi/engine/masterfx_pi.cpp's Process() and Stems(). Built
// three times (services/Makefile), so a kit is charged only for what it uses:
//   MASTER      the INSERT TYPEs
//   MASTER AMP  and AMP (at most two captures playing: two slots, or one L/R pair)
//   MASTER FX   and AMP and the send FX's TYPEs, each with its MIX
//
// Four slots in a row (chains M1, M2), each chain's SIDECHAIN, the second's POST EQ, LEV. What is on POST goes through them;
// what is on PRE is moved onto POST, raised to keep its level in the Rytm's mix; SRC MIX adds the Rytm's stems that are off
// ROUTE TO MAIN, panned as the Rytm reports them. The limiter is last, in before the chain or the stems come in and out
// after them, so nothing meets a hard clip. With no chain, no SRC MIX and the fades done, all four channels pass untouched.
//
// Upstream hands the chain to another core and back, 96 frames later; here it runs in the block, so its only delay is the
// limiter's 48 frames of lookahead (the header's latency).
//
// Inputs: POST L/R, PRE L/R (outputs in the same order, so the runtime's INSERT flag lines up), STEM 1..8 (the Rytm's
// BD SD RS/CP BT LT MT/HT CH/OH CY/CB), KEY 1, KEY 2 (the chains' sidechains; a TRIG's note says which: 0 M1, 1 M2).
// Parameters: per slot TYPE P1..P4 MIX PAIR (PAIR: AMP there is one capture a side), then the EQ, the two sidechains, and:
enum { kSlotStep = 7, kEq = 28, kSc1 = 32, kSc2 = 41, kByp = 50, kSrc, kLev, kTrim, kPan, kOffMain = kPan + 8, kKnown };
// BYP 1 the chain out, SRC 1 MIX, LEV 100 unity, TRIM the stems' cut in dB, and the Rytm's report 50: PAN 1..8, OFF MAIN (a
// bit a stem) and KNOWN (0: no report yet, every stem is summed, centred).
#include "chain.h"
#include "fx/limiter.h"
#include "meters.h"
#include "tap.h"
#ifdef SVC_SENDS
#include "clock.h"
#endif

namespace {

// core/fx/master.h and pi/engine/masterfx_pi.h
constexpr float kOutLimit = 16.0f, kLevUnity = 100.0f;
constexpr float kPreOnPost = 2.786f, kStemOnPost = 3.508f, kStemHotTrim = 0.9067f;
constexpr int kFadeFrames = 480, kGainFrames = 512, kLimFade = 240, kStems = 8;

struct Inst {
  fxs::Chains<2> c;
  fxs::Quiet quiet;
#ifdef SVC_SENDS
  fxs::Clock clock;
#endif
  core::fx::Limiter lim;
  uint32_t trigs[2];
  uint8_t byp, src, lev, trim, off_main, known, pan[kStems];
  float lev_g;                       // LEV as it plays
  float wet, stem, lim_in;           // the chain's, the stems' and the limiter's share, 0..1
  int look;                          // frames in the limiter's delay (not 0: it runs)
  float gain[kStems][2], trim_g;
  int trim_of;
  bool gains;                        // gain[] is set
  meters::Peaks peaks;               // into the chain and out of it, the louder side; what the limiter took off, 1 all
  tap::Tap tap;                      // for the web page's spectrum: POST as it goes out
};

inline float limit(float x, float lim) {   // core/fx/out_mix.h Mixer::Limit
  float a = x < 0 ? -x : x, k = 0.7f * lim;
  if (a <= k) return x;
  a = k + (lim - k) * tanhf((a - k) / (lim - k));
  return x < 0 ? -a : a;
}

void* make(const exb_make* m) {
  if (m->rate != 48000) return nullptr;
  Inst* x = (Inst*)exb_alloc(sizeof(Inst));
  if (!x) return nullptr;
  new (x) Inst();
  if (!x->c.init()) return nullptr;
  x->lev = 100, x->trim = 6, x->lev_g = 1.0f, x->trim_g = 1.0f, x->trim_of = -1;
  for (int v = 0; v < kStems; ++v) x->pan[v] = 64;
  return x;
}

void param(Inst& x, int j, uint32_t v) {
  if (j < kEq) {
    const int i = j / kSlotStep, q = j % kSlotStep;
    if (q < 6) x.c.slot(i / 2, i % 2, q, v);
    else x.c.pair[i] = v != 0;
  } else if (j < kSc1) x.c.eq(1, j - kEq, v);
  else if (j < kSc2) x.c.sc(0, j - kSc1, v);
  else if (j < kByp) x.c.sc(1, j - kSc2, v);
  else if (j == kByp) x.byp = v != 0;
  else if (j == kSrc) x.src = v != 0;
  else if (j == kLev) x.lev = fxs::knob(v);
  else if (j == kTrim) x.trim = (uint8_t)(v > 24 ? 24 : v);
  else if (j < kOffMain) x.pan[j - kPan] = fxs::knob(v);
  else if (j == kOffMain) x.off_main = (uint8_t)v;
  else if (j == kKnown) x.known = v != 0;
}

bool on(const Inst& x) {             // master::on
  for (int c = 0; c < 2; ++c)
    if (x.c.k.type[c][0] || x.c.k.type[c][1] || fxs::ins::peq_set(x.c.k, c) || x.c.k.scmode[c]) return true;
  return false;
}

// master::render: y through the chains and LEV
void render(Inst& x, float (*y)[2], int n, const float* key1_end, const float* key2_end) {
  if (x.peaks.on()) x.peaks.add(0, y[0], 2 * (uint32_t)n, 1.0f);
  for (int c = 0; c < 2; ++c) {
    x.c.h.key_end = c ? key2_end : key1_end, x.c.h.trigs = x.trigs[c];
    if (x.c.e.Active(c, x.c.k)) x.c.e.ProcessStereo(c, y, n, x.c.k);
  }
  const float t = (float)x.lev * (1.0f / kLevUnity), g0 = x.lev_g;
  float g1 = g0 + (t - g0) * ((float)n / ((float)n + 144.0f));
  if (fabsf(g1 - t) < 1e-4f) g1 = t;
  x.lev_g = g1;
  const float dg = (g1 - g0) / (float)n;
  float g = g0;
  for (int i = 0; i < n; ++i) {
    g += dg;
    y[i][0] = limit(y[i][0] * g, kOutLimit), y[i][1] = limit(y[i][1] * g, kOutLimit);
  }
  if (x.peaks.on()) x.peaks.add(1, y[0], 2 * (uint32_t)n, 1.0f);
}

// masterfx_pi's Target: a stem's gains on L and R, the Rytm's linear pan split; 0 while it is still on main
void target(const Inst& x, int v, float* t) {
  const float trim = (v == 5 || v == 6 ? kStemHotTrim : 1.0f) * x.trim_g;
  if (!x.known) {
    t[0] = t[1] = trim;
  } else if (!((x.off_main >> v) & 1)) {
    t[0] = t[1] = 0.0f;
  } else {
    const int p = x.pan[v];
    const float r = p <= 64 ? (float)p / 64.0f : 1.0f + (float)(p - 64) / 63.0f;
    t[0] = (2.0f - r) * trim, t[1] = r * trim;
  }
}

constexpr int kPiece = 64;

// masterfx_pi's Stems: the panned sum of n <= kPiece frames
void stems(Inst& x, const float* const* in, uint32_t at, int n, float (*o)[2]) {
  if (x.trim != x.trim_of) {
    x.trim_of = x.trim;
    x.trim_g = x.trim ? powf(10.0f, (float)(-10 * x.trim_of) / 200.0f) : 1.0f;
  }
  const float most = 2.0f / (float)kGainFrames * (float)n;
  for (int i = 0; i < n; ++i) o[i][0] = o[i][1] = 0.0f;
  for (int v = 0; v < kStems; ++v) {
    float t[2], g[2], d[2];
    target(x, v, t);
    for (int c = 0; c < 2; ++c) {
      if (!x.gains) x.gain[v][c] = t[c];
      g[c] = x.gain[v][c];
      float m = t[c] - g[c];
      m = m > most ? most : m < -most ? -most : m;
      x.gain[v][c] = g[c] + m, d[c] = m / (float)n;
    }
    const float* s = in[v] + at;
    for (int i = 0; i < n; ++i) {
      g[0] += d[0], g[1] += d[1];
      o[i][0] += s[i] * g[0], o[i][1] += s[i] * g[1];
    }
  }
  x.gains = true;
}

inline float toward(float v, float t, float step) {
  v += t > v ? step : t < v ? -step : 0.0f;
  return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

// masterfx_pi's Process over n <= kPiece frames
void piece(Inst& x, const exb_block* b, uint32_t at, int n) {
  const float *il = b->in[0] + at, *ir = b->in[1] + at, *pl = b->in[2] + at, *pr = b->in[3] + at;
  float *ol = b->out[0] + at, *or_ = b->out[1] + at, *ql = b->out[2] + at, *qr = b->out[3] + at;
  memcpy(ol, il, sizeof(float) * (size_t)n), memcpy(or_, ir, sizeof(float) * (size_t)n);
  memcpy(ql, pl, sizeof(float) * (size_t)n), memcpy(qr, pr, sizeof(float) * (size_t)n);
  const bool set = on(x), chain = set && !x.byp, mix = x.src != 0;
  const bool lim = mix || chain || x.stem > 0.0f || x.wet > 0.0f;
  bool run = set || x.wet > 0.0f;
  for (int c = 0; c < 2 && !run; ++c) run = x.c.e.Active(c, x.c.k);   // (a TYPE taken off fades out inside the chain)
  const bool st = mix || x.stem > 0.0f;
  if (!lim && x.lim_in <= 0.0f && x.look) x.look = 0, x.lim.Reset();
  const bool in = x.lim_in >= 1.0f;
  float l[kPiece], r[kPiece], y[kPiece][2];
  memcpy(l, il, sizeof(float) * (size_t)n), memcpy(r, ir, sizeof(float) * (size_t)n);
  if (st) {
    const float t = mix && in ? 1.0f : 0.0f;
    stems(x, b->in + 4, at, n, y);
    for (int i = 0; i < n; ++i) {
      x.stem = toward(x.stem, t, 1.0f / kFadeFrames);
      l[i] += y[i][0] * kStemOnPost * x.stem, r[i] += y[i][1] * kStemOnPost * x.stem;
    }
  } else {
    x.gains = false;
  }
  if (run) {
    const float t = chain && in ? 1.0f : 0.0f;
    for (int i = 0; i < n; ++i) y[i][0] = l[i] + kPreOnPost * pl[i], y[i][1] = r[i] + kPreOnPost * pr[i];
    render(x, y, n, b->in[12] + at + n, b->in[13] + at + n);
    for (int i = 0; i < n; ++i) {
      const float w = x.wet = toward(x.wet, t, 1.0f / kFadeFrames), d = 1.0f - w;
      if (w > 0.0f) {
        l[i] = l[i] * d + y[i][0] * w, r[i] = r[i] * d + y[i][1] * w;
        ql[i] = pl[i] * d, qr[i] = pr[i] * d;
      }
    }
  }
  if (!lim && x.lim_in <= 0.0f) return;
  for (int i = 0; i < n; ++i) {      // the fade: the direct signal against the same kLook later
    float p = l[i], q = r[i];
    x.lim.Frame(p, q);
    if (x.look < core::fx::Limiter::kLook) ++x.look;
    else x.lim_in = toward(x.lim_in, lim ? 1.0f : 0.0f, 1.0f / kLimFade);
    if (x.lim_in > 0.0f) {
      const float u = x.lim_in, d = 1.0f - u;
      ol[i] = l[i] * d + p * u, or_[i] = r[i] * d + q * u;
    }
  }
}

int process(void* inst, const exb_block* b) {
  Inst& x = *(Inst*)inst;
  fxs::enter(&x.c.h);
  for (uint32_t i = 0; i < b->n_events; ++i) {
    const exb_event& e = b->events[i];
    if (e.type == EXB_EV_MSG) {
      if (e.n == 2) x.peaks.p[2] = 1.0f - x.lim.TakeLow();
      if (x.peaks.asked(e) || x.tap.asked(e)) continue;
      x.c.msg((const uint8_t*)e.data, (int)e.n);
#ifdef SVC_SENDS
      if (e.n == 1 && *(const uint8_t*)e.data == 1) ++x.c.sends.kill;
#endif
    } else if (e.type == EXB_EV_RESET) {
      x.c.reset();
      x.wet = x.stem = x.lim_in = 0.0f, x.look = 0, x.gains = false;
      x.lim.Reset();
    } else if (e.type == EXB_EV_PARAM) {
      param(x, e.a, e.b);
    }
  }
#ifdef SVC_SENDS
  x.c.sends.clock = x.clock.word(b->frame, b->frames);
#endif
  const uint32_t n = b->frames;
  x.peaks.block(n);
  bool sounds = false;
  for (int p = 0; p < (x.src ? 12 : 4); ++p) sounds = sounds || !fxs::Quiet::silent(b->in[p], n);
  x.c.begin();
  fxs::pieces(b, [&](uint32_t note) { ++x.trigs[note & 1]; }, [&](uint32_t at, uint32_t left) {
    while (left) {
      const int m = left < (uint32_t)kPiece ? (int)left : kPiece;
      piece(x, b, at, m);
      at += (uint32_t)m, left -= (uint32_t)m;
    }
  });
  for (int p = 0; p < 4; ++p) sounds = sounds || !fxs::Quiet::silent(b->out[p], n);
  if (x.tap.left) {
    const float *l = b->out[0], *r = b->out[1];
    x.tap.add(b->frame, n, [&](uint32_t i) { return 0.5f * (l[i] + r[i]); });
    x.tap.block(n);
  }
  const bool work = x.c.end((int)n);
  return x.quiet.live(sounds || work, n);
}

// The worst state (Q32; tests/refs/stress_fx.py finds the dearest TYPEs): four slots, both sidechains, both EQs, SRC MIX and
// the limiter in
void stress(void* inst) {
  Inst& x = *(Inst*)inst;
#if defined(SVC_SENDS)
  x.c.stress_chain(0, fxs::ins::kAmp, fxs::ins::kAmp), x.c.stress_chain(1, fxs::ins::kMCloud, fxs::ins::kMCloud);
#elif defined(SVC_AMP)
  x.c.stress_chain(0, fxs::ins::kAmp, fxs::ins::kAmp), x.c.stress_chain(1, fxs::ins::kSat, fxs::ins::kSat);
#else
  x.c.stress_chain(0, fxs::ins::kSat, fxs::ins::kSat), x.c.stress_chain(1, fxs::ins::kSat, fxs::ins::kSat);
#endif
  for (int j = 0; j < fxs::ins::kEqParams; ++j) x.c.k.peq[0][j] = 0;   // (only M2 has the EQ)
  x.src = 1;
}

int view(void* inst, int id, struct exb_view* v) { return ((const Inst*)inst)->tap.view(id, v); }

const exb_render kRender = {EXB_IF, nullptr, make, process, stress, view};
#ifdef SVC_SENDS
constexpr uint32_t kBytes = sizeof(Inst) + 2 * sizeof(core::fx::SendFx) + 256;
#else
constexpr uint32_t kBytes = sizeof(Inst) + 64;
#endif

}  // namespace

#define FX_MSLOT(p) FX_SLOT(p), FX_STEP(p " PAIR", 0, 1)
EXB_DESC = {.name = SVC_NAME, .version = 1, .kind = EXB_KIND_RENDER, .in_count = 14, .out_count = 4, .queue = 128,
            .inst_bytes = kBytes, .latency = core::fx::Limiter::kLook};
EXB_PORTS = {{"POST L", 0}, {"POST R", EXB_PORT_PAIR}, {"PRE L", 0}, {"PRE R", EXB_PORT_PAIR},
             {"STEM 1", 0}, {"STEM 2", 0}, {"STEM 3", 0}, {"STEM 4", 0}, {"STEM 5", 0}, {"STEM 6", 0}, {"STEM 7", 0}, {"STEM 8", 0},
             {"KEY 1", 0}, {"KEY 2", 0},
             {"POST L", 0}, {"POST R", EXB_PORT_PAIR}, {"PRE L", 0}, {"PRE R", EXB_PORT_PAIR}};
EXB_PARAMS = {FX_MSLOT("1"), FX_MSLOT("2"), FX_MSLOT("3"), FX_MSLOT("4"), FX_EQ(""), FX_SC("K1"), FX_SC("K2"),
              FX_STEP("BYP", 0, 1), FX_STEP("SRC", 0, 1), FX_P("LEV", 100, EXB_MOD_CONT),
              {.name = "TRIM", .def = 6, .mod = EXB_MOD_CONT, .lo = 0, .hi = 24},
              FX_P("PAN 1", 64, EXB_MOD_CONT), FX_P("PAN 2", 64, EXB_MOD_CONT), FX_P("PAN 3", 64, EXB_MOD_CONT), FX_P("PAN 4", 64, EXB_MOD_CONT),
              FX_P("PAN 5", 64, EXB_MOD_CONT), FX_P("PAN 6", 64, EXB_MOD_CONT), FX_P("PAN 7", 64, EXB_MOD_CONT), FX_P("PAN 8", 64, EXB_MOD_CONT),
              {.name = "OFF MAIN", .def = 0, .mod = EXB_MOD_OFF, .lo = 0, .hi = 255}, FX_STEP("KNOWN", 0, 1)};
EXB_ENTRY { return &kRender; }
