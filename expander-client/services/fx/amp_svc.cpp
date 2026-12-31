// SPDX-License-Identifier: GPL-3.0-or-later
// services/fx/amp_svc.cpp - see amp_svc.h. The audio side is core/fx/amp.cpp's one(), take(), service() and run()
// (sidecar-firmware ace19d7), on this instance's own slots. Built without SVC_AMP there
// is no AMP: the services without it pass the slot's signal on.
#include "fx/amp.h"
#include "fx/insert.h"
#include "host.h"

#ifdef SVC_AMP
#include "amp_svc.h"

namespace fxs {

namespace {
enum { kMsgWeights = 2, kMsgPlay = 3, kMsgDry = 4 };
enum { kPlays = 0, kBad = 1, kCap = 2 };
inline float db_gain(float db) { return core::ins::fast_exp2(db * 0.16609640f); }   // 10^(db / 20)
void answer(int slot, int what) {
  const uint8_t d[3] = {kMsgPlay, (uint8_t)slot, (uint8_t)what};
  exb_send(EXB_CONTROL_OF(req::kModulation), EXB_EV_MSG, 0, 0, d, 3, 0);
}
// m frames of u into o, which holds a whole tile: the engine runs one 16-frame tile and moves on by m. Its loops for the
// frames past a whole tile cost about as much a frame as a tile does, and the Rytm's block of 14 is never whole.
void model(AmpInst& I, const float* u, float* o, int m) {
  constexpr int kTile = NAM_A2LITE_MAX_BUFFER_SIZE;
  float v[kTile] = {0};
  memcpy(v, u, sizeof(float) * (size_t)m);
  const float* in[1] = {v};
  float* out[1] = {o};
  nam_a2lite_process_part(&I.e, in, out, kTile, m);
}
}  // namespace

void synthetic_weights(float* w, uint32_t seed) {
  uint32_t r = seed * 2654435761u + 12345u;
  for (int i = 0; i < kWeights; ++i) {
    r = r * 1664525u + 1013904223u;
    w[i] = ((float)(r >> 8) * (1.0f / 8388608.0f) - 1.0f) * 0.35f;
  }
  w[kWeights - 1] = 0.6f;   // the head's scale
}

void Amp::drop(Row& r) {
  if (r.cur >= 0) pool[r.cur].used = false;
  if (r.from >= 0) pool[r.from].used = false;
  if (r.next >= 0) pool[r.next].used = false;
  r.cur = r.from = r.next = -1, r.fade = 0, r.played = false;
}
int Amp::take_inst() {
  for (int i = 0; i < n; ++i)
    if (!pool[i].used) return pool[i].used = true, i;
  return -1;
}

void Amp::msg(const uint8_t* d, int len, const uint8_t* pairs) {
  if (len >= 8 && d[0] == kMsgWeights) {
    const int first = d[2] | d[3] << 8, count = (len - 4) / 4;
    if (first + count > kWeights) return;
    memcpy(w + first, d + 4, sizeof(float) * (size_t)count);
    for (int i = first; i < first + count; ++i) got[i >> 3] |= (uint8_t)(1u << (i & 7));
    return;
  }
  if (len < 2 || d[1] >= kAmpSlots) return;
  const int s = d[1];
  if (d[0] == kMsgDry) {
    ntodo = 0;
    for (int k = s; k < 2 * kAmpSlots; k += kAmpSlots) {
      Row& r = row[k];
      if (!r.ran || r.cur < 0) {
        drop(r);
        continue;
      }
      if (r.from >= 0) pool[r.from].used = false;   // it plays: out over the crossfade
      if (r.next >= 0) pool[r.next].used = false;
      r.from = r.cur, r.cur = r.next = -1, r.fade = kXfade;
    }
  } else if (d[0] == kMsgPlay) {
    bool ok = true;
    for (int i = 0; i < kWeights; ++i) ok = ok && (got[i >> 3] >> (i & 7) & 1) && w[i] - w[i] == 0.0f;
    if (!ok) return answer(s, kBad);
    memset(got, 0, sizeof got);
    ntodo = 0;
    const int rows = pairs && pairs[s] ? 2 : 1;
    if (rows == 1) drop(row[kAmpSlots + s]);
    // the cap: what plays or gets warm elsewhere; a slot that is not AMP now gives its capture up first
    int others = 0;
    for (int k = 0; k < 2 * kAmpSlots; ++k)
      if (k % kAmpSlots != s) others += row[k].cur >= 0 || row[k].next >= 0;
    for (int k = 0; k < 2 * kAmpSlots && others + rows > cap; ++k)
      if (k % kAmpSlots != s && !row[k].ran && (row[k].cur >= 0 || row[k].next >= 0)) drop(row[k]), --others;
    if (others + rows > cap) return answer(s, kCap);
    for (int k = 0; k < rows; ++k) todo[ntodo++] = (int8_t)(s + k * kAmpSlots);
  }
}

// row k's engine from the weights that arrived, to be warmed up. False: every engine plays or fades, a little later
bool Amp::start(int k) {
  Row& r = row[k];
  if (r.next >= 0) pool[r.next].used = false, r.next = -1;
  const int i = take_inst();
  if (i < 0) return false;
  AmpInst& I = pool[i];
  nam_a2lite_load_weights(&I.w, w, kWeights);
  nam_a2lite_init(&I.e, &I.w, &I.st);
  I.warm = 0, r.next = (int8_t)i;
  return true;
}

void Amp::begin() {
  for (int k = 0; k < 2 * kAmpSlots; ++k) {
    Row& r = row[k];
    if (!r.ran) {   // nothing plays it: a fade left half-way finishes, a warm capture is taken at once
      if (r.fade > 0) {
        if (r.from >= 0) pool[r.from].used = false;
        r.fade = 0, r.from = -1;
      }
      if (r.next < 0 && r.cur >= 0 && r.played) {   // the slot left AMP: its capture from clean for the next time
        AmpInst& I = pool[r.cur];
        nam_a2lite_reset(&I.e);
        I.warm = 0, r.next = r.cur, r.cur = -1, r.played = false;
      }
      if (r.next >= 0 && pool[r.next].warm >= AmpInst::kReady) {
        if (r.cur >= 0) pool[r.cur].used = false;
        r.cur = r.next, r.next = -1, r.played = false;
      }
    }
    r.ran = false;
  }
}

bool Amp::busy() const {
  bool b = ntodo > 0;
  for (int k = 0; k < 2 * kAmpSlots; ++k) b = b || row[k].next >= 0;
  return b;
}

void Amp::step(int frames) {   // one engine at a time: a block of silence costs what a block of sound does
  int k = 0;
  while (k < 2 * kAmpSlots && (row[k].next < 0 || pool[row[k].next].warm >= AmpInst::kReady)) ++k;
  if (k == 2 * kAmpSlots) {
    if (!ntodo || !start(todo[0])) return;
    k = todo[0];
    for (int j = 1; j < ntodo; ++j) todo[j - 1] = todo[j];
    --ntodo;
  }
  AmpInst& I = pool[row[k].next];
  float z[NAM_A2LITE_MAX_BUFFER_SIZE] = {0}, o[NAM_A2LITE_MAX_BUFFER_SIZE];
  while (frames > 0 && I.warm < NAM_A2LITE_PREWARM_SAMPLES) {
    int m = NAM_A2LITE_PREWARM_SAMPLES - I.warm;
    m = m > NAM_A2LITE_MAX_BUFFER_SIZE ? NAM_A2LITE_MAX_BUFFER_SIZE : m;
    m = m > frames ? frames : m;
    model(I, z, o, m);
    I.warm += m, frames -= m;
  }
  if (I.warm == NAM_A2LITE_PREWARM_SAMPLES) {
    model(I, z, o, 1);   // the steady output for silence: taken off in one()
    I.dc0 = o[0], I.warm = AmpInst::kReady;
    answer(k % kAmpSlots, kPlays);
  }
}

void Amp::ready_all(uint32_t seed) {
  synthetic_weights(w, seed);
  for (int k = 0; k < cap && k < kAmpSlots; ++k) {
    start(k);
    while (pool[row[k].next].warm < AmpInst::kReady) step(NAM_A2LITE_MAX_BUFFER_SIZE);
    row[k].cur = row[k].next, row[k].next = -1;
  }
  start(0);
  pool[row[0].next].warm = -0x40000000;   // a change under way for as long as the timing runs
}

// one capture over u[m] (mono) into y: GAIN in front, the DC block, TONE and LEV after it
void Amp::one(int k, const float* p, const float* u, float* y0, int m) {
  float o[NAM_A2LITE_MAX_BUFFER_SIZE];   // (model() writes all of it)
  Row& a = row[k];
  a.ran = true;
  if (a.next >= 0 && a.fade <= 0 && pool[a.next].warm >= AmpInst::kReady)
    a.from = a.cur, a.cur = a.next, a.next = -1, a.fade = kXfade, a.played = false;
  if (a.cur >= 0 || a.from >= 0) {
    float g = db_gain(-18.0f + 36.0f * p[1]), v[NAM_A2LITE_MAX_BUFFER_SIZE];
    for (int i = 0; i < m; ++i) v[i] = u[i] * g;
    auto play = [&](int inst, float* q) {
      if (inst < 0) {   // dry where a side has none
        memcpy(q, u, sizeof(float) * (size_t)m);
        return;
      }
      model(pool[inst], v, q, m);
      const float d = pool[inst].dc0;
      for (int i = 0; i < m; ++i) q[i] -= d;
    };
    play(a.cur, o);
    a.played = true;
    if (a.fade > 0) {
      float q[NAM_A2LITE_MAX_BUFFER_SIZE];
      play(a.from, q);
      for (int i = 0; i < m; ++i) {
        float w1 = 1.0f - (float)(a.fade - i) * (1.0f / kXfade);   // the new side's share
        w1 = w1 < 0.0f ? 0.0f : w1;
        o[i] = q[i] + w1 * (o[i] - q[i]);
      }
      a.fade = (int16_t)(a.fade - m);
      if (a.fade <= 0) {
        if (a.from >= 0) pool[a.from].used = false;
        a.fade = 0, a.from = -1;
      }
    }
  } else {
    memcpy(o, u, sizeof(float) * (size_t)m);
  }
  const float t = core::ins::clampf((p[2] * 127.0f - 64.0f) * (1.0f / 63.0f), -1.0f, 1.0f);
  const float gl = core::ins::fast_exp2(-t), gh = core::ins::fast_exp2(t), lev = db_gain(-36.0f + 42.0f * p[3]);
  const float al = 0.0815f;            // 1 - exp(-2 pi 650 / 48000)
  const float R = 0.99934585f;         // 1 - 2 pi 5 / 48000
  float lp = a.lp, dx = a.dcx, dy = a.dcy;
  for (int i = 0; i < m; ++i) {
    float z = o[i] - dx + R * dy;
    dx = o[i], dy = z;
    lp += al * (z - lp);
    y0[i] = (gl * lp + gh * (z - lp)) * lev;
  }
  a.lp = core::ins::flush(lp), a.dcx = core::ins::flush(dx), a.dcy = core::ins::flush(dy);
}

}  // namespace fxs

// insert.h's two calls. Chain c's slot s is slot 2c + s; a slot that is an L/R pair (Host::pair) runs a capture a side
namespace core {
namespace amp {

void fresh(int c, int s) {
  fxs::Amp* a = fxs::cur()->amp;
  if (!a) return;
  for (int k = 2 * c + s; k < 2 * fxs::kAmpSlots; k += fxs::kAmpSlots) a->row[k].lp = a->row[k].dcx = a->row[k].dcy = 0;
}

void run(int c, int s, const float* p, const float* x, const float* r, float* y0, float* y1, int m) {
  const fxs::Host* h = fxs::cur();
  fxs::Amp* a = h->amp;
  const int k = 2 * c + s;
  float u[NAM_A2LITE_MAX_BUFFER_SIZE];
  if (r && h->pair && h->pair[k]) {
    for (int i = 0; i < m; ++i) u[i] = ins::flush(x[i]);
    a->one(k, p, u, y0, m);
    for (int i = 0; i < m; ++i) u[i] = ins::flush(r[i]);
    a->one(fxs::kAmpSlots + k, p, u, y1, m);
    return;
  }
  for (int i = 0; i < m; ++i) u[i] = ins::flush(r ? 0.5f * (x[i] + r[i]) : x[i]);   // AMP is mono
  a->one(k, p, u, y0, m);
  if (r) memcpy(y1, y0, sizeof(float) * (size_t)m);
}

}  // namespace amp
}  // namespace core

#else   // a service with no AMP: TYPE 9 never reaches a slot (chain.h), so nothing calls these

namespace core {
namespace amp {
void fresh(int, int) {}
void run(int, int, const float*, const float* x, const float* r, float* y0, float* y1, int m) {
  for (int i = 0; i < m; ++i) y0[i] = x[i];
  if (r)
    for (int i = 0; i < m; ++i) y1[i] = r[i];
}
}  // namespace amp
}  // namespace core

#endif

fxs::Host* fxs::g_cur[EXB_CORES];
fxs::Host fxs::g_none;
