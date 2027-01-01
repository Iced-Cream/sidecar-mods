// SPDX-License-Identifier: GPL-3.0-or-later
// services/livein/livein_svc.cpp - LIVE IN as a render service (port plan WP1.1): the box's AUDIO IN played as a voice.
// Replaces, for this machine, sidecar-firmware ace19d7 core/livein/livein.cpp render (INPT, GAIN, the gate, MON TRIG's
// envelope, the meter) and post (the limiter and the feedback guard) for one voice, and voices.cpp's LIVE IN branches.
//
// The input is two ports, AUDIO IN L and R, which the mod routes from the box's input channels. Upstream's own ring, its
// read point, its underrun and skip counters and the latency estimate have no counterpart: the runtime hands every block
// its aligned input. The input is the twelve frames before each chunk (common/svc.h), hence latency 12. The round trip
// measure (livein=measure) is not here either: CLOCK's lead is measured once for the box (wire CALIBRATE).
//
// The guard comes before the voice's INSERT chain here and after it upstream (the chain is a later stage of the port).
// With an empty chain the two are the same to the bit; with one, the limiter does not see what the chain adds.
//
// Parameters P1..P9: INPT GAIN GATE HOLD MON ATK DEC SUS REL (livein.h has the ranges); OUT ST (16).
// To the control instance, when it changed, at most every 0.3 s (upstream's status word and log):
//   'L' 'S' i16 input peak after GAIN in dBFS x 10 (-1000 silent), u8 gate open, u8 muted by the guard, u16 the guard's
//   trips so far, u16 its probes so far (little endian)
// From it: 'V' 'L' (common/look.h) once a second while the touchscreen's STATUS shows: told again whether it changed or not, and
// the input is listened to while the voice is silent, as upstream's always is.
#include <new>
#include <math.h>
#include <string.h>

#include "svc.h"
#include "look.h"

namespace {

using svc::eng_zone;
constexpr int kN = svc::kBlock;
constexpr float kSr = 48000.0f;
enum { kInL, kInR, kInMono, kInStereo, kInputs };
enum { kMonAlways, kMonTrig, kMons };
// the guard: 50 ms windows, a probe of 30 ms at -6 dB, 40 sub-windows of 5 ms watched after it (loops to 170 ms)
constexpr uint32_t kWin = 2400, kSub = 240, kProbe = 1440;
constexpr int kSubs = 40, kDipW = 6;
constexpr uint32_t kMuteFrames = 96000, kRecoverFrames = 24000, kCoolOk = 144000, kCoolTrip = 48000;
constexpr float kCeil = 0.891f * 32767.0f;   // the limiter: -1 dBFS of the row
constexpr uint32_t kMeter = 14400;           // 0.3 s

inline float db2lin(float db) { return expf(db * 0.11512925f); }
inline float lin2db(float x) { return x > 1e-9f ? 20.0f * log10f(x) : -180.0f; }
inline float tcoef(float ms) { return 1.0f - expf(-1000.0f / (ms * kSr)); }
inline float absf(float x) { return x < 0 ? -x : x; }
inline float clampp(float p) { return p < 0 ? 0 : p > 127 ? 127 : p; }
float gain_db(float p2) {
  float d = (clampp(p2) - 64.0f) * (24.0f / 64.0f);
  return d > 24.0f ? 24.0f : d;
}
float gate_db(float p3) { return p3 < 1.0f ? 0.0f : -80.0f + (clampp(p3) - 1.0f) * (60.0f / 126.0f); }
float hold_ms(float p4) {
  float u = clampp(p4) / 127.0f;
  return 1000.0f * u * u;
}
float atk_ms(float p6) { return 0.5f * expf(clampp(p6) / 127.0f * 8.29405f); }
float dec_ms(float p7) { return 5.0f * expf(clampp(p7) / 127.0f * 6.90776f); }

struct Live {
  float p[16];
  // the gate and TRIG's envelope
  float det, gate_g;
  int hold_left;
  bool open;
  int stage;                         // 0 idle, 1 attack, 2 decay / sustain, 3 release
  float env;
  // the meter, and what the control instance was told last
  float pk;
  uint32_t pk_frames;
  int in_db10;
  uint16_t probes, trips;
  uint8_t told[10];
  bool tell;
  look::Asked asked;
  // the guard
  float blk_pow;
  float win_in, win_out;
  uint32_t win_n;
  float prev_db;
  int rise, high;
  int gstate;                        // 0 monitor, 1 probe, 2 muted, 3 recovering
  int phase, lag0;
  uint32_t gt, cool;
  float g, g_target, g_coef;
  float sub[kSubs], sub_acc;
  uint32_t sub_n;
  int nsub;
  float lim;

  void init() {
    static const float kInit[9] = {127, 64, 0, 0, 0, 0, 64, 127, 40};   // STR, 0 dB, no gate, ALW
    memset(this, 0, sizeof *this);
    for (int k = 0; k < 9; ++k) p[k] = kInit[k];
    in_db10 = -1000;
    clear();
  }
  void clear() {   // livein::silence: the envelope and the guard afresh
    det = 0, hold_left = 0, stage = 0, env = 0, pk = 0, pk_frames = 0;
    win_in = win_out = 0, win_n = 0, rise = high = gstate = phase = lag0 = 0, gt = cool = 0;
    memset(sub, 0, sizeof sub), sub_acc = 0, sub_n = 0, nsub = 0, blk_pow = 0;
    lim = 1.0f, g = g_target = 1.0f, g_coef = tcoef(2.0f), prev_db = -180.0f;
    open = true, gate_g = 1.0f;
  }
  void event(const svc::Ev& e) {
    switch (e.type) {
      case EXB_EV_PARAM:
        if (e.a < 16) p[e.a] = (float)e.b / 128.0f;
        break;
      case EXB_EV_TRIG: stage = 1; break;      // MON TRIG's envelope; note and velocity are not used
      case EXB_EV_RELEASE: stage = stage ? 3 : 0; break;
      case EXB_EV_RESET: clear(); break;
      default: break;
    }
  }
  void settle() {}
  void msg(int, const uint8_t* d, int n) {
    if (asked.msg(d, n) && asked.now) asked.now = false, memset(told, 0, sizeof told), tell = true;
  }
  // MON TRIG with its envelope closed and the guard at rest is silent whatever comes in; else the input passes
  bool sounding() const { return eng_zone(p[4], kMons) != kMonTrig || stage != 0 || gstate != 0 || asked.on(); }

  void send_status() {
    uint8_t m[10] = {'L', 'S', (uint8_t)in_db10, (uint8_t)((unsigned)in_db10 >> 8), open, gstate == 2,
                     (uint8_t)trips, (uint8_t)(trips >> 8), (uint8_t)probes, (uint8_t)(probes >> 8)};
    if (!memcmp(m, told, sizeof m)) return;
    if (exb_send(svc::control_of(), EXB_EV_MSG, 0, 0, m, sizeof m, 0) == 0) memcpy(told, m, sizeof m);
  }

  // livein::render: INPT, GAIN, the gate and TRIG's envelope into l (and r for a pair)
  void input(const float (*in)[kN], float* l, float* r, bool stereo) {
    const int inp = eng_zone(p[0], kInputs);
    const float gn = db2lin(gain_db(p[1]));
    const bool gate_on = p[2] >= 1.0f;
    const float thr = gate_on ? db2lin(gate_db(p[2])) : 0.0f, thr_lo = thr * 0.708f;
    const float hold = hold_ms(p[3]);
    const int hold_frames = (int)(hold * (kSr / 1000.0f));
    const float c_open = tcoef(0.5f), c_close = tcoef(hold * 0.25f + 5.0f), det_rel = 1.0f - tcoef(5.0f);
    const bool trig_mode = eng_zone(p[4], kMons) == kMonTrig;
    const float a_step = 1000.0f / (atk_ms(p[5]) * kSr);
    const float dk = expf(-6.90776f * 1000.0f / (dec_ms(p[6]) * kSr)), sus = clampp(p[7]) / 127.0f;
    const float rk = expf(-6.90776f * 1000.0f / (dec_ms(p[8]) * kSr));
    const bool st = stereo && inp == kInStereo;
    float pw = 0.0f;
    for (int i = 0; i < kN; ++i) {
      float a, b;
      if (st) a = in[0][i] * gn, b = in[1][i] * gn;
      else a = b = (inp == kInL ? in[0][i] : inp == kInR ? in[1][i] : 0.5f * (in[0][i] + in[1][i])) * gn;
      float m = 0.5f * (a + b);
      pw += m * m;
      float peak = absf(a) > absf(b) ? absf(a) : absf(b);
      if (peak > pk) pk = peak;
      det = peak > det ? peak : det * det_rel;
      if (!gate_on) open = true;
      else if (det > thr) open = true, hold_left = hold_frames;
      else if (det < thr_lo) {
        if (hold_left > 0) --hold_left;
        else open = false;
      }
      gate_g += ((open ? 1.0f : 0.0f) - gate_g) * (open ? c_open : c_close);
      float e = 1.0f;
      if (trig_mode) {
        if (stage == 1) {
          env += a_step;
          if (env >= 1.0f) env = 1.0f, stage = 2;
        } else if (stage == 2) {
          env = sus + (env - sus) * dk;
          if (sus <= 0.0f && env < 1e-4f) env = 0.0f, stage = 0;
        } else if (stage == 3) {
          env *= rk;
          if (env < 1e-4f) env = 0.0f, stage = 0;
        }
        e = env;
      }
      float k = gate_g * e;
      l[i] = a * k;
      r[i] = st ? b * k : l[i];
    }
    blk_pow = pw / (float)kN;
    pk_frames += kN;
    if (pk_frames >= kMeter) {
      in_db10 = (int)(pk > 1e-5f ? lin2db(pk) * 10.0f : -1000.0f);
      pk = 0.0f, pk_frames = 0, tell = true;
    }
  }
  // livein::post on the voice's rows: the limiter (-1 dBFS, instant attack, 50 ms release), the guard's gain, the guard
  void guard(int16_t* l, int16_t* r) {
    const float lim_rel = tcoef(50.0f), kk = 1.0f / (0.7f * 32767.0f);
    float opw = 0.0f;
    for (int i = 0; i < kN; ++i) {
      float xl = l[i], xr = r[i];
      float a = absf(xl) > absf(xr) ? absf(xl) : absf(xr);
      if (a * lim > kCeil) lim = kCeil / a;
      else lim += (1.0f - lim) * lim_rel;
      g += (g_target - g) * g_coef;
      float gg = lim * g;
      xl *= gg, xr *= gg;
      float m = 0.5f * (xl + xr) * kk;
      opw += m * m;
      l[i] = svc::clip16(xl);
      r[i] = svc::clip16(xr);
    }
    float ip = blk_pow * (float)kN;
    switch (gstate) {
      case 0:   // monitor: windows of the input's (after GAIN) and the output's power
        win_in += ip, win_out += opw, win_n += kN;
        if (win_n >= kWin) {
          float idb = 10.0f * log10f(win_in / (float)win_n + 1e-18f), odb = 10.0f * log10f(win_out / (float)win_n + 1e-18f);
          cool = cool > win_n ? cool - win_n : 0;
          if (idb > prev_db + 0.5f) ++rise;
          else if (idb < prev_db - 1.0f) rise = 0;
          high = idb > -6.0f ? high + 1 : 0;
          prev_db = idb;
          win_in = win_out = 0.0f, win_n = 0;
          if (!cool && odb > -50.0f && idb > -30.0f && (rise >= 4 || high >= 6)) {
            gstate = 1, phase = 0, gt = 0, nsub = 0, sub_acc = 0, sub_n = 0;
            g_target = 0.5f, g_coef = tcoef(2.0f);
            ++probes;
          }
        }
        break;
      case 1: {   // a probe: -6 dB for kProbe frames, the input watched in sub-windows after it
        gt += kN;
        if (gt >= kProbe) g_target = 1.0f;
        sub_acc += ip, sub_n += kN;
        if (sub_n >= kSub) sub[nsub++] = sub_acc / (float)sub_n, sub_acc = 0, sub_n = 0;
        if (nsub < kSubs) break;
        int best = -1;   // the dip: kDipW sub-windows quieter than the two on each side, by the most
        float br = 0.0f;
        for (int j = 2; j + kDipW + 2 <= kSubs; ++j) {
          float dip = 0.0f, side = 0.0f;
          for (int k = 0; k < kDipW; ++k) dip += sub[j + k];
          side = sub[j - 2] + sub[j - 1] + sub[j + kDipW] + sub[j + kDipW + 1];
          dip /= (float)kDipW, side *= 0.25f;
          float ratio = side / (dip + 1e-18f);
          if (ratio > br) br = ratio, best = j;
        }
        bool dipped = best >= 0 && br > 2.5f;
        if (dipped && phase == 0) {   // again: a loop puts the dip at the same place
          phase = 1, lag0 = best, gt = 0, nsub = 0, sub_acc = 0, sub_n = 0;
          g_target = 0.5f;
          ++probes;
        } else if (dipped && best - lag0 <= 1 && lag0 - best <= 1) {   // a loop: mute
          gstate = 2, gt = 0, g_target = 0.0f, g_coef = tcoef(10.0f);
          ++trips, tell = true;
        } else {
          gstate = 0, g_target = 1.0f, cool = kCoolOk, rise = high = 0;
          win_in = win_out = 0.0f, win_n = 0;
        }
        break;
      }
      case 2:   // muted
        gt += kN;
        if (gt >= kMuteFrames) gstate = 3, gt = 0, g_target = 1.0f, g_coef = tcoef(150.0f), tell = true;
        break;
      default:   // recovering
        gt += kN;
        if (gt >= kRecoverFrames) {
          gstate = 0, g_coef = tcoef(2.0f), cool = kCoolTrip, rise = high = 0;
          win_in = win_out = 0.0f, win_n = 0, prev_db = -180.0f;
        }
    }
  }
  bool render(int16_t* l, int16_t* r, bool st, const float (*in)[kN]) {
    float a[kN], b[kN];
    int16_t other[kN];
    input(in, a, b, st);
    svc::rows07(a, l, other, kN);
    svc::rows07(b, r, other, kN);
    guard(l, r);
    if (tell) tell = false, send_status();
    return sounding();
  }
};

using Inst = svc::Runner<Live, 2>;

void* make(const exb_make* m) {
  if (m->rate != 48000 || m->mem_bytes < sizeof(Inst)) return nullptr;
  void* mem = exb_alloc(sizeof(Inst));
  if (!mem) return nullptr;
  Inst* x = new (mem) Inst();
  x->ctx.seed();
  x->m.init();
  return x;
}
int process(void* inst, const exb_block* b) { return static_cast<Inst*>(inst)->process(b); }
// The worst state (Q32): stereo, the gate, TRIG's envelope at its sustain, a probe of the guard running. Every state costs
// about the same: no path here depends on the input's level but the gate's branch.
void stress(void* inst) {
  Live& x = static_cast<Inst*>(inst)->m;
  const float k[9] = {127, 80, 40, 64, 127, 64, 64, 100, 64};
  for (int i = 0; i < 9; ++i) x.p[i] = k[i];
  x.stage = 2, x.env = 1.0f, x.gstate = 1, x.g_target = 0.5f;
}

const exb_render kRender = {EXB_IF, nullptr, make, process, stress, nullptr};

}  // namespace

EXB_DESC = {.name = "LIVE IN", .version = 1, .kind = EXB_KIND_RENDER, .in_count = 2, .out_count = 2, .queue = 64,
            .inst_bytes = sizeof(Inst) + 64, .latency = svc::kBlock};
EXB_PORTS = {{"AUDIO IN L", 0}, {"AUDIO IN R", EXB_PORT_PAIR}, {"OUT L", 0}, {"OUT R", EXB_PORT_PAIR}};
#define P(n, d) {.name = n, .def = (uint16_t)((d) * 128), .mod = EXB_MOD_CONT, .lo = 0, .hi = 16383}
EXB_PARAMS = {P("INPT", 127), P("GAIN", 64), P("GATE", 0), P("HOLD", 0), P("MON", 0), P("ATK", 0), P("DEC", 64),
              P("SUS", 127), P("REL", 40), P("P10", 0), P("P11", 0), P("P12", 0), P("P13", 0), P("P14", 0), P("P15", 0),
              P("P16", 0), {.name = "OUT ST", .def = 0, .mod = EXB_MOD_OFF, .steps = 2, .lo = 0, .hi = 16383}};
EXB_ENTRY { return &kRender; }
