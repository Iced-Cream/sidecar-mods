// SPDX-License-Identifier: GPL-3.0-or-later
// services/plaits/plaits_svc.cpp - PLAITS as a render service (port plan WP1.1). Replaces, for this machine,
// sidecar-firmware ace19d7 core/voices.cpp: voices_init's voice setup, apply(), voice_report's PLAITS path,
// play_mono's PLAITS branch and render_voices' PLAITS render. The engine (Mutable Instruments' Plaits) is upstream's,
// unchanged, in upstream/engines/Plaits.
//
// Parameters, as the Rytm's PLAITS page: P1 ENG (17 zones, machines.h kPlaitsModels) P2 HRM P3 TIM P4 MOR P5 DEC
// P6 COL P7 TUN P8 LEV / P9 FM P10 FIN P11 AUX P12 TMD P13 MMD P14 VEL P15 GLD P16 VOL. Then OUT ST
// (16) and a UNISON stack's three (../common/svc.h Stack).
#include <new>

#include "svc.h"
#include "plaits/dsp/voice.h"
#include "stmlib/utils/buffer_allocator.h"

namespace {

constexpr int kEngs = 17;   // machines.h kPlaitsEngs, kPlaitsModels
constexpr uint8_t kModels[kEngs] = {0, 1, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 18, 19, 20};
inline int eng_zone(float p, int n) {   // machines.h
  int v = (int)p;
  v = v < 0 ? 0 : v > 127 ? 127 : v;
  int z = (v * n) >> 7;
  return z >= n ? n - 1 : z;
}

struct Plaits {
  alignas(32) char scratch[16384];   // voices.cpp shared[vi]: Plaits' scratch
  plaits::Voice voice;
  plaits::Patch patch;
  plaits::Modulations mod;
  float p[16];
  svc::Stack stack;                  // UNISON
  float target, note, level;
  bool live, trig;

  void init() {
    stmlib::BufferAllocator allocator(scratch, sizeof scratch);
    voice.Init(&allocator);
    memset(&patch, 0, sizeof patch);
    memset(&mod, 0, sizeof mod);
    static const float kInit[16] = {45, 64, 64, 64, 64, 64, 64, 100, 64, 64, 0, 0, 0, 120, 0, 100};
    for (int k = 0; k < 16; ++k) p[k] = kInit[k];
    settle();
    note = target = 48;
    level = 0.8f;
    mod.trigger_patched = true;
    live = trig = false;
  }
  void settle() {   // voices.cpp apply()
    patch.frequency_modulation_amount = (p[8] - 64) / 64.0f;
    patch.timbre_modulation_amount = p[11] / 127.0f;
    patch.morph_modulation_amount = p[12] / 127.0f;
    patch.engine = kModels[eng_zone(p[0], kEngs)];
    patch.harmonics = p[1] / 127.0f;
    patch.timbre = p[2] / 127.0f;
    patch.morph = p[3] / 127.0f;
    patch.decay = p[4] / 127.0f;
    patch.lpg_colour = p[5] / 127.0f;
  }
  void play(int n, int vel) {   // play_mono's PLAITS branch
    target = n + roundf(p[6] - 64) + (p[9] - 64) / 64.0f + stack.semis;
    if (p[14] <= 0) note = target;
    float sens = p[13] / 127.0f;
    float l = (1 - sens + sens * (vel < 1 ? 1 : vel) / 127.0f) * p[7] / 127.0f;
    level = l < 0 ? 0 : (l > 1 ? 1 : l);
    trig = true;
    live = true;
  }
  void event(const svc::Ev& e) {
    switch (e.type) {
      case EXB_EV_PARAM:
        if (e.a < 16) p[e.a] = (float)e.b / 128.0f;
        break;
      case EXB_EV_TRIG:
        settle();   // the report's knobs first, as voice_report's apply() before play_mono
        play(e.a, (int)e.b);
        break;
      case EXB_EV_RESET:   // the box's stream came back: no held note (PLAITS holds none; its tail goes)
        live = trig = false;
        break;
      default:   // RELEASE: PLAITS has no gate (voice_note_off does nothing for it)
        break;
    }
  }
  void msg(int, const uint8_t*, int) {}
  bool render(int16_t* l, int16_t* r, bool) {   // render_voices' PLAITS branch
    if (!live) {
      for (int s = 0; s < svc::kBlock; ++s) l[s] = r[s] = 0;
      return false;
    }
    plaits::Voice::Frame f[svc::kBlock];
    if (p[14] > 0) {   // GLD: up to 0.5 s
      float k = svc::kBlock / 48000.0f / (0.002f + p[14] / 127.0f * 0.5f);
      note += (target - note) * (k > 1 ? 1 : k);
    }
    patch.note = note;
    mod.level = level;
    mod.trigger = trig ? 1.0f : 0.0f;
    trig = false;
    voice.Render(patch, mod, f, svc::kBlock);
    float aux = p[10] / 127.0f, gain = p[15] / 100.0f * 0.7f * level;
    for (int s = 0; s < svc::kBlock; ++s) l[s] = r[s] = svc::clip16((f[s].out * (1 - aux) + f[s].aux * aux) * gain);
    return true;
  }
  bool sounding() const { return live; }
};

using Inst = svc::Runner<Plaits>;

void* make(const exb_make* m) {
  if (m->rate != 48000 || m->mem_bytes < sizeof(Inst)) return nullptr;   // upstream's engines are 48 kHz
  void* mem = exb_alloc(sizeof(Inst));
  if (!mem) return nullptr;
  Inst* x = new (mem) Inst();
  x->ctx.seed();
  x->m.init();
  x->ctx.seed();   // the generators from their first state after Init (WP1.1's reference renders do the same)
  return x;
}
int process(void* inst, const exb_block* b) { return static_cast<Inst*>(inst)->process(b); }
// The worst state (Q32): the costliest of the 17 models in the stress table (tests/refs/stress.py: model 12, the
// additive HARMONIC, about 3.5x the next; upstream's spike3 found the same), struck with DEC longest and the
// modulation amounts up, so the timed blocks run the engine with its LPG open.
void stress(void* inst) {
  Inst* x = static_cast<Inst*>(inst);
  svc::Ctx* saved = svc::cur();
  svc::enter(&x->ctx);
  Plaits& m = x->m;
  for (int k = 0; k < 16; ++k) m.p[k] = 64;
  m.p[0] = 69;           // zone 9 of 17: model 12 (HARMONIC)
  m.p[4] = 127;          // DEC: the longest decay, so the timed second stays loud
  m.p[11] = m.p[12] = 127;
  m.settle();
  m.play(60, 127);
  svc::enter(saved);
}

const exb_render kRender = {EXB_IF, nullptr, make, process, stress, nullptr};

}  // namespace

EXB_DESC = {.name = "PLAITS", .version = 1, .kind = EXB_KIND_RENDER, .out_count = 2, .queue = 64,
            .inst_bytes = sizeof(Inst) + 64};
EXB_PORTS = {{"OUT L", 0}, {"OUT R", EXB_PORT_PAIR}};
#define P(n, d) {.name = n, .def = (uint16_t)((d) * 128), .mod = EXB_MOD_CONT, .lo = 0, .hi = 16383}
EXB_PARAMS = {P("ENG", 45), P("HRM", 64), P("TIM", 64), P("MOR", 64), P("DEC", 64), P("COL", 64), P("TUN", 64),
              P("LEV", 100), P("FM", 64), P("FIN", 64), P("AUX", 0), P("TMD", 0), P("MMD", 0), P("VEL", 120),
              P("GLD", 0), P("VOL", 100), {.name = "OUT ST", .def = 0, .mod = EXB_MOD_OFF, .steps = 2, .lo = 0, .hi = 16383},
              {.name = "DETUNE", .def = 8192, .mod = EXB_MOD_OFF, .lo = 0, .hi = 16383},
              {.name = "SIDE", .def = 8192, .mod = EXB_MOD_OFF, .lo = 0, .hi = 16383},
              {.name = "POOL", .def = 0, .mod = EXB_MOD_OFF, .steps = 2, .lo = 0, .hi = 16383}};
EXB_ENTRY { return &kRender; }
