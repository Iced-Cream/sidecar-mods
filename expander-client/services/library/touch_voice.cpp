// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/touch_voice.cpp - the touchscreen's VOICE page (touch.h): upstream's pi/engine/voice_pi.cpp Fill.
#include <math.h>
#include <string.h>

#include "chop_page.h"
#include "glue/md_tables.h"
#include "machines.h"
#include "status_page.h"
#include "touch.h"
#include "touch_look.h"
#include "touch_zones.h"
#include "../common/requests.h"
#include "../common/stock_machines.h"

extern "C" int sniprintf(char* out, size_t cap, const char* f, ...);   // ../play/libc.cpp

namespace {
constexpr uint8_t kAnalog = 0x7F;
constexpr int kKnobs = 8;

touch::Parts x;
int selected, picked;                        // the Rytm's track; a HOME tile's, shown until the Rytm selects another. -1 none
struct {                                     // the mod's word on the selected track
  int track;                                 // -1: none yet
  uint8_t flag, machine, val[kKnobs];
} told;
uint16_t refused[req::kTracks];              // bit k: the last write of P(k + 1) came to nothing
uint32_t refusals;
int zone_at;                                 // how far MULTISAMPLE's zones are
bool zoning;

// ---- a machine's knobs: upstream's core/ui/page_lfo.cpp voice_label with the pages it reads, and is_list
struct Face {
  int machine;
  char label[kKnobs][5];
  uint16_t fixed;                            // bit k: P(k + 1) takes no finger: a list, or a row whose bank a write would lose
};
constexpr uint8_t kSamplerKnob[kKnobs] = {10, 12, 13, 11, 8, 9, 14, 15};   // its page's, SMP STRT END PLAY / TUNE FINE LOOP LEV
const Face kFaces[] = {
    {core::kPlaits, {"ENG", "HRM", "TIM", "MOR", "DEC", "LPG", "TUN", "LEV"}, 1},
    {core::kJuno, {"PAT", "CUT", "RES", "ENV", "ATK", "DEC", "REL", "LEN"}, 1},
    {core::kDaisy, {"ENG", "STR", "BRI", "DMP", "INP", "EXC", "TUN", "LEV"}, 0},
    {core::kDspSample, {"ENG", "STR", "BRI", "DMP", "MIX", "SEED", "TUN", "LEV"}, 0},
    {core::kSmplMachine, {"SMP", "STRT", "END", "PLAY", "TUNE", "FINE", "LOOP", "LEV"}, 1 << 10},
    {core::kFm, {"PAT", "TIM", "MOR", "DEC", "LPG", "TUN", "LEV", "LEN"}, 1},
    {core::kMultiMachine, {"INST", "VEL", "LEV", "RTRG", "ATK", "DEC", "SUS", "REL"}, 1 | 1 << 3},
    {core::kWaveMachine, {"TBL", "POS", "WARP", "AMT", "UNI", "SUB", "CUT", "RES"}, 1},
    {core::kGranMachine, {"SRC", "POS", "SPRY", "SIZE", "DENS", "PRND", "REV", "WIN"}, 1 | 1 << 7},
    {core::kLiveMachine, {"INPT", "GAIN", "GATE", "HOLD", "MON", "ATK", "DEC", "SUS"}, 1 | 1 << 4},
    {core::kChopMachine, {"SRC", "SLC", "TUNE", "MRPH", "SEED", "NBR", "VEL", "LEV"}, 1},
    {core::kMidiMachine, {"DST", "CHAN", "BANK", "SBNK", "PROG", "PB", "AT", "MW"}, 0xFFFF},
};
const Face* face_of(int machine) {
  for (const Face& f : kFaces)
    if (f.machine == machine) return &f;
  return nullptr;                            // MD and the user slots name theirs themselves
}
int knob_of(int machine, int e) { return machine == core::kSmplMachine ? kSamplerKnob[e] : e; }

}  // namespace

// ---- which machine, and where it runs
namespace touch_voice {
// The machine a service is, by the names of its knobs; a plugin of a user slot has any
int machine_at(int inst) {
  static const struct { char a[6], b[6]; int machine; } kNames[] = {
      {"PAT", "CUT", core::kJuno}, {"PAT", "TIM", core::kFm}, {"P1", "P2", core::kMd}, {"INST", "VEL", core::kMultiMachine},
      {"TBL", "POS", core::kWaveMachine}, {"SRC", "POS", core::kGranMachine}, {"SRC", "SLC", core::kChopMachine},
      {"INPT", "GAIN", core::kLiveMachine}, {"ENG", "HRM", core::kPlaits}, {"ENG", "STR", core::kDaisy}};
  struct exb_param p[3];
  const auto is = [&](int k, const char* s) { return !strncmp(p[k].name, s, sizeof p[k].name); };
  if (exb_param_info(inst, 0, &p[0]) != 0 || exb_param_info(inst, 1, &p[1]) != 0) return -1;
  for (const auto& n : kNames) {
    if (!is(0, n.a) || !is(1, n.b)) continue;
    if (n.machine != core::kDaisy) return n.machine;
    if (exb_param_info(inst, 4, &p[2]) != 0 || is(2, "INP")) return core::kDaisy;   // (its P1 to P4 are DSP SAMPLE's and SAMPLER's too)
    return exb_param_info(inst, 11, &p[2]) == 0 && is(2, "PLAY") ? core::kSmplMachine : core::kDspSample;
  }
  return -1;
}
int inst_of(int t, int machine) {            // a track keeps the machines it played before: the one that is `machine`; -1
  for (int k = 0; k < voices::kParts; ++k) {
    int first, count;
    if (exb_part(t, k, &first, &count) != 0 || count <= 0) continue;
    const int m = machine_at(first);
    if (m == machine || (m < 0 && core::user_slot_of(machine) >= 0)) return first;
  }
  return -1;
}
int machine_of(int t, int* inst) {           // -1: not one of Sidecar's
  *inst = -1;
  uint8_t flag = told.flag;
  const bool sure = told.track == t || status_page::machine_on(t, &flag);
  if (!sure) flag = status_page::machine_of(chop_page::output_of(t));   // the voice's, which two tracks may share
  if (flag == kAnalog) return -1;
  const int m = status_page::code_of(flag);
  if (m == core::kMidiMachine) return m;
  *inst = inst_of(t, m);
  return *inst < 0 && !sure ? -1 : m;
}
}  // namespace touch_voice

namespace {
using touch_voice::inst_of;
using touch_voice::machine_of;
int value(int inst, int p) {                 // 0..127, as the box holds it
  const int v = inst < 0 ? -1 : exb_param_value(inst, p);
  return v < 0 ? 0 : v >> 7;
}
void md_label(int inst, int k, char out[5]) {   // upstream's md.cpp label(), for the set its ENGINE and TYPE pick
  const auto zone = [](int v, int n) { return v * n >> 7; };
  const int e = zone(value(inst, MDT_P_ENGINE - 1), MDT_ENGINES), set = mdt_base[e] + zone(value(inst, MDT_P_TYPE - 1), mdt_count[e]);
  sniprintf(out, 5, "%.4s", mdt_label[set][k][1]);
}
void label(int machine, int inst, int e, char out[5]) {
  struct exb_param p;
  if (const Face* f = face_of(machine)) memcpy(out, f->label[e], 5);
  else if (machine == core::kMd) md_label(inst, e, out);
  else if (exb_param_info(inst, e, &p) == 0) sniprintf(out, 5, "%.4s", p.name);
}

// ---- the machines' panels
int instrument(int inst) {                   // the row in INST: its index, its bank below
  const int v = inst < 0 ? -1 : exb_param_value(inst, 0);
  return v < 0 ? 0 : pools::code((v & 127) >> 4, v >> 7);
}
void multi(sidecar_voice_view_t* v, int c) { txt::copy(v->ms_inst, sizeof v->ms_inst, pools::row_of(c) ? x.lists->e[pools::kInstr][c].name : "OFF"); }
void fm(sidecar_voice_view_t* v) {
  const int n = x.pre->lists.l[presets::kFm].n, pat = n && v->val[0] >= n ? n - 1 : v->val[0];
  char name[presets::kShown];
  touch_voice::fm_panel(x.pre->patch(presets::kFm, pat, name), v);
}
// DAISYSP's MODAL and RESON as its engine sets the resonator: the modes' frequencies (the stretch from STR) and how long each
// rings (its Q, from DMP and BRI). STRING is drawn from the knobs alone
float stiffness_of(float sig) {
  if (sig < 0.25f) return -(0.25f - sig) * 0.25f;
  if (sig < 0.3f) return 0.0f;
  if (sig < 0.9f) return (sig - 0.3f) / 0.6f;
  sig = (sig - 0.9f) * 10.0f;
  sig *= sig;
  return 1.5f - cosf(sig * 3.14159265f) * 0.5f;
}
void daisy(sidecar_voice_view_t* v) {
  v->dz_model = core::eng_zone(v->val[0], 3);   // P1 ENG: MODAL STRING RESON
  const float structure = v->val[1] / 127.0f, damping = 1.0f - v->val[3] / 127.0f;
  float brightness = v->val[2] / 127.0f, stiff = stiffness_of(structure), comp = 1.0f, st2 = stiff;
  for (int i = 0; i < 2; ++i) comp += st2, st2 *= st2 < 0.0f ? 0.93f : 0.98f;
  float harmonic = 1.0f / comp, stretch = 1.0f;
  const float f0 = harmonic, q_sqrt = powf(2.0f, damping * 79.7f / 12.0f), longest = logf(1.0f + 500.0f * powf(2.0f, 2.0f * 79.7f / 12.0f));
  float q = 500.0f * q_sqrt * q_sqrt;
  brightness *= 1.0f - structure * 0.3f;
  brightness *= 1.0f - damping * 0.3f;
  const float q_loss = brightness * (2.0f - brightness) * 0.85f + 0.15f;
  v->dz_n = SVV_MODES;
  for (int i = 0; i < SVV_MODES; ++i) {
    const float r = harmonic * stretch / f0, ring = logf(1.0f + q) / longest;
    v->dz_ratio[i] = (unsigned short)(r < 0 ? 0 : r > 600 ? 60000 : r * 100 + 0.5f);
    v->dz_ring[i] = (unsigned char)(ring <= 0 ? 0 : ring >= 1 ? 255 : ring * 255);
    stretch += stiff;
    stiff *= stiff < 0.0f ? 0.93f : 0.98f;
    harmonic += f0;
    q *= q_loss;
  }
}

// "a:b:c", with ":0" after it: `live`
bool numbers(const char* s, int v[3], bool* live) {
  for (int i = 0; i < 3; ++i) {
    int n = 0;
    for (v[i] = 0; n < 4 && s[n] >= '0' && s[n] <= '9'; ++n) v[i] = v[i] * 10 + (s[n] - '0');
    s += n;
    if (!n || (i < 2 && *s++ != ':')) return false;
  }
  *live = !strcmp(s, ":0");
  return !*s || *live;
}
}  // namespace

namespace touch_voice {
void begin(const touch::Parts& p) {
  x = p, selected = picked = -1, told.track = -1, refusals = 0, zoning = false;
  memset(refused, 0, sizeof refused);
}
void select(int track) {                     // (the FX track: the one before stays, as upstream's)
  if (track >= 0 && track != selected) selected = track, picked = -1;
}
void word(const uint8_t* d, uint32_t n) {
  if (n < 3 + kKnobs || d[0] >= req::kTracks) return;
  told.track = d[0], told.flag = d[1], told.machine = d[2];
  memcpy(told.val, d + 3, kKnobs);
}
bool fill(sidecar_voice_view_t* v) {
  if (zoning) return zoning = !touch::zones(*x.ins, v, instrument(inst_of(v->track, core::kMultiMachine)), &zone_at), !zoning;
  memset(v, 0, sizeof *v);
  const bool other = picked >= 0 && picked != selected;   // shown, not to be turned: the Rytm has another selected
  const int t = other ? picked : selected;
  v->track = t, v->valid = t >= 0, v->machine = v->pattern = -1;
  for (int e = 0; e < kKnobs; ++e) v->wk[e] = (unsigned char)e;
  if (t < 0) return true;
  int inst;
  const int m = machine_of(t, &inst);
  v->sidecar = m >= 0;
  if (m < 0) {
    if (other) return txt::copy(v->name, sizeof v->name, "TRK+PAD: KNOBS"), true;   // its knobs only once it is selected
    if (told.track != t) return true;
    v->machine = told.machine;
    txt::copy(v->name, sizeof v->name, stock_machines::name(told.machine));
    if (told.machine < stock_machines::kCount) memcpy(v->label, stock_machines::labels()[told.machine], sizeof v->label);
    return memcpy(v->val, told.val, kKnobs), true;
  }
  txt::copy(v->name, sizeof v->name, core::machine_long(m));
  const Face* f = face_of(m);
  for (int e = 0; e < kKnobs; ++e) {
    const int k = knob_of(m, e);
    label(m, inst, e, v->label[e]);
    v->val[e] = m == core::kMidiMachine ? (told.track == t ? told.val[e] : 0) : (uint8_t)value(inst, k);
    if (other) continue;
    v->wk[e] = (unsigned char)k;
    if (inst >= 0 && v->label[e][0] && !(f && f->fixed >> k & 1)) v->wedit |= (unsigned char)(1u << e);
    if (refused[t] >> k & 1) v->wfail |= (unsigned char)(1u << e);
  }
  v->wgen = refusals, v->wkind = v->wfail ? 2 : 0;
  v->mode = m == core::kFm ? SVV_FM : m == core::kMultiMachine ? SVV_MULTI : m == core::kDaisy ? SVV_DAISY : SVV_PLAIN;
  if (v->mode == SVV_FM) fm(v);
  if (v->mode == SVV_DAISY) daisy(v);
  if (v->mode != SVV_MULTI) return true;
  multi(v, instrument(inst));
  touch_look::voice.follow(m, t, inst, false, exb_now()), touch_look::voice.keys(v->ms_keys);
  zone_at = 0, zoning = true;                // the rest at the next call
  return false;
}
bool line(const char* l) {
  if (txt::starts(l, "voicepick=")) {
    const char* a = l + 10;
    int t = -1;
    if (*a >= '0' && *a <= '9') t = a[0] - '0', t = a[1] >= '0' && a[1] <= '9' ? t * 10 + a[1] - '0' : t;
    return picked = t < req::kTracks ? t : -1, true;
  }
  if (!txt::starts(l, "vparam=")) return false;
  int a[3], inst;
  bool live;
  if (!numbers(l + 7, a, &live) || a[0] >= req::kTracks || a[1] > 15 || a[2] > 127) return exb_log("vparam=T:K:V[:0]: track 0..11, P(K+1), value 0..127"), true;
  const int m = machine_of(a[0], &inst);
  refused[a[0]] &= (uint16_t)~(1u << a[1]);
  const uint8_t to[6] = {'P', 'W', (uint8_t)a[0], (uint8_t)a[1], 0, (uint8_t)a[2]};
  if (m < 0 || m == core::kMidiMachine || inst < 0 || exb_tell(to, sizeof to) != 0) refused[a[0]] |= (uint16_t)(1u << a[1]), ++refusals;
  return true;
}
}  // namespace touch_voice
