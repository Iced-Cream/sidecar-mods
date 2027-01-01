// SPDX-License-Identifier: GPL-3.0-or-later
// services/daisy/daisy_svc.cpp - DAISYSP as a render service (port plan WP1.1). Replaces, for this machine,
// sidecar-firmware ace19d7 core/voices.cpp: voices_init's DAISYSP setup, voice_report's path for it, play_mono's
// DAISYSP branch and render_voices' DAISYSP render. The engine (rytm::DaisyEngine over Electrosmith's DaisySP) is
// upstream's, unchanged, in upstream/engines/DaisySP. DSP SAMPLE, which runs the same resonator over a sample, is a
// service of its own.
//
// Parameters, as the Rytm's DAISYSP page: P1 ENG (MODAL STRING RESON, 3 zones) P2 STR P3 BRI P4 DMP P5 INP P6 EXC
// P7 TUN P8 LEV; P9..P16 unused, then OUT ST (16) and a UNISON stack's three (../common/svc.h Stack). INP picks INT or an analog voice: the Rytm's voice audio does not reach the engine
// (upstream's comment), so every INP plays the built-in strike, as in 0.5.3.
#include <new>

#include "svc.h"
#include "DaisySP.h"

namespace {

inline int eng_zone(float p, int n) {   // machines.h
  int v = (int)p;
  v = v < 0 ? 0 : v > 127 ? 127 : v;
  int z = (v * n) >> 7;
  return z >= n ? n - 1 : z;
}

struct Daisy {
  rytm::DaisyEngine engine;
  float p[16];
  svc::Stack stack;                  // UNISON
  float note, target, level;
  bool live, trig;

  void init() {
    static const float kInit[16] = {45, 64, 64, 64, 64, 64, 64, 100, 64, 64, 0, 0, 0, 120, 0, 100};   // voices_init's
    for (int k = 0; k < 16; ++k) p[k] = kInit[k];
    note = target = 48;
    level = 0.8f;
    live = trig = false;
    engine.Init(48000.0f);
  }
  void event(const svc::Ev& e) {
    switch (e.type) {
      case EXB_EV_PARAM:
        if (e.a < 16) p[e.a] = (float)e.b / 128.0f;
        break;
      case EXB_EV_TRIG: {   // play_mono's DAISYSP branch: TUN in semitones
        note = target = e.a + roundf(p[6] - 64) + stack.semis;
        float l = (e.b < 1 ? 1 : e.b) / 127.0f * p[7] / 127.0f;
        level = l < 0 ? 0 : (l > 1 ? 1 : l);   // LEV 0: silence (no floor)
        trig = true;
        live = true;
        break;
      }
      case EXB_EV_RESET:
        live = trig = false;
        break;
      default:   // RELEASE: the resonator rings out (voice_note_off does nothing for DAISYSP)
        break;
    }
  }
  void settle() {}
  void msg(int, const uint8_t*, int) {}
  bool sounding() const { return live; }
  bool render(int16_t* l, int16_t* r, bool) {
    if (!live) {
      for (int s = 0; s < svc::kBlock; ++s) l[s] = r[s] = 0;
      return false;
    }
    float o[svc::kBlock];
    int model = eng_zone(p[0], rytm::DaisyEngine::MODELS);
    engine.Render(model, note, p[1] / 127.0f, p[2] / 127.0f, p[3] / 127.0f, 0.8f, p[5] / 127.0f, trig, level, o, svc::kBlock);
    trig = false;
    svc::rows07(o, l, r, svc::kBlock);
    return true;
  }
};

using Inst = svc::Runner<Daisy>;

void* make(const exb_make* m) {
  if (m->rate != 48000 || m->mem_bytes < sizeof(Inst)) return nullptr;
  void* mem = exb_alloc(sizeof(Inst));
  if (!mem) return nullptr;
  Inst* x = new (mem) Inst();
  x->ctx.seed();
  x->m.init();
  x->ctx.seed();
  return x;
}
int process(void* inst, const exb_block* b) { return static_cast<Inst*>(inst)->process(b); }
// The worst state (Q32): STRING (the costliest of the three models in upstream's bench rows) struck hard, the
// longest ring (DMP 0) and the brightest exciter
void stress(void* inst) {
  Inst* x = static_cast<Inst*>(inst);
  svc::Ctx* saved = svc::cur();
  svc::enter(&x->ctx);
  Daisy& d = x->m;
  d.p[0] = 64, d.p[1] = 127, d.p[2] = 127, d.p[3] = 0, d.p[5] = 127, d.p[7] = 127;
  svc::Ev t = {0, EXB_EV_TRIG, 36, 127};
  d.event(t);
  svc::enter(saved);
}

const exb_render kRender = {EXB_IF, nullptr, make, process, stress, nullptr};

}  // namespace

EXB_DESC = {.name = "DAISYSP", .version = 1, .kind = EXB_KIND_RENDER, .out_count = 2, .queue = 64,
            .inst_bytes = sizeof(Inst) + 64};
EXB_PORTS = {{"OUT L", 0}, {"OUT R", EXB_PORT_PAIR}};
#define P(n, d) {.name = n, .def = (uint16_t)((d) * 128), .mod = EXB_MOD_CONT, .lo = 0, .hi = 16383}
EXB_PARAMS = {P("ENG", 45), P("STR", 64), P("BRI", 64), P("DMP", 64), P("INP", 64), P("EXC", 64), P("TUN", 64),
              P("LEV", 100), P("P9", 64), P("P10", 64), P("P11", 0), P("P12", 0), P("P13", 0), P("P14", 120), P("P15", 0),
              P("P16", 100), {.name = "OUT ST", .def = 0, .mod = EXB_MOD_OFF, .steps = 2, .lo = 0, .hi = 16383},
              {.name = "DETUNE", .def = 8192, .mod = EXB_MOD_OFF, .lo = 0, .hi = 16383},
              {.name = "SIDE", .def = 8192, .mod = EXB_MOD_OFF, .lo = 0, .hi = 16383},
              {.name = "POOL", .def = 0, .mod = EXB_MOD_OFF, .steps = 2, .lo = 0, .hi = 16383}};
EXB_ENTRY { return &kRender; }
