// SPDX-License-Identifier: GPL-3.0-or-later
// services/md/md_svc.cpp - MD as a render service (port plan WP1.1). Replaces, for this machine, sidecar-firmware
// ace19d7 core/md/md.cpp (init, enter, knobs_of, set_of, report, params, trig, render) and voice_report's MD path in
// core/voices.cpp. The drum machine is upstream's, unchanged: mdkit's voices with the MD plugin's glue, compiled as
// the core's built-in (upstream/engines/MDKit/mdk_builtin.c). The Rytm's labels for MD (md.cpp's on_ask: the user
// slots' 19 / 1A / 1B) are the control side's and are not here.
//
// Parameters, as the Rytm's MD page (0021's machine 42): P1..P8 the TYPE's controls, P9 ENGINE (FM PI TRX), P10 TYPE,
// P11 LEV; P12..P16 unused. LAYOUT (a switch, as OUT ST) says which page the box's report came from: on (the default) MD's own, the report
// tagged kLayoutTag; off DIGIDRUM's old page, P1 its ENG in 11 zones mapped onto ENGINE / TYPE (md.cpp's legacy map).
// The control service that reads the box's reports sets LAYOUT from the report's sound tag.
#include <new>
#include <string.h>

#include "svc.h"

extern "C" {
#include "glue/md_tables.h"
#include "glue/rmp/rmp_api.h"
extern const rmp_plugin mdk_builtin_entry;
int mdk_builtin_types(void);
int mdk_builtin_default(int t, int k);
}

namespace {

constexpr int kSets = 30;
constexpr uint32_t kStateMax = 26624;   // mdk_builtin_entry.state_bytes (25968 on AArch64 and x86-64), checked at make
constexpr int kLayoutParam = 17;        // after P1..P16 and OUT ST

inline int eng_zone(float p, int n) {   // machines.h
  int v = (int)p;
  v = v < 0 ? 0 : v > 127 ? 127 : v;
  int z = (v * n) >> 7;
  return z >= n ? n - 1 : z;
}
int zone(float f, int n) {   // mdk.c's
  int z = f >= 0.0f && f <= 127.0f ? (int)f : f > 127.0f ? 127 : 0;
  return (z * n) >> 7;
}
int lo(int z, int n) { return (z * 128 + n - 1) / n; }
int engine_of(int set) {
  int e = 0;
  while (e + 1 < MDT_ENGINES && set >= mdt_base[e + 1]) ++e;
  return e;
}
struct Legacy {
  uint8_t set, keep;
};
const Legacy kLegacy[11] = {{0, 7}, {1, 7}, {2, 7}, {3, 7}, {4, 7}, {5, 7}, {6, 7}, {7, 7}, {21, 3}, {22, 3}, {27, 6}};

void knobs_of(const float* p, int np, bool md_layout, float q[16]) {   // md.cpp's
  for (int k = 0; k < 16; ++k) q[k] = 0;
  if (md_layout) {
    for (int k = 0; k < 16 && k < np; ++k) q[k] = p[k];
    if (np < 11) q[MDT_P_LEVEL - 1] = MDT_LEVEL_DEFAULT;
    return;
  }
  const Legacy& g = kLegacy[eng_zone(np > 0 ? p[0] : 0.0f, 11)];
  int e = engine_of(g.set), t = g.set - mdt_base[e];
  for (int k = 0; k < 8; ++k) q[k] = k < g.keep && k + 1 < np ? p[k + 1] : (float)mdk_builtin_default(g.set, k);
  q[MDT_P_ENGINE - 1] = (float)lo(e, MDT_ENGINES);
  q[MDT_P_TYPE - 1] = (float)lo(t, mdt_count[e]);
  q[MDT_P_LEVEL - 1] = MDT_LEVEL_DEFAULT;
}

struct Md {
  alignas(8) uint8_t state[kStateMax];
  float p[16], q[16];
  bool md_layout, live, trig_seen;

  void init() {
    static const float kInit[16] = {45, 64, 64, 64, 64, 64, 64, 100, 64, 64, 0, 0, 0, 120, 0, 100};   // voices_init's
    for (int k = 0; k < 16; ++k) p[k] = kInit[k];
    md_layout = true;
    live = trig_seen = false;
    enter();
  }
  void enter() {   // md::enter: a fresh voice (FM BD)
    memset(state, 0, mdk_builtin_entry.state_bytes);
    mdk_builtin_entry.voice_init(state);
    memset(q, 0, sizeof q);
  }
  void knobs() {   // md::report / md::params (np 16: the port's reports always carry P1..P16)
    knobs_of(p, 16, md_layout, q);
    mdk_builtin_entry.params(state, q);
  }
  void event(const svc::Ev& e) {
    switch (e.type) {
      case EXB_EV_PARAM:
        if (e.a < 16) p[e.a] = (float)e.b / 128.0f;
        else if (e.a == kLayoutParam) md_layout = e.b >= 8192;   // a switch, as OUT ST
        break;
      case EXB_EV_TRIG:   // voice_report: the knobs, then the hit (md::trig)
        trig_seen = true;
        knobs();
        mdk_builtin_entry.note_on(state, 60.0f, (e.b < 1 ? 1 : e.b > 127 ? 127 : e.b) / 127.0f);
        live = true;
        break;
      case EXB_EV_RESET:   // the voice leaves MD and comes back: md::enter
        enter();
        live = false;
        break;
      default:   // RELEASE: drums decay on their own (md_note_off does nothing)
        break;
    }
  }
  void settle() {   // a block's PARAM moves with no trig: md::params
    if (!trig_seen) knobs();
    trig_seen = false;
  }
  void msg(int, const uint8_t*, int) {}
  bool sounding() const { return live; }
  bool render(int16_t* l, int16_t* r, bool) {
    if (!live) {
      for (int s = 0; s < svc::kBlock; ++s) l[s] = r[s] = 0;
      return false;
    }
    float o[svc::kBlock];
    mdk_builtin_entry.render(state, o, svc::kBlock);
    for (int s = 0; s < svc::kBlock; ++s) {   // md::render: a NaN is 0, the rest within +-1
      float y = o[s];
      o[s] = y == y ? (y > 1.0f ? 1.0f : y < -1.0f ? -1.0f : y) : 0.0f;
    }
    svc::rows07(o, l, r, svc::kBlock);
    return true;
  }
};

using Inst = svc::Runner<Md>;

void* make(const exb_make* m) {
  if (m->rate != 48000 || m->mem_bytes < sizeof(Inst)) return nullptr;
  if (mdk_builtin_entry.state_bytes > kStateMax || mdk_builtin_types() != kSets) return nullptr;
  rmp_host h = {};
  h.api = RMP_API, h.sample_rate = 48000.0f, h.max_block = svc::kBlock;
  if (mdk_builtin_entry.init(&h) != 0) return nullptr;
  void* mem = exb_alloc(sizeof(Inst));
  if (!mem) return nullptr;
  Inst* x = new (mem) Inst();
  x->ctx.seed();
  x->m.init();
  x->ctx.seed();
  return x;
}
int process(void* inst, const exb_block* b) { return static_cast<Inst*>(inst)->process(b); }
// The worst state (Q32): the costliest set in the stress table (tests/refs/stress.py: set 7, FM CY, about 1.6x the
// next), every knob up, hit hard
void stress(void* inst) {
  Inst* x = static_cast<Inst*>(inst);
  svc::Ctx* saved = svc::cur();
  svc::enter(&x->ctx);
  Md& d = x->m;
  d.md_layout = true;
  for (int k = 0; k < 8; ++k) d.p[k] = 127;
  d.p[8] = 0, d.p[9] = 113, d.p[10] = 127;   // ENGINE FM, TYPE zone 7 of 8 (CY), LEV
  svc::Ev t = {0, EXB_EV_TRIG, 60, 127};
  d.event(t);
  svc::enter(saved);
}

const exb_render kRender = {EXB_IF, nullptr, make, process, stress, nullptr};

}  // namespace

EXB_DESC = {.name = "MD", .version = 1, .kind = EXB_KIND_RENDER, .out_count = 2, .queue = 64,
            .inst_bytes = sizeof(Inst) + 64};
EXB_PORTS = {{"OUT L", 0}, {"OUT R", EXB_PORT_PAIR}};
#define P(n, d) {.name = n, .def = (uint16_t)((d) * 128), .mod = EXB_MOD_CONT, .lo = 0, .hi = 16383}
EXB_PARAMS = {P("P1", 45), P("P2", 64), P("P3", 64), P("P4", 64), P("P5", 64), P("P6", 64), P("P7", 64), P("P8", 100),
              P("ENGINE", 64), P("TYPE", 64), P("LEV", 0), P("P12", 0), P("P13", 0), P("P14", 120), P("P15", 0),
              P("P16", 100), {.name = "OUT ST", .def = 0, .mod = EXB_MOD_OFF, .steps = 2, .lo = 0, .hi = 16383},
              {.name = "LAYOUT", .def = 16383, .mod = EXB_MOD_OFF, .steps = 2, .lo = 0, .hi = 16383}};
EXB_ENTRY { return &kRender; }
