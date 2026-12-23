// SPDX-License-Identifier: GPL-3.0-or-later
// services/fx/sends.cpp - see sends.h, and the globals upstream's headers expect (insert.h's send_insert, send_fx.h's
// hooks for user effects: the plugin is an instance of its own, whose sound comes in by two inputs of SEND FX).
#include "fx/insert.h"
#include "host.h"

#if defined(SVC_SENDS) || defined(SVC_SENDFX)
#include "fx/send_fx.h"
namespace core {
namespace fx {
#ifdef SVC_SENDFX   // always there: with no plugin its inputs are silent
static bool ready(int) { return true; }
static void run(int, int, const float*, int n, float (*y)[2], const uint8_t*) {
  const fxs::Host* h = fxs::cur();
  if (h->user[0])
    for (int i = 0; i < n; ++i) y[i][0] += h->user[0][i], y[i][1] += h->user[1][i];
}
bool (*user_ready)(int) = ready;
void (*user_run)(int, int, const float*, int, float (*)[2], const uint8_t*) = run;
#else
bool (*user_ready)(int) = nullptr;
void (*user_run)(int, int, const float*, int, float (*)[2], const uint8_t*) = nullptr;
#endif
void (*user_fresh_req)(int, int) = nullptr;
bool (*user_fresh_done)(int, int) = nullptr;
volatile uint16_t kit_tag[kSlots] = {};
UserFx user[kUserSlots] = {};
#ifdef SVC_SENDFX   // FX slot 0's return through the instance's own chain; elsewhere SendFx::Process never runs
static void bus(int, float (*y)[2], int n) {
  fxs::Host* h = fxs::cur();
  if (h->bus) h->bus(h, y, n);
}
void (*bus_insert)(int, float (*)[2], int) = bus;
#else
void (*bus_insert)(int, float (*)[2], int) = nullptr;
#endif
}  // namespace fx
}  // namespace core
#endif

#ifdef SVC_SENDS
#include "sends.h"
namespace fxs {

using namespace core;

static constexpr uint8_t kSendId[ins::kAllTypes - ins::kTypes] = {fx::kChorus, fx::kComb, fx::kTape, fx::kRings, fx::kCloudSeed, fx::kHalo};
static inline bool is_send(int t) { return t >= ins::kTypes && t < ins::kAllTypes; }

bool Sends::init(const ins::Engine* e_, const ins::Control* k_, const uint8_t* mix_, int slots) {
  e = e_, k = k_, mix = mix_;
  for (int i = 0; i < kUnits; ++i) {
    void* m = 2 * i < slots ? exb_alloc(sizeof(fx::SendFx)) : nullptr;
    if (2 * i < slots && !m) return false;
    u[i] = m ? new (m) fx::SendFx(48000.0f) : nullptr;
  }
  return true;
}

void Sends::insert(int c, int s, const float* p, const float* x, const float* r, float* y0, float* y1, int m) {
  const int i = 2 * c + s, t = e->slot(c, s).cur;   // (the TYPE playing, also while it fades out)
  float in[ins::kChunk], w[ins::kChunk][2];
  fx::SendFx& f = *u[i / 2];
  const int fs = i % 2;
  const bool want = is_send(k->type[c][s]);
  if (want && !run[i]) run[i] = true, f.Drop(fs);   // from clean, never the last TYPE's tail
  for (int j = 0; j < m; ++j) in[j] = r ? 0.5f * (x[j] + r[j]) : x[j];
  fx::Control& kc = ctl[i / 2];
  kc.knob[fs][0] = is_send(t) ? kSendId[t - ins::kTypes] : (uint8_t)fx::kOff;
  kc.knob[fs][1] = 0;
  for (int q = 0; q < ins::kParams; ++q) kc.knob[fs][2 + q] = (uint8_t)(p[q] * 127.0f + 0.5f);
  kc.kill = kill, kc.clock = clock;
  f.Insert(fs, in, m, w, kc);
  const float tgt = ins::knob01(mix[i]);
  if (!set[i]) g[i] = tgt, set[i] = true;
  const float a = g[i], b = a + (tgt - a) * ((float)m / ((float)m + 144.0f));   // 3 ms a chunk, as a slot's params
  g[i] = fabsf(b - tgt) < 1e-4f ? tgt : b;
  const float d = (g[i] - a) / (float)m;
  float q = a;
  for (int j = 0; j < m; ++j) {
    q += d;
    y0[j] = x[j] + q * (w[j][0] - x[j]);
    if (r) y1[j] = r[j] + q * (w[j][1] - r[j]);
  }
  if (!want && e->slot(c, s).feed1 <= 0.0f) run[i] = false;   // the fade-out is done: the next TYPE starts from clean
}

}  // namespace fxs

static void send_run(int c, int s, const float* p, const float* x, const float* r, float* y0, float* y1, int m) {
  fxs::Sends* q = fxs::cur()->sends;
  if (q) return q->insert(c, s, p, x, r, y0, y1, m);
  for (int j = 0; j < m; ++j) y0[j] = x[j];
  if (r)
    for (int j = 0; j < m; ++j) y1[j] = r[j];
}
void (*core::ins::send_insert)(int, int, const float*, const float*, const float*, float*, float*, int) = send_run;
#else
void (*core::ins::send_insert)(int, int, const float*, const float*, const float*, float*, float*, int) = nullptr;
#endif
