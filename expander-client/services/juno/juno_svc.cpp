// SPDX-License-Identifier: GPL-3.0-or-later
// services/juno/juno_svc.cpp - JUNO as a render service (port plan WP1.1). Replaces, for this machine,
// sidecar-firmware ace19d7 core/voices.cpp: voices_init's JUNO setup, juno_pick, juno_select (the knob sync and its
// hold), voice_report's JUNO path, play_mono's JUNO branch, voice_note_off's and render_voices' JUNO parts. The engine
// (juno::Voice, the 106's factory patches from shorepine/amy) is upstream's, unchanged, in upstream/engines/Juno.
//
// Parameters: P1 PAT P2 CUT P3 RES P4 ENV P5 ATK P6 DEC P7 REL P8 LEN (the Rytm's JUNO page; P9..P16 unused here),
// then OUT ST (16) and a UNISON stack's three (../common/svc.h Stack).
//
// The project's JUNO list (upstream's junolib) is LIBRARY's; each instance asks it for the whole (../common/preset_list.h; a
// row is the 106's 18 sysex bytes, an empty one is silent). A new instance's first events wait for it, 200 ms at most.
//   'J' 'Q'                   LIBRARY asks what plays; answered with 'J' 'V' PAT k0..k5, the six sliders as they sound
//
// The knob sync (upstream's 15 to the Rytm): when a hand picks another patch, the box's knobs CUT RES ENV ATK DEC REL are to
// be the patch's own six sliders.
//   'J' 'H' PAT               the mod (box/juno.c): PAT was chosen by hand. The patch's six play with that PAT until the box's
//                             knobs carry them or move
//   'J' 'K' k0..k5, PAT       to LIBRARY, for the mod: set the knobs to these. + 0x80 on PAT: nobody turned it, the patch in its
//                             row of the list was replaced. LIBRARY answers with the same bytes; sent again until then
//   'J' 'U' 1                 the list is another by an edit (preset_list.h): only then does a changed row set knobs
// What a voice plays is no choice of a hand: another kit's PAT, a lock's, a new instance's first one. 0.5.3 took those for one
// too, and wrote the patch's six over the knobs a kit was saved with; upstream's own rule since 0.6.2 is this one.
#include <new>

#include "preset_list.h"
#include "svc.h"
#include "juno_voice.h"

namespace {

constexpr int kMaxList = presets::kRows;
constexpr int kJunoByte[6] = {5, 6, 7, 11, 12, 14};   // voices.cpp: the six the knobs carry
const uint8_t kQuiet[18] = {0};

struct Juno {
  juno::Voice voice;
  svc::Stack stack;           // UNISON
  float in[16];               // P1..P16 as they play, the LFOs and MORPH on them
  float own[16];              // the box's P1..P16 as last sent: what the knob sync goes by
  float p[16];                // what plays: in, with the held six over P2..P7 while the sync holds
  presets::List<presets::kJunoBytes, presets::kJunoPiece> list;
  int pat, hold_pat;          // juno_pat (-1 none yet); the one chosen by hand that holds
  uint8_t kb[18], hold[6], from[6], rytm[6];   // kb: the patch that plays
  bool holding, heard, edited, live, trig_seen;   // heard: rytm has the box's knobs
  uint8_t tell[9];            // a 'J' 'K' the control service has not answered yet
  bool telling;
  int wait;                   // chunks until it is sent again, 0: at the next (make cannot send)
  bool asked;                 // LIBRARY wants to know what plays

  void init() {
    voice.Init(48000.0f);
    pat = hold_pat = -1;
    holding = heard = edited = false;
    memset(kb, 0, sizeof kb), memset(rytm, 0, sizeof rytm);
    live = trig_seen = telling = false;
    list.init();
    wait = 0;
    asked = false;
    static const float kInit[16] = {45, 64, 64, 64, 64, 64, 64, 100, 64, 64, 0, 0, 0, 120, 0, 100};   // voices_init's
    for (int k = 0; k < 16; ++k) in[k] = own[k] = p[k] = kInit[k];
  }
  // juno_pick: the patch PAT picks
  const uint8_t* pick(int pt) const {
    if (!list.rows) return juno::kPatches[pt & 127].b;
    if (pt == 127 && list.rows == kMaxList && list.used[126] && !memcmp(list.b[126], juno::kPatches[126].b, 18))
      return juno::kPatches[127].b;   // a list seeded with the factory's rows: PAT 127 is still B88
    const int slot = pt >= list.rows ? list.rows - 1 : pt;
    return list.used[slot] ? list.b[slot] : kQuiet;
  }
  void select(int pt) {       // juno_select
    pat = pt < 0 ? 0 : pt > 127 ? 127 : pt;
    const uint8_t* b = pick(pat);
    voice.UsePatch(list.rows && memcmp(b, juno::kPatches[pat].b, 18) ? b : nullptr, "");
    memcpy(kb, b, 18);
    if (holding) {
      bool same = true, moved = false;
      for (int i = 0; i < 6; ++i) {
        same = same && rytm[i] == hold[i];
        moved = moved || rytm[i] != from[i];
      }
      if (same || moved) holding = false;
      else if (pat == hold_pat)
        for (int i = 0; i < 6; ++i) p[1 + i] = hold[i];
    }
    voice.SetKnobs(p);
  }
  void sync(int mark) {       // the box's knobs are to be the patch's own six
    tell[0] = 'J', tell[1] = 'K', tell[8] = (uint8_t)(pat | mark);
    for (int i = 0; i < 6; ++i) tell[2 + i] = kb[kJunoByte[i]] & 0x7f;
    telling = true, wait = 0;
  }
  void chosen(int pt) {       // juno_sound_pat; the PARAM with this PAT may come after it
    for (int k = 0; k < 16; ++k) p[k] = in[k];
    p[0] = (float)pt;
    holding = false;
    select(pt);
    sync(0);
    memcpy(hold, tell + 2, 6), memcpy(from, rytm, 6);
    hold_pat = pat, holding = true;
    for (int i = 0; i < 6; ++i) p[1 + i] = hold[i];
    voice.SetKnobs(p);
  }
  void relist() {             // juno_relist
    uint8_t was[18];
    memcpy(was, kb, 18);
    for (int k = 0; k < 16; ++k) p[k] = in[k];
    select(pat);
    if (edited && memcmp(was, kb, 18)) sync(0x80);
  }
  void event(const svc::Ev& e) {
    switch (e.type) {
      case EXB_EV_PARAM:
        if (e.a < 16) in[e.a] = (float)e.b / 128.0f, own[e.a] = (float)e.n / 128.0f;
        break;
      case EXB_EV_TRIG:
        trig_seen = true;
        report();
        voice.NoteOn((float)e.a + stack.semis, (e.b < 1 ? 1 : e.b) / 127.0f);
        live = true;
        break;
      case EXB_EV_RELEASE:
        voice.NoteOff();
        break;
      case EXB_EV_RESET:   // the stream came back: the held note goes
        voice.NoteOff();
        holding = false;
        break;
      default:
        break;
    }
  }
  // voice_report's JUNO path, for the report the events since the last point make up
  void report() {
    for (int k = 0; k < 16; ++k) p[k] = in[k];
    for (int i = 0; i < 6; ++i) {
      int r = (int)own[1 + i];  // mod::base_of: an LFO on a knob is no turn of it
      rytm[i] = (uint8_t)(r < 0 ? 0 : r > 127 ? 127 : r);
    }
    if (!heard) heard = true, memcpy(from, rytm, 6);   // (a hand was faster than the first report)
    select((int)p[0]);
  }
  void settle() {
    if (!trig_seen) report();   // a report with no trig (0x03); a trig's report ran before its note
    trig_seen = false;
  }
  void msg(int, const uint8_t* d, int n) {
    if (n >= 2 && d[0] == 'J' && d[1] == 'U') edited = n >= 3 && d[2];
    if (const int r = list.take('J', d, n); r >= 0) {
      if (r && pat >= 0) relist();
      if (n >= 2 && d[1] == 'L') edited = false;
    } else if (n == 3 && d[0] == 'J' && d[1] == 'H') {
      chosen(d[2] & 127);
    } else if (n == 2 && d[0] == 'J' && d[1] == 'Q') {
      asked = true;
    } else if (n >= 9 && !memcmp(d, tell, 9)) {
      telling = false;
    }
  }
  bool waits() const { return list.waits(); }
  bool sounding() const { return live || telling || asked || list.asking; }
  void say() {                // what plays, for LIBRARY's "save"
    uint8_t m[9] = {'J', 'V', (uint8_t)(pat < 0 ? 0 : pat)};
    for (int i = 0; i < 6; ++i) m[3 + i] = (uint8_t)(!(p[1 + i] > 0.0f) ? 0 : p[1 + i] >= 127.0f ? 127 : (int)(p[1 + i] + 0.5f));
    asked = exb_send(svc::control_of(), EXB_EV_MSG, 0, 0, m, sizeof m, 0) != 0;
  }
  bool render(int16_t* l, int16_t* r, bool) {
    list.ask('J', (int)in[0]);
    if (asked) say();
    if (telling && (!wait || !--wait) && exb_send(svc::control_of(), EXB_EV_MSG, 0, 0, tell, 9, 0) == 0)
      wait = svc::kAskAgain;
    if (!live) {
      for (int s = 0; s < svc::kBlock; ++s) l[s] = r[s] = 0;
      return false;
    }
    float o[svc::kBlock];
    voice.Render(o, svc::kBlock);
    svc::rows07(o, l, r, svc::kBlock);
    return true;
  }
};

using Inst = svc::Runner<Juno>;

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
// The worst state (Q32): a held note on a patch with the LFO on and the chorus, the filter open and resonant; JUNO's
// cost hardly depends on the patch (one oscillator, the ladder filter at full rate, the chorus line always run)
void stress(void* inst) {
  Inst* x = static_cast<Inst*>(inst);
  svc::Ctx* saved = svc::cur();
  svc::enter(&x->ctx);
  Juno& j = x->m;
  float k[16] = {4, 127, 100, 127, 0, 127, 127, 127};   // A15 Moving Strings: LFO and chorus; CUT RES ENV up, LEN held
  for (int i = 0; i < 16; ++i) j.in[i] = j.own[i] = k[i];
  j.report();
  j.voice.NoteOn(60, 1.0f);
  j.live = true;
  svc::enter(saved);
}

const exb_render kRender = {EXB_IF, nullptr, make, process, stress, nullptr};

}  // namespace

EXB_DESC = {.name = "JUNO", .version = 1, .kind = EXB_KIND_RENDER, .out_count = 2, .queue = 64,
            .inst_bytes = sizeof(Inst) + 64};
EXB_PORTS = {{"OUT L", 0}, {"OUT R", EXB_PORT_PAIR}};
#define P(n, d) {.name = n, .def = (uint16_t)((d) * 128), .mod = EXB_MOD_CONT, .lo = 0, .hi = 16383}
EXB_PARAMS = {{.name = "PAT", .def = 0, .mod = EXB_MOD_STEP, .steps = 128, .lo = 0, .hi = 16383},
              P("CUT", 64), P("RES", 64), P("ENV", 64), P("ATK", 64), P("DEC", 64), P("REL", 64), P("LEN", 64),
              P("P9", 64), P("P10", 64), P("P11", 64), P("P12", 64), P("P13", 64), P("P14", 64), P("P15", 64),
              P("P16", 64), {.name = "OUT ST", .def = 0, .mod = EXB_MOD_OFF, .steps = 2, .lo = 0, .hi = 16383},
              {.name = "DETUNE", .def = 8192, .mod = EXB_MOD_OFF, .lo = 0, .hi = 16383},
              {.name = "SIDE", .def = 8192, .mod = EXB_MOD_OFF, .lo = 0, .hi = 16383},
              {.name = "POOL", .def = 0, .mod = EXB_MOD_OFF, .steps = 2, .lo = 0, .hi = 16383}};
EXB_ENTRY { return &kRender; }
