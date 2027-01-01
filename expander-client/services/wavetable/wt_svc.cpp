// SPDX-License-Identifier: GPL-3.0-or-later
// services/wavetable/wt_svc.cpp - WAVETABLE as a render service (port plan WP1.1). Replaces, for this machine,
// sidecar-firmware ace19d7 core/wavetable/wavetable.cpp: begin's built-in tables, report / trig / note_off / silence /
// leave for one voice, and render_add, which is upstream's own, moved into the instance (its per-voice arrays become
// the instance's fields; the control core's mailbox to the render core becomes a plain hand-over, both sides being
// this instance now). The tables' maths is upstream's core/wavetable/tables.cpp, unchanged (upstream/core).
//
// Licence: the warps FORMANT QUANT BEND SQUEEZE RM and the filters LP / BP / HP 12 and 24 dB and LADDER (phase_warp,
// warp_pf, filter_targets, svf_tick, ladder_tick and their helpers) are derived from Vital by Matt Tytel
// (https://github.com/mtytel/vital, commit 636ca0e; Copyright 2013-2019 Matt Tytel), GPL-3.0-or-later, as upstream
// says; this file is GPL-3.0-or-later as a whole.
//
// Tables. The six built-ins (BASIC PWM VOCAL ORGAN FM SYNC, 64 frames each, about 11 MB) are generated once per loaded
// copy into the shared part (init), read only after, so every instance plays them without a copy. They are TBL rows
// A001..A006, as upstream's project template puts them. What a row really is LIBRARY says ('W' 'W' and 'W' 'T',
// ../library/library_svc.cpp): a built-in, nothing, or a card's table, whose levels it works out into a slot of its own
// sample pool (../library/tables.h) and which is read there with exb_pool_pcm, as floats. Until it has answered A001..A006 are
// the template's. As upstream: while a table loads the one before plays on (BASIC when there was none), and a trig waits
// for it, 250 ms at most.
//
// Parameters, as the Rytm's WAVETABLE page: P1 TBL P2 POS P3 WARP P4 AMT P5 UNI P6 SUB P7 CUT P8 RES P9 ATK P10 DEC
// P11 SUS P12 ENV P13 TBL B P14 POS B P15 MIX P16 FTYPE. FENV (the filter envelope's depth, upstream's console-only
// wt=fenv) is parameter 17, -1..1 as 0..16383 with 8192 none.
#include <initializer_list>
#include <new>
#include <math.h>
#include <string.h>

#include "svc.h"
#include "look.h"
#include "../../upstream/core/simd.h"
#include "../../upstream/core/wavetable/tables.h"

namespace {

using namespace core::wt;

constexpr int kPerVoice = 8, kUni = 7;   // wavetable.h
constexpr int kSine = 1024;
constexpr int kFenvParam = 17;
enum { kWOff, kWSync, kWPwm, kWFm, kWFormant, kWQuant, kWBend, kWSqueeze, kWRm, kWarps };
enum { kFDj, kFLp12, kFLp24, kFBp12, kFBp24, kFHp12, kFHp24, kFLadder, kFTypes };
constexpr int kSlots = 4;                // LIBRARY's tables: ids kBuiltins..
constexpr int kNoTable = kBuiltins + kSlots;   // sel / selb: none
constexpr int kCodes = 1024;
constexpr uint32_t kLate = 250 * 48;     // wavetable.h kLateMs
constexpr float kHeadAtkMs = 3.0f, kHeadRelMs = 15.0f;   // poly.h

inline int eng_zone(float p, int n) {   // machines.h
  int v = (int)p;
  v = v < 0 ? 0 : v > 127 ? 127 : v;
  int z = (v * n) >> 7;
  return z >= n ? n - 1 : z;
}
inline int code_of(float p1) {   // lib/srclib.h: the pool row a TBL value names (bank * 128 + row)
  if (!(p1 > 0)) return 0;
  int i = (int)p1;
  if (i > 127) return 127;
  int lo = (int)((p1 - (float)i) * 128.0f + 0.5f);
  return (lo > 127 ? 7 : lo >> 4) * 128 + i;
}
// What a pool row is: LIBRARY's 'W' 'T' kinds, and that it has not said
enum Kind : uint8_t { kSilent = 0, kBuiltin, kLoading, kCard, kFailed, kAsk };
struct RowIs { uint8_t kind, id; };

// ---- the shared part: the built-ins' frames, the sine
struct Shared {
  float sine[kSine + 1];
  float data[kBuiltins][(size_t)kBuiltinFrames * kFrameFloats];
};
struct InitScratch {   // init's work space, after the shared part (the wanted size covers it; read only after)
  float c[kSpec];
  float scratch[4 * kFrame];
};
const Shared* g_sh;    // set at make from exb_make::shared (one loaded copy: one shared part)

const void* init(void* mem) {   // wavetable.cpp begin's built-ins and sine
  Shared* sh = static_cast<Shared*>(mem);
  InitScratch* w = reinterpret_cast<InitScratch*>(static_cast<char*>(mem) + ((sizeof(Shared) + 63) & ~size_t(63)));
  for (int i = 0; i <= kSine; ++i) sh->sine[i] = sinf(2.0f * 3.14159265f * i / kSine);
  for (int b = 0; b < kBuiltins; ++b) {
    float* data = sh->data[b];
    float peak = 0;
    for (int f = 0; f < kBuiltinFrames; ++f) {
      builtin_frame(b, f, w->c, w->scratch);
      float* fr = data + (size_t)f * kFrameFloats;
      synth_frame(w->c, fr, w->scratch);
      float pk = frame_peak(fr);
      peak = pk > peak ? pk : peak;
    }
    float g = peak > 1e-6f ? 0.95f / peak : 1.0f;
    for (size_t i = 0; i < (size_t)kBuiltinFrames * kFrameFloats; ++i) data[i] *= g;
  }
  return sh;
}
constexpr uint32_t kSharedBytes = (uint32_t)(((sizeof(Shared) + 63) & ~size_t(63)) + sizeof(InitScratch));

// ---- render helpers (wavetable.cpp, unchanged but for the sine's home)
inline float herm(const float* x, float t) {   // x[-1..2]
  float xm1 = x[-1], x0 = x[0], x1 = x[1], x2 = x[2];
  float c = (x1 - xm1) * 0.5f, w = x0 - x1, a = c + w + w + (x2 - x0) * 0.5f, b = c + w + a;
  return ((a * t - b) * t + c) * t + x0;
}
inline float sin01(float p) {   // sin(2 pi p), p in [0, 1)
  const float* sine = g_sh->sine;
  float x = p * kSine;
  int i = (int)x;
  i &= kSine - 1;
  float t = x - (float)(int)x;
  return sine[i] + (sine[i + 1] - sine[i]) * t;
}
inline float soft(float x) {   // tanh, rational (|x| <= 3)
  x = x < -3 ? -3 : x > 3 ? 3 : x;
  float x2 = x * x;
  return x * (27 + x2) / (27 + 9 * x2);
}
const float kSpread[kUni] = {0, -0.33f, 0.33f, -0.66f, 0.66f, -1.0f, 1.0f};
constexpr float kDetuneCents = 60.0f;

// ---- derived from Vital by Matt Tytel (GPL-3.0-or-later), as upstream's port: syncPhase / quantizePhase / bendPhase /
// squeezePhase / halfSinWindow / rmWindow and their amount laws, the digital SVF and the ladder, futils' tanh
constexpr float kPhaseMult = 4294967296.0f, kInvPhaseMult = 1.0f / 4294967296.0f;
constexpr int kMaxSync = 16;
inline float clampf(float x, float lo, float hi) { return x > lo ? (x < hi ? x : hi) : lo; }
inline int32_t to_int(float x) { return (int32_t)(uint32_t)(int64_t)x; }
inline float truncf_(float x) { return (float)(int64_t)x; }
inline float fsin(float ph) {
  float a = ph * (8.0f - 16.0f * fabsf(ph));
  return a * (0.776f + 0.224f * fabsf(a));
}
inline float ftanh(float v) {
  float a = fabsf(v), s = v * v;
  float num = v * (2.45550750702956f + 2.45550750702956f * a + s * (0.893229853513558f + 0.821226666969744f * a));
  float den = 2.44506634652299f + (2.44506634652299f + s) * fabsf(v + 0.814642734961073f * v * a);
  return num / den;
}
inline float hard_tanh(float v) {
  float c = clampf(v, -0.66f, 0.66f);
  if (c == v) return v;
  return c + ftanh((v - c) * (1.0f / 0.34f)) * 0.34f;
}
inline float algebraic_sat(float v) {
  float s = v * v;
  return v - v * s * 0.9f / (s + 3.0f);
}
inline float tan_pw(float x) {
  float x2 = x * x;
  return x * (945.0f - 105.0f * x2 + x2 * x2) / (945.0f - 420.0f * x2 + 15.0f * x2 * x2);
}
struct WP {
  int warp;
  float sync_r, pw_w, fm_i, d;
};
inline int32_t phase_warp(int warp, int32_t ph, float d, float* win) {
  int32_t dp = ph;
  switch (warp) {
    case kWFormant:
      dp = (int32_t)((uint32_t)to_int((float)(int32_t)((uint32_t)ph + 0x80000000u) * d) * (uint32_t)kMaxSync + 0x80000000u);
      *win = fsin((float)(int32_t)((uint32_t)ph + 0x7FFFFFFFu) * (kInvPhaseMult * 0.5f) + 0.25f);
      break;
    case kWQuant: {
      float np = (float)ph * d * kInvPhaseMult;
      dp = to_int(truncf_(np) / d * kPhaseMult);
    } break;
    case kWBend: {
      float fp = (float)ph * kInvPhaseMult + 0.5f, off = (d - d * d) * 2.0f, fp2 = fp * fp, fp3 = fp * fp2;
      float np = fp3 + (d * 3.0f + off) * (fp2 - fp3) + (d * 3.0f - off) * (fp - fp2 * 2.0f + fp3);
      dp = to_int((np - 0.5f) * kPhaseMult);
    } break;
    case kWSqueeze: {
      float fp = (float)ph, a = fabsf(fp), np;
      if (a > d * (kPhaseMult * 0.25f)) np = kPhaseMult * 0.5f - (kPhaseMult * 0.5f - a) / (2.0f - d);
      else np = a / d;
      dp = to_int(fp > 0.0f ? np : -np);
    } break;
    default: break;
  }
  return dp;
}
inline float warp_pf(const WP& w, uint32_t ph, float m, float* win) {
  float pf = (float)(ph >> 8) * (1.0f / 16777216.0f);
  switch (w.warp) {
    case kWSync: pf = pf * w.sync_r, pf -= (float)(int)pf; break;
    case kWPwm: pf = pf < w.pw_w ? pf * 0.5f / w.pw_w : 0.5f + (pf - w.pw_w) * 0.5f / (1.0f - w.pw_w); break;
    case kWFm:
      pf += w.fm_i * 0.159155f * m;
      pf -= floorf(pf);
      break;
    case kWFormant: case kWQuant: case kWBend: case kWSqueeze:
      pf = (float)((uint32_t)phase_warp(w.warp, (int32_t)ph, w.d, win) >> 8) * (1.0f / 16777216.0f);
      break;
    case kWRm: *win = 1.0f + (m - 1.0f) * w.d; break;
    default: break;
  }
  return pf;
}
inline float read2(const float* A, const float* B, float pf, int lsz, float ft) {
  float x = pf * (float)lsz;
  int i = (int)x;
  float tt = x - (float)i;
  i &= lsz - 1;
  float a = herm(A + i, tt);
  return a + (herm(B + i, tt) - a) * ft;
}
inline void frames_at(const float* data, uint32_t nf, float pos, int loff, const float** A, const float** B, float* ft) {
  pos = pos < 0 ? 0 : pos > 1 ? 1 : pos;
  float fp = pos * (float)(nf - 1);
  uint32_t fa = (uint32_t)fp;
  if (fa > nf - 1) fa = nf - 1;
  uint32_t fb = fa + 1 < nf ? fa + 1 : fa;
  *ft = fp - (float)fa;
  *A = data + (size_t)fa * kFrameFloats + loff;
  *B = data + (size_t)fb * kFrameFloats + loff;
}
struct FT {
  bool two, ladder;
  float res, drv, b0, b1, b2, sc[5];
};
inline void filter_targets(int ft, float r, FT* o) {
  static const int8_t kBl[kFTypes] = {0, -1, -1, 0, 0, 1, 1, -1};
  float bl = (float)kBl[ft];
  float band = sqrtf(1.0f - bl * bl), low = bl < 0.0f ? -bl : 0.0f, high = bl > 0.0f ? bl : 0.0f;
  o->ladder = ft == kFLadder;
  o->two = ft == kFLp24 || ft == kFBp24 || ft == kFHp24;
  if (!o->ladder) {
    float ra = r * r * r, q = 0.5f + (16.0f - 0.5f) * ra;
    o->res = 1.0f / q;
    o->drv = 1.0f / (ra * 2.0f + 1.0f);
    o->b0 = high, o->b1 = band - o->res * high, o->b2 = low - high;
  } else {
    float ra = sinf(r * 1.5707963f);
    o->res = 0.001f + (4.1f - 0.001f) * ra;
    float dm = sinf(r) + 1.0f;
    o->drv = dm + (1.0f - dm) * high;
    float bp = 1.0f - fabsf(bl);
    o->sc[0] = high, o->sc[1] = -4.0f * high, o->sc[2] = -bp + 6.0f * high;
    o->sc[3] = 2.0f * bp - 4.0f * high, o->sc[4] = low - bp + high;
  }
}

// ---- notes
struct Start {
  float key;
  float gain;
  uint32_t rel_gen, kill_gen, seed;
};
struct Note {
  uint32_t seq;            // a new start: seq moves (by 2, as upstream's mailbox)
  Start st;
  uint32_t rel_n, kill_n;
  uint32_t done;           // the seq of the start that finished (or was killed)
  bool held, live;
  uint32_t order;
  // the render side's
  uint32_t r_seq;
  bool r_on, r_rel;
  Start r;
  uint32_t ph[kUni], sub_ph, fm_ph[kUni];
  uint32_t phb[kUni];
  float env, menv;
  uint8_t stage, mstage;
  float ic1, ic2;
  float ic1p, ic2p, lin, ls[4][3];
  float coef;
  uint8_t ftype;
  bool coef_set;
  float dc_x, dc_y;
};
inline float svf_tick(Note& n, const FT& f, float x, float g) {
  float g2 = g * g, in = f.drv * x;
  if (f.two) {
    float p0 = 1.0f / (g2 + g + 1.0f), p1 = p0 * g, p2 = p0 * g2;
    float v3 = in - n.ic2p, v1 = p0 * n.ic1p + p1 * v3, v2 = n.ic2p + p1 * n.ic1p + p2 * v3;
    n.ic1p = v1 * 2.0f - n.ic1p, n.ic2p = v2 * 2.0f - n.ic2p;
    in = hard_tanh(f.b0 * in + f.b1 * v1 + f.b2 * v2);
  }
  float c0 = 1.0f / (g2 + g * f.res + 1.0f), c1 = c0 * g, c2 = c0 * g2;
  float v3 = in - n.ic2, v1 = c0 * n.ic1 + c1 * v3, v2 = n.ic2 + c1 * n.ic1 + c2 * v3;
  n.ic1 = v1 * 2.0f - n.ic1, n.ic2 = v2 * 2.0f - n.ic2;
  return hard_tanh(f.b0 * in + f.b1 * v1 + f.b2 * v2);
}
inline float ladder_tick(Note& n, const FT& f, float x, float c) {
  float g1 = c * 1.66f, g2 = g1 * g1, g3 = g1 * g2;
  float fs = n.ls[3][2] + g1 * n.ls[2][2];
  fs = fs + g2 * n.ls[1][2];
  fs = fs + g3 * n.ls[0][2];
  n.lin = ftanh(x * f.drv - f.res * fs);
  float u = n.lin;
  for (int k = 0; k < 4; ++k) {
    float* q = n.ls[k];
    float delta = c * (u - q[2]);
    q[1] += delta;
    q[0] = algebraic_sat(q[1]);
    q[1] += delta;
    q[2] = algebraic_sat(q[1]);
    u = q[0];
  }
  return f.sc[0] * n.lin + f.sc[1] * n.ls[0][0] + f.sc[2] * n.ls[1][0] + f.sc[3] * n.ls[2][0] + f.sc[4] * n.ls[3][0];
}
inline void clear_filters(Note& n) {
  n.ic1 = n.ic2 = n.ic1p = n.ic2p = n.lin = 0.0f;
  for (int k = 0; k < 4; ++k) n.ls[k][0] = n.ls[k][1] = n.ls[k][2] = 0.0f;
}
__attribute__((noinline)) void lanes_generic(Note& n, int nu, const uint32_t* iu, const float* w, const WP& wp, bool modulated,
                                             bool read_b, int lsz, int lszb, const float* A, const float* B, float ft,
                                             const float* Bb, const float* Bc, float ftb, float* o_out, float* ob_out) {
  const WP plain = {kWOff, 1, 0.5f, 0, 0};
  float o = 0, ob = 0;
  for (int j = 0; j < nu; ++j) {
    uint32_t pa = n.ph[j], pb = n.phb[j], pm = n.fm_ph[j];
    n.ph[j] = pa + iu[j], n.phb[j] = pb + iu[j], n.fm_ph[j] = pm + iu[j];
    if (w[j] <= 0) continue;
    float m = 0, bl = 0;
    if (modulated) {
      float wb = 1;
      if (read_b) m = bl = read2(Bb, Bc, warp_pf(plain, pb, 0, &wb), lszb, ftb);
      else m = sin01((float)(pm >> 8) * (1.0f / 16777216.0f));
    } else if (read_b) {
      float wb = 1;
      float pfb = warp_pf(wp, pb, 0, &wb);
      bl = wb * read2(Bb, Bc, pfb, lszb, ftb);
    }
    float wa = 1;
    float pfa = warp_pf(wp, pa, m, &wa);
    o += w[j] * wa * read2(A, B, pfa, lsz, ft);
    ob += w[j] * bl;
  }
  *o_out = o, *ob_out = ob;
}

struct Knobs {
  float pos, amt, uni, sub, cut, res, atk, dec, sus, env;
  float posb, mix;
  int warp, ftype;
};
float tsec(float v) {
  v = v < 0 ? 0 : v > 127 ? 127 : v;
  return 0.001f * powf(10.0f, v / 127.0f * 4.0f);
}
float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }

struct Wt {
  static constexpr int kGainParam = 18;
  svc::Gain gain;
  bool pooled() const { return true; }
  float weight = 0;                 // of its notes (svc::together): their envelopes
  Note notes[kPerVoice];
  uint32_t order_n;
  uint32_t rnd;
  Knobs k;
  float vp[16];
  float fenv;
  int sel, selb;            // the table ids A and B play (kNoTable: none)
  bool bwant;               // B wanted (a row, and it can be heard): faded in / out
  int want, wantb;          // the pool rows asked for (-1 none)
  uint32_t b_off_frames;    // B dropped: its table kept kFadeMs more (counted in frames here), then selb goes
  bool b_off;
  float head_g, pos_s, posb_s, mix_s, amt_s;
  bool live, trig_seen;
  RowIs is[kCodes];         // what LIBRARY said of the rows
  bool chosen;              // the machine has knobs: its rows are asked for
  bool told, heard_a, heard_b;   // LIBRARY was sent `sent`, and answered for each
  int wait;                 // chunks until it is asked again
  uint8_t sent[5];          // a, b, slots
  struct { bool on; uint8_t note, vel; uint64_t frame; } pend;   // a trig that waits for its table

  // LIBRARY's picture of it (look.h)
  struct {
    look::Asked a;
    uint8_t st;             // one is on its way: 1 the page's columns, 2 the touchscreen's, from `at` on; 0 none
    uint8_t tag, at;
    int of;                 // the table, and POS, of the last one told
    float pos;
    uint32_t frames;
  } pic;

  void init() {
    memset((void*)this, 0, sizeof *this);
    gain = {};
    rnd = 0x9e3779b9u;
    for (int i = 0; i < 16; ++i)   // begin's: TBL A001 before a report (the template's BASIC)
      vp[i] = i == 2 ? 0 : i == 6 ? 64 : i == 10 ? 100 : i == 11 ? 64 : i == 9 ? 60 : i == 0 ? 1 : 0;
    set_knobs();
    sel = selb = kNoTable;
    want = wantb = -1;
    head_g = 1.0f;
    for (int c = 0; c < kCodes; ++c) is[c] = template_row(c);
  }
  static RowIs template_row(int c) {
    return !(c & 127) ? RowIs{kSilent, 0} : c <= kBuiltins ? RowIs{kBuiltin, (uint8_t)(c - 1)} : RowIs{kAsk, 0};
  }
  bool note_free(const Note& n) const { return n.done == n.seq; }
  uint32_t frand_u() { return rnd = rnd * 1664525u + 1013904223u; }
  void set_knobs() {
    const float* p = vp;
    k.pos = clamp01(p[1] / 127.0f);
    k.warp = eng_zone(p[2], kWarps);
    k.amt = clamp01(p[3] / 127.0f);
    k.uni = clamp01(p[4] / 127.0f);
    k.sub = clamp01(p[5] / 127.0f);
    k.cut = p[6] < 0 ? 0 : p[6] > 127.99f ? 127.99f : p[6];
    k.res = clamp01(p[7] / 127.0f);
    k.atk = tsec(p[8]);
    k.dec = tsec(p[9]);
    k.sus = clamp01(p[10] / 127.0f);
    float e = (p[11] - 64.0f) / 63.0f;
    k.env = e < -1 ? -1 : e > 1 ? 1 : e;
    k.posb = clamp01(p[13] / 127.0f);
    k.mix = clamp01(p[14] / 127.0f);
    k.ftype = eng_zone(p[15], kFTypes);
  }
  bool silent_row(int e) const { return is[e].kind == kSilent; }
  bool failed(int e) const { return is[e].kind == kFailed; }
  int resident(int e) const {   // the table id a row plays, -1 not here
    return is[e].kind == kBuiltin ? is[e].id : is[e].kind == kCard ? kBuiltins + is[e].id : -1;
  }
  void select_a() {
    int e = code_of(vp[0]);
    want = e;
    if (silent_row(e)) return;
    const int t = resident(e);
    if (t >= 0) sel = t;           // else the old table plays on while it loads
    else if (sel >= kNoTable) sel = 0;   // nothing yet: BASIC meanwhile
  }
  bool b_heard() const {
    int wz = eng_zone(vp[2], kWarps);
    return vp[14] > 0 || wz == kWFm || wz == kWRm;
  }
  void select_b() {
    int e = code_of(vp[12]);
    bool on = !silent_row(e) && b_heard();
    if (!on) {
      wantb = -1;
      bwant = false;
      if (selb < kNoTable && !b_off) b_off = true, b_off_frames = 0;
      return;
    }
    b_off = false;
    wantb = e;
    bwant = true;
    const int t = resident(e);
    if (t >= 0) selb = t;
  }
  void b_fade_step() {   // upstream's b_fade_step on the control core's clock: kFadeMs, here in rendered frames
    if (b_off && b_off_frames >= 48 * 40) {
      b_off = false;
      if (wantb < 0) selb = kNoTable;
    }
  }
  int pick() {
    int b = -1;
    for (int i = 0; i < kPerVoice; ++i)
      if (note_free(notes[i])) return i;
    for (int i = 0; i < kPerVoice; ++i)
      if (!notes[i].held && (b < 0 || (int32_t)(notes[i].order - notes[b].order) < 0)) b = i;
    if (b < 0)
      for (int i = 0; i < kPerVoice; ++i)
        if (b < 0 || (int32_t)(notes[i].order - notes[b].order) < 0) b = i;
    return b;
  }
  void start_note(int key, int vel, float gain) {
    Note& n = notes[pick()];
    Start x;
    x.key = (float)key;
    float v = (vel < 1 ? 1 : vel) / 127.0f;
    x.gain = gain * (0.25f + 0.75f * v * v);
    x.rel_gen = n.rel_n;
    x.kill_gen = n.kill_n;
    x.seed = frand_u();
    n.held = true;
    n.live = false;
    n.order = ++order_n;
    n.st = x;
    n.seq += 2;
  }
  void release_note(Note& n) {
    if (!n.held || note_free(n)) {
      n.held = false;
      return;
    }
    n.held = false;
    ++n.rel_n;
  }
  void trig(int note, int vel) {
    for (int i = 0; i < kPerVoice; ++i)
      if (!notes[i].live) release_note(notes[i]);
    if (want >= 0 && silent_row(want)) return;   // an OFF / empty row
    start_note(note, vel, gain.now);
  }
  void report(int note, int vel) {   // wt::report
    set_knobs();
    select_a();
    select_b();
    live = true;
    if (note < 0) return;
    if (resident(want) < 0 && !failed(want) && !silent_row(want)) {   // its table loads: the trig waits
      pend.on = true, pend.note = (uint8_t)note, pend.vel = (uint8_t)vel, pend.frame = svc::cur()->frame;
      return;
    }
    trig(note, vel);
  }
  // ---- LIBRARY
  void rows_now(uint8_t m[5]) const {   // what it is to know: the rows, and the slots that play
    const int a = chosen ? code_of(vp[0]) : 0, b = chosen && b_heard() ? code_of(vp[12]) : 0;
    m[0] = (uint8_t)a, m[1] = (uint8_t)(a >> 8), m[2] = (uint8_t)b, m[3] = (uint8_t)(b >> 8), m[4] = 0;
    for (const int t : {sel, selb})
      if (t >= kBuiltins && t < kNoTable) m[4] |= (uint8_t)(1 << (t - kBuiltins));
  }
  bool to_tell() const {
    uint8_t m[5];
    rows_now(m);
    return !told || !heard_a || !heard_b || memcmp(m, sent, sizeof m);
  }
  void tell() {   // once a chunk
    uint8_t m[7] = {'W', 'W'};
    rows_now(m + 2);
    if (told && !memcmp(m + 2, sent, sizeof sent)) {
      if ((heard_a && heard_b) || --wait > 0) return;   // (a table on its way: asked after too)
    }
    if (exb_send(svc::control_of(), EXB_EV_MSG, 0, 0, m, sizeof m, 0) != 0) return;
    memcpy(sent, m + 2, sizeof sent);
    told = true, heard_a = false, heard_b = !(sent[2] | sent[3] << 8), wait = svc::kAskAgain;
  }
  void answer(int c, RowIs r) {
    if (r.id >= (r.kind == kBuiltin ? kBuiltins : r.kind == kCard ? kSlots : 256) || r.kind > kFailed) return;
    is[c] = r;
    if (told && r.kind != kLoading) {
      heard_a = heard_a || c == (sent[0] | sent[1] << 8);
      heard_b = heard_b || c == (sent[2] | sent[3] << 8);
    }
    if (!chosen) return;
    select_a(), select_b(), pic.a.stale = true;
    if (!pend.on || c != want || r.kind == kLoading) return;
    pend.on = false;
    if (svc::cur()->frame - pend.frame <= kLate) trig(pend.note, pend.vel);
  }
  void forget(uint8_t gone) {
    for (int c = 0; c < kCodes; ++c)
      if (is[c].kind >= kLoading) is[c].kind = kAsk;
    const auto went = [&](int t) { return t >= kBuiltins && t < kNoTable && gone >> (t - kBuiltins) & 1; };
    if (went(sel)) sel = 0;
    if (went(selb)) selb = kNoTable;
    told = false;
  }
  void silence() {
    pend.on = false;
    for (int i = 0; i < kPerVoice; ++i) {
      Note& n = notes[i];
      n.held = n.live = false;
      ++n.kill_n;
    }
  }
  void event(const svc::Ev& e) {
    switch (e.type) {
      case EXB_EV_PARAM:
        chosen = true;
        if (e.a < 16) vp[e.a] = (float)e.b / 128.0f;
        else if (e.a == kFenvParam) {
          float a = ((float)e.b - 8192.0f) / 8191.0f;
          fenv = a < -1 ? -1 : a > 1 ? 1 : a;
        }
        break;
      case EXB_EV_TRIG:
        trig_seen = chosen = true;
        report(e.a, (int)e.b);
        break;
      case EXB_EV_RELEASE:   // wt::note_off
        pend.on = false;
        for (int i = 0; i < kPerVoice; ++i)
          if (!notes[i].live) release_note(notes[i]);
        break;
      case EXB_EV_RESET:     // wt::leave: the notes end, the selection drops
        silence();
        want = wantb = -1;
        sel = selb = kNoTable;
        bwant = b_off = false;
        live = chosen = false;
        break;
      default:
        break;
    }
  }
  void settle() {   // a block's PARAM moves with no trig: a 0x03 report
    if (!trig_seen && live) report(-1, 0);
    else if (!trig_seen && chosen) set_knobs(), select_a(), select_b();   // (nothing sounds: its tables are asked for)
    trig_seen = false, pic.a.stale = true;
  }
  void msg(int, const uint8_t* d, int n) {
    if (pic.a.msg(d, n)) return;
    if (n == 2 && d[0] == 'S' && d[1] == 'N') forget(0xFF);   // a new LIBRARY, its slots empty
    if (n < 3 || d[0] != 'W') return;
    if (d[1] == 'N') forget(d[2]);
    else if (d[1] == 'T' && n >= 6) answer((d[2] | d[3] << 8) & (kCodes - 1), RowIs{d[4], d[5]});
  }
  bool sounding() const { return live || to_tell() || pic.a.busy() || pic.st; }
  void picture();                         // a message of it a chunk

  void render_add(float* out, int nfr);   // wavetable.cpp's render_add, for this voice
  bool render(int16_t* l, int16_t* r, bool) {
    b_fade_step();
    tell();
    if (pic.a.till) picture();
    if (!live) {
      for (int s = 0; s < svc::kBlock; ++s) l[s] = r[s] = 0;
      return false;
    }
    float o[svc::kBlock] = {0};
    render_add(o, svc::kBlock);
    b_off_frames += svc::kBlock;
    svc::soft_rows(o, l, r, svc::kBlock);
    return true;
  }
};

// a table id's frames, for this process() call: null none, or it is being filled
inline const float* table(int t, uint32_t* frames) {
  *frames = 0;
  if (t < 0 || t >= kNoTable) return nullptr;
  if (t < kBuiltins) return *frames = kBuiltinFrames, g_sh->data[t];
  struct exb_pool_info in;
  const int16_t* p = exb_pool_pcm(t - kBuiltins, &in);
  if (!p || in.channels != 2 || in.frames < (uint32_t)kFrameFloats) return nullptr;
  return *frames = in.frames / kFrameFloats, reinterpret_cast<const float*>(p);   // (a float a stereo frame)
}

void Wt::picture() {
  uint32_t nf;
  const float* d = table(sel, &nf);
  const float pos = clamp01(live ? pos_s : k.pos);   // (upstream's glides to the knob with no note, too)
  if (pic.st && (pic.of != sel || pic.frames != nf)) pic.st = 0, pic.a.now = true;   // another table meanwhile
  const auto from = [&](uint8_t st) {        // the first of its columns, from `st` on, that somebody wants
    return st <= 1 && pic.a.page() ? 1 : st <= 2 && pic.a.touch() && sel < kBuiltins ? 2 : 0;
  };
  if (!pic.st) {
    if (!pic.a.due()) return;
    if (!pic.a.now && pic.of == sel && pic.pos == pos && pic.frames == nf) return (void)(pic.a.stale = false);
    uint8_t m[12] = {'V', 'F', ++pic.tag};
    const uint16_t f = (uint16_t)nf, t = (uint16_t)sel;
    memcpy(m + 4, &f, 2), memcpy(m + 6, &t, 2), memcpy(m + 8, &pos, 4);
    if (!look::say(m, sizeof m)) return;
    pic.a.told(100);
    pic.of = sel, pic.pos = pos, pic.frames = nf, pic.at = 0, pic.st = (uint8_t)(d ? from(1) : 0);
    return;
  }
  const float *A, *B;   // upstream's viz_frame: level 0, between the two frames at POS
  float ft;
  frames_at(d, nf, pic.pos, level_off(0), &A, &B, &ft);
  const int cols = pic.st == 1 ? look::kWtCols : look::kWtTouch;
  uint8_t m[4 + 2 * look::kWtPiece] = {'V', (uint8_t)(pic.st == 1 ? 'C' : 'D'), pic.tag, pic.at};
  int n = 0;
  for (; n < look::kWtPiece && pic.at + n < cols; ++n) {
    const int i = (pic.at + n) * kFrame / cols;
    const float y = (A[i] + (B[i] - A[i]) * ft) / look::kWtScale;
    const int16_t q = (int16_t)(y > 32767.0f ? 32767 : y < -32767.0f ? -32767 : y + (y < 0 ? -0.5f : 0.5f));
    memcpy(m + 4 + 2 * n, &q, 2);
  }
  if (!look::say(m, 4 + 2 * n)) return;
  pic.at = (uint8_t)(pic.at + n);
  if (pic.at >= cols) pic.at = 0, pic.st = (uint8_t)from((uint8_t)(pic.st + 1));
}

void Wt::render_add(float* out, int nfr) {
  uint32_t nf, nfb;
  const float* data = table(sel, &nf);
  const float* datab = table(selb, &nfb);
  if (!nf) datab = nullptr;
  const bool bon = datab != nullptr;
  const Knobs k = this->k;
  float p0 = pos_s, p1 = p0 + (k.pos - p0) * 0.12f;
  if (fabsf(p1 - k.pos) < 1e-5f) p1 = k.pos;
  pos_s = p1;
  float q0 = posb_s, q1 = q0 + (k.posb - q0) * 0.12f;
  if (fabsf(q1 - k.posb) < 1e-5f) q1 = k.posb;
  posb_s = q1;
  float w[kUni], cents[kUni];
  int nu = 1;
  float wsum2 = 1;
  w[0] = 1, cents[0] = 0;
  float det = kDetuneCents * k.uni * sqrtf(k.uni);
  for (int j = 1; j < kUni; ++j) {
    float pw = 3 * k.uni - (float)((j - 1) / 2);
    w[j] = pw < 0 ? 0 : pw > 1 ? 1 : pw;
    cents[j] = kSpread[j] * det;
    if (w[j] > 0) nu = j + 1, wsum2 += w[j] * w[j];
  }
  float unorm = 1.0f / sqrtf(wsum2);
  WP wp = {k.warp, 1, 0.5f, 0, 0};
  float wfac = 1;
  if (k.warp >= kWFormant) {
    float a0 = amt_s, a1 = a0 + (k.amt - a0) * 0.12f;
    if (fabsf(a1 - k.amt) < 1e-5f) a1 = k.amt;
    amt_s = a1;
    float a = a1;
    switch (k.warp) {
      case kWFormant: {
        float ratio = exp2f((a - 0.5f) * 2.0f * 4.0f);
        wp.d = ratio * (1.0f / (float)kMaxSync);
        wfac = ratio < 1 ? 1 : ratio;
        break;
      }
      case kWQuant: {
        float d = 1.0f - a;
        d = d * d * d * 0.85f;
        wp.d = exp2f(d * 32.0f + 1.0f);
        break;
      }
      case kWBend: wp.d = a, wfac = 2; break;
      case kWSqueeze: {
        wp.d = a * 2.0f * 0.95f + (1.0f - 0.95f);
        float m = wp.d < 2.0f - wp.d ? wp.d : 2.0f - wp.d;
        wfac = 1.0f / m;
        wfac = wfac > 8.0f ? 8.0f : wfac;
        break;
      }
      default: wp.d = a, wfac = 2; break;
    }
  } else {
    amt_s = k.amt;
    if (k.warp == kWSync) wp.sync_r = 1 + 7 * k.amt, wfac = wp.sync_r;
    else if (k.warp == kWPwm) wp.pw_w = 0.5f - 0.46f * k.amt, wfac = 0.5f / wp.pw_w;
    else if (k.warp == kWFm) wp.fm_i = 5.0f * k.amt * k.amt, wfac = 1 + wp.fm_i;
  }
  const bool modulated = k.warp == kWFm || k.warp == kWRm;
  const float mx0 = mix_s;
  float mt = bon && bwant ? k.mix : 0.0f;
  float mx1 = mx0 + (mt > mx0 ? (mt - mx0 < 0.025f ? mt - mx0 : 0.025f) : (mx0 - mt < 0.025f ? mt - mx0 : -0.025f));
  if (!bon) mx1 = 0;
  mix_s = mx1;
  const bool mramp = mx0 != mx1;
  const float ga = bon ? cosf(mx1 * 1.5707963f) : 1.0f, gb = bon ? sinf(mx1 * 1.5707963f) : 0.0f;
  const bool read_b = bon && (mx0 > 1e-4f || mx1 > 1e-4f || modulated);
  FT fl = {};
  if (k.ftype != kFDj) filter_targets(k.ftype, k.res, &fl);
  const float fenv = this->fenv;
  const float sr = 48000.0f;
  float a_inc = 1.0f / (k.atk * sr);
  float dcoef = expf(-6.9078f / (k.dec * sr));
  float acc[svc::kBlock] = {0};
  float wk[kPerVoice];
  int nw = 0;
  for (int ni = 0; ni < kPerVoice; ++ni) {
    Note& n = notes[ni];
    uint32_t q = n.seq;
    if (q != n.r_seq) {   // a new start (upstream's mailbox read)
      Start c = n.st;
      n.r_seq = q, n.r = c, n.r_on = true, n.r_rel = false;
      uint32_t s = c.seed;
      n.ph[0] = 0;
      for (int j = 1; j < kUni; ++j) n.ph[j] = s = s * 1664525u + 1013904223u;
      for (int j = 0; j < kUni; ++j) n.fm_ph[j] = n.ph[j];
      for (int j = 0; j < kUni; ++j) n.phb[j] = s = s * 1664525u + 1013904223u;
      n.sub_ph = 0, n.env = 0, n.menv = 0, n.stage = 0, n.mstage = 0, n.ic1 = n.ic2 = 0, n.dc_x = n.dc_y = 0;
      clear_filters(n);
      n.ftype = (uint8_t)k.ftype, n.coef_set = false;
    }
    if (!n.r_on) continue;
    if (n.kill_n != n.r.kill_gen) {
      n.r_on = false;
      n.done = n.r_seq;
      continue;
    }
    if (!n.r_rel && n.rel_n != n.r.rel_gen) n.r_rel = true, n.stage = 2;
    float inc0 = 440.0f / sr * exp2f((n.r.key - 69.0f) / 12.0f);
    uint32_t iu[kUni];
    float top = 0;
    for (int j = 0; j < nu; ++j) {
      float inc = inc0 * exp2f(cents[j] / 1200.0f);
      top = inc > top ? inc : top;
      iu[j] = (uint32_t)(inc * 4294967296.0f);
    }
    int lv = pick_level(top * wfac);
    uint32_t sub_inc = (uint32_t)(inc0 * 0.5f * 4294967296.0f);
    int lsz = lv < kLevels ? kLevelSize[lv] : 0;
    int loff = lv < kLevels ? level_off(lv) : 0;
    int lvb = modulated ? pick_level(top) : lv;
    int lszb = lvb < kLevels ? kLevelSize[lvb] : 0, loffb = lvb < kLevels ? level_off(lvb) : 0;
    float kt = exp2f((n.r.key - 60.0f) / 24.0f);
    bool hp = k.cut > 64.0f;
    bool bypass = false;
    float g = 0, a1 = 0, a2 = 0, a3 = 0, drive = 0, dnorm = 1;
    float coef = 0, d_coef = 0;
    if (n.ftype != k.ftype) {
      auto family = [](int f) { return f == kFDj ? 0 : f == kFLadder ? 2 : 1; };
      auto two = [](int f) { return f == kFLp24 || f == kFBp24 || f == kFHp24; };
      if (family(n.ftype) != family(k.ftype)) clear_filters(n), n.coef_set = false;
      else if (family(k.ftype) == 1 && two(n.ftype) != two(k.ftype)) n.ic1p = n.ic2p = 0;
      n.ftype = (uint8_t)k.ftype;
    }
    if (k.ftype == kFDj) {
      float fc = hp ? 20.0f * powf(400.0f, (k.cut - 64.0f) / 64.0f) : 20.0f * powf(1000.0f, k.cut / 64.0f);
      bypass = k.res < 0.01f && (hp ? k.cut < 65.0f : k.cut > 62.5f);
      fc *= kt;
      if (fc > 0.45f * sr) fc = 0.45f * sr;
      g = tanf(3.14159265f * fc / sr);
      float kq = 2.0f - 1.96f * k.res;
      a1 = 1.0f / (1.0f + g * (g + kq)), a2 = g * a1, a3 = g * a2;
      drive = k.res * 3.0f, dnorm = 1.0f / sqrtf(1.0f + drive);
    } else {
      float semis = 8.0f + k.cut * (128.0f / 127.0f) + 0.5f * (n.r.key - 60.0f) + 64.0f * fenv * n.menv;
      float r = exp2f(semis * (1.0f / 12.0f)) * (8.1757989f / sr);
      float rmax = fl.ladder ? 20000.0f / sr : 0.45f;
      r = r > rmax ? rmax : r;
      float c;
      if (fl.ladder) {
        float pr = 3.14159265f * r;
        c = tan_pw(pr / (pr + 1.0f));
      } else {
        c = tan_pw(3.14159265f * r);
      }
      float c0 = n.coef_set ? n.coef : c;
      n.coef = c, n.coef_set = true;
      coef = c0, d_coef = (c - c0) / (float)nfr;
    }
    float gain = n.r.gain * 0.5f;
    bool fin = false;
    for (int s = 0; s < nfr; ++s) {
      switch (n.stage) {
        case 0:
          n.env += a_inc;
          if (n.env >= 1) n.env = 1, n.stage = 1;
          break;
        case 1: n.env = k.sus + (n.env - k.sus) * dcoef; break;
        default:
          n.env *= dcoef;
          if (n.env < 1e-4f) fin = true;
          break;
      }
      if (fin) break;
      if (n.mstage == 0) {
        n.menv += a_inc;
        if (n.menv >= 1) n.menv = 1, n.mstage = 1;
      } else {
        n.menv *= dcoef;
      }
      float y = 0;
      if (data && lsz) {
        float pos = p0 + (p1 - p0) * (float)(s + 1) / (float)nfr + k.env * n.menv;
        const float *A, *B, *Bb, *Bc;
        float ft, ftb = 0;
        frames_at(data, nf, pos, loff, &A, &B, &ft);
        Bb = Bc = nullptr;
        if (bon) {
          float posb = q0 + (q1 - q0) * (float)(s + 1) / (float)nfr + k.env * n.menv;
          frames_at(datab, nfb, posb, loffb, &Bb, &Bc, &ftb);
        }
        float o = 0, ob = 0;
        if (!bon && k.warp <= kWSync && w[nu - 1] > 0) o = core::simd::wt_unison(n.ph, iu, w, nu, k.warp, wp.sync_r, lsz, A, B, ft);
        else if (!bon && k.warp <= kWFm) {
          const float pw_w = wp.pw_w, fm_i = wp.fm_i;
          for (int j = 0; j < nu; ++j) {
            if (w[j] <= 0) {
              n.ph[j] += iu[j];
              continue;
            }
            uint32_t ph = n.ph[j];
            n.ph[j] = ph + iu[j];
            float pf = (float)(ph >> 8) * (1.0f / 16777216.0f);
            switch (k.warp) {
              case kWPwm: pf = pf < pw_w ? pf * 0.5f / pw_w : 0.5f + (pf - pw_w) * 0.5f / (1.0f - pw_w); break;
              case kWFm: {
                uint32_t mp = n.fm_ph[j];
                n.fm_ph[j] = mp + iu[j];
                pf += fm_i * 0.159155f * sin01((float)(mp >> 8) * (1.0f / 16777216.0f));
                pf -= floorf(pf);
                break;
              }
              default: break;
            }
            float x = pf * (float)lsz;
            int i = (int)x;
            float tt = x - (float)i;
            i &= lsz - 1;
            float a = herm(A + i, tt);
            o += w[j] * (a + (herm(B + i, tt) - a) * ft);
          }
        } else if (bon && k.warp <= kWSync) {
          o = core::simd::wt_unison(n.ph, iu, w, nu, k.warp, wp.sync_r, lsz, A, B, ft);
          if (read_b) ob = core::simd::wt_unison(n.phb, iu, w, nu, k.warp, wp.sync_r, lsz, Bb, Bc, ftb);
          else
            for (int j = 0; j < nu; ++j) n.phb[j] += iu[j];
        } else {
          lanes_generic(n, nu, iu, w, wp, modulated, read_b, lsz, lszb, A, B, ft, Bb, Bc, ftb, &o, &ob);
        }
        if (bon && mramp) {
          float ang = (mx0 + (mx1 - mx0) * (float)(s + 1) / (float)nfr) * 1.5707963f;
          y = (cosf(ang) * o + sinf(ang) * ob) * unorm;
        } else {
          y = (bon ? ga * o + gb * ob : o) * unorm;
        }
        float d = y - n.dc_x + 0.9995f * n.dc_y;
        n.dc_x = y, n.dc_y = d, y = d;
      }
      if (k.sub > 0) {
        y += k.sub * 0.8f * sin01((float)(n.sub_ph >> 8) * (1.0f / 16777216.0f));
        n.sub_ph += sub_inc;
      }
      if (k.ftype == kFDj) {
        if (!bypass) {
          float kq = 2.0f - 1.96f * k.res;
          float x0 = drive > 0.01f ? soft(y * (1 + drive)) * dnorm * 1.3f : y;
          float v3 = x0 - n.ic2, v1 = a1 * n.ic1 + a2 * v3, v2 = n.ic2 + a2 * n.ic1 + a3 * v3;
          n.ic1 = 2 * v1 - n.ic1, n.ic2 = 2 * v2 - n.ic2;
          y = hp ? x0 - kq * v1 - v2 : v2;
        }
      } else {
        coef += d_coef;
        y = fl.ladder ? ladder_tick(n, fl, 0.5f * y, coef) : svf_tick(n, fl, 0.5f * y, coef);
        if (!(y > -4.0f && y < 4.0f)) clear_filters(n), y = 0.0f;
        y *= 2.0f;
      }
      acc[s] += y * n.env * gain;
    }
    if (k.ftype != kFDj) {
      auto fl0 = [](float& x) { if (fabsf(x) < 1e-20f) x = 0.0f; };
      fl0(n.ic1), fl0(n.ic2), fl0(n.ic1p), fl0(n.ic2p), fl0(n.lin);
      for (int q2 = 0; q2 < 4; ++q2) fl0(n.ls[q2][0]), fl0(n.ls[q2][1]), fl0(n.ls[q2][2]);
    }
    if (!fin) wk[nw++] = n.env;
    else {
      n.r_on = false;
      n.done = n.r_seq;
    }
  }
  float e = 0;
  for (int j = 0; j < nw; ++j) e += wk[j];
  weight = e;
  const float atk = 1.0f - expf(-1000.0f * svc::kBlock / (48000.0f * kHeadAtkMs));
  const float rel = 1.0f - expf(-1000.0f * svc::kBlock / (48000.0f * kHeadRelMs));
  float g0 = head_g, target = e > 1.0f ? 1.0f / sqrtf(e) : 1.0f;
  float g1 = g0 + (target - g0) * (target < g0 ? atk : rel);
  if (fabsf(g1 - target) < 1e-5f) g1 = target;
  head_g = g1;
  if (!nw) return;
  float dg = (g1 - g0) / (float)nfr;
  for (int s = 0; s < nfr; ++s) out[s] += acc[s] * (g0 + dg * (float)(s + 1));
}

using Inst = svc::Runner<Wt>;

void* make(const exb_make* m) {
  if (m->rate != 48000 || m->mem_bytes < sizeof(Inst) || !m->shared || m->shared_bytes < sizeof(Shared)) return nullptr;
  g_sh = static_cast<const Shared*>(m->shared);
  void* mem = exb_alloc(sizeof(Inst));
  if (!mem) return nullptr;
  Inst* x = new (mem) Inst();
  x->ctx.seed();
  x->m.init();
  x->ctx.seed();
  return x;
}
int process(void* inst, const exb_block* b) { return static_cast<Inst*>(inst)->process(b); }
// The worst state (Q32): eight notes held (the voice's pool full), seven unison lanes each, the QUANT warp with table
// B mixed in (lanes_generic) and the LADDER filter, the sub on: the dearest of the warp x filter x B candidates in the
// stress table (tests/refs/stress.py)
void stress(void* inst) {
  Inst* x = static_cast<Inst*>(inst);
  svc::Ctx* saved = svc::cur();
  svc::enter(&x->ctx);
  Wt& w = x->m;
  const float p[16] = {3, 64, 73, 100, 127, 100, 90, 100, 0, 127, 127, 100, 5, 64, 64, 113};   // WARP QUANT, B FM, LADDER
  for (int i = 0; i < 16; ++i) w.vp[i] = p[i];
  w.fenv = 0.5f;
  w.report(-1, 0);
  for (int i = 0; i < kPerVoice; ++i) {
    w.start_note(48 + 5 * i, 127, 1.0f);
    w.notes[i].live = true;   // held as a pad's: a later trig does not release them
  }
  svc::enter(saved);
}

const exb_render kRender = {EXB_IF, init, make, process, stress, nullptr};

}  // namespace

EXB_DESC = {.name = "WAVETABLE", .version = 1, .kind = EXB_KIND_RENDER, .out_count = 2, .queue = 64,
            .inst_bytes = sizeof(Inst) + 64, .shared_bytes = kSharedBytes};
EXB_PORTS = {{"OUT L", 0}, {"OUT R", EXB_PORT_PAIR}};
#define P(n, d) {.name = n, .def = (uint16_t)((d) * 128), .mod = EXB_MOD_CONT, .lo = 0, .hi = 16383}
EXB_PARAMS = {P("TBL", 1), P("POS", 0), P("WARP", 0), P("AMT", 0), P("UNI", 0), P("SUB", 0), P("CUT", 64), P("RES", 0),
              P("ATK", 0), P("DEC", 60), P("SUS", 100), P("ENV", 64), P("TBL B", 0), P("POS B", 0), P("MIX", 0),
              P("FTYPE", 0), {.name = "OUT ST", .def = 0, .mod = EXB_MOD_OFF, .steps = 2, .lo = 0, .hi = 16383},
              {.name = "FENV", .def = 8192, .mod = EXB_MOD_CONT, .lo = 0, .hi = 16383},
              {.name = "NOTE GAIN", .def = 16383, .mod = EXB_MOD_OFF, .lo = 0, .hi = 16383}};
EXB_ENTRY { return &kRender; }
