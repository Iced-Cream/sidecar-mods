// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/chains.cpp - see chains.h.
#include "chains.h"

#include <string.h>

#include "../../upstream/core/fx/knob_labels.h"
#include "../../upstream/core/fx/sat_fx.h"
#include "core_port.h"
#include "fx/insert.h"
#include "fx/master.h"

namespace chains {
const core::fx::KnobLabels* send_labels(int i);  // send_labels.cpp
}

namespace core {
namespace ins { Control control; }
namespace master { Control control; }

namespace {
using namespace ins;
constexpr int kFiltered = 2;                    // buses 1 and 2: their HPF and LPF are the box's

uint8_t g_knob[kChains][kSlots][kParams];
uint8_t g_eq[kChains][kEqParams];
uint8_t g_mode[kChains], g_src[kChains], g_scp[kChains][sc::kParams], g_mon[kChains];
uint32_t g_mon_until[kChains];                 // 0: no web page's
uint8_t g_pair[master::kSlots];
uint8_t g_send[kVoices][kBuses];               // the voices' levels into the buses
static_assert(sizeof g_send == chains::kSendBytes, "the record's");
char g_file[kChains][kSlots][captures::kNameMax];   // an AMP slot's capture, "" not known: MODL says which
struct Filter { uint8_t base, width; bool turned; } g_filter[kFiltered];
bool g_edited, g_changed;

const Labels kLabels[kTypes] = {
    {"OFF", {"", "", "", ""}, {0, 0, 0, 0}},
    {"FILTER", {"CUT", "RES", "MODE", "DRV"}, {80, 20, 0, 0}},
    {"CRUSH", {"RATE", "BITS", "DRV", "MIX"}, {40, 80, 0, 127}},
    {"DRIVE", {"DRV", "SHPE", "TONE", "MIX"}, {50, 0, 30, 127}},
    {"EQ", {"LOW", "MID", "HIGH", "FREQ"}, {64, 64, 64, 64}},
    {"COMP", {"THR", "RAT", "SPD", "GAIN"}, {50, 60, 40, 20}},
    {"DELAY", {"TIME", "FDBK", "MOD", "MIX"}, {90, 40, 30, 64}},
    {"TREMOLO", {"RATE", "DPTH", "SHPE", "PAN"}, {64, 90, 0, 0}},
    {"RINGMOD", {"FREQ", "SHPE", "MOD", "MIX"}, {64, 0, 0, 127}},
    {"AMP", {"MODL", "GAIN", "TONE", "LEV"}, {0, 64, 64, 109}},
    {"SAT", {"CHAR", "DRV", "TONE", "MIX"}, {0, 40, 64, 127}}};
const char* const kSendNames[kAllTypes - kTypes] = {"CHORUS", "COMB", "SPACE", "RINGS", "CLOUD", "HALO"};
const uint8_t kSendDefs[kAllTypes - kTypes][kParams] = {{50, 90, 40, 0}, {40, 30, 40, 20}, {40, 50, 0, 20},
                                                       {50, 0, 80, 60}, {0, 70, 40, 30}, {70, 30, 60, 0}};
const Labels kEqLabels = {"POST EQ", {"HPF", "LPF", "LOW", "HIGH"}, {0, 0, 64, 64}};

int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
uint8_t u7(int v) { return (uint8_t)clampi(v, 0, 127); }
void changed() { g_edited = g_changed = true; }
bool valid(int c, int s = 0, int k = 0) { return c >= 0 && c < kChains && s >= 0 && s < kSlots && k >= 0 && k < kParams; }
bool filtered(int c, int k) { return c >= kBus0 && c < kBus0 + kFiltered && k < 2; }

int sends_used() {
  int n = 0;
  for (int c = kBus0; c < kChains; ++c)
    for (int s = 0; s < kSlots; ++s) n += master::send_type(control.type[c][s]);
  return n;
}
bool takes(int c, int s, int t) {
  if (t < 0 || t >= kAllTypes) return false;
  if (t == kAmp) return c < kBus0 || c >= kM0;   // (a bus's chain has none)
  return !master::send_type(t) || (c >= kBus0 && (master::send_type(control.type[c][s]) || sends_used() < master::kFxSlots));
}
void defaults(int c, int s, int t) {
  memcpy(g_knob[c][s], labels(t).def, kParams);
}

// ---- upstream's texts: a hertz as "20", "1.6K", "12K"; milliseconds x 10 as "4.0MS", "120MS", "1.2S"
float exp2c(float p) {                          // insert.h's fast_exp2
  const int w = (int)p;
  const float z = p - (float)w + (p < 0.0f ? 1.0f : 0.0f);
  const uint32_t i = (uint32_t)((float)(1 << 23) * (p + 121.2740575f + 27.7280233f / (4.84252568f - z) - 1.49012907f * z));
  float r;
  memcpy(&r, &i, 4);
  return r;
}
void hz_text(float hz, char* b, int cap) {
  const int h = (int)(hz + 0.5f);
  if (h < 1000) sniprintf(b, cap, "%d", h);
  else if (h < 10000) sniprintf(b, cap, "%d.%dK", h / 1000, (h % 1000) / 100);
  else sniprintf(b, cap, "%dK", (h + 500) / 1000);
}
void ms_text(int ms10, char* b, int cap) {
  if (ms10 < 1000) sniprintf(b, cap, "%d.%dMS", ms10 / 10, ms10 % 10);
  else if (ms10 < 10000) sniprintf(b, cap, "%dMS", (ms10 + 5) / 10);
  else sniprintf(b, cap, "%d.%dS", ms10 / 10000, (ms10 % 10000) / 1000);
}
void ratio_text(float p, char* b, int cap) {
  const int r = (int)(10.0f * (1.0f + 19.0f * p * p) + 0.5f);
  sniprintf(b, cap, "%d.%d:1", r / 10, r % 10);
}
void db_text(int db, char* b, int cap) {
  if (!db) sniprintf(b, cap, "FLAT");
  else sniprintf(b, cap, "%c%dDB", db < 0 ? '-' : '+', db < 0 ? -db : db);
}
void tenths_text(int db10, const char* none, char* b, int cap) {
  const int a = db10 < 0 ? -db10 : db10;
  if (!db10) sniprintf(b, cap, "%s", none);
  else sniprintf(b, cap, "%c%d.%dDB", db10 < 0 ? '-' : '+', a / 10, a % 10);
}
bool zone_text(int t, int k, int v, char* b, int cap) {
  const fx::KnobLabels* l = chains::send_labels(t - kTypes);
  const fx::Zone* z = nullptr;
  for (int j = 0; l && j < l->nzones; ++j)
    if (l->zones[j].knob == k && l->zones[j].lo <= v) z = &l->zones[j];
  if (!z) return false;
  if (z->show) sniprintf(b, cap, "%s %d", z->name, v - z->lo + z->base);
  else sniprintf(b, cap, "%s", z->name);
  return true;
}
void value_text(int t, int k, int v, char* b, int cap) {
  const float p = (float)v / 127.0f;
  if (t == kFilter && k == 0) return hz_text(20.0f * exp2c(10.0f * p), b, cap);
  if (t == kFilter && k == 2) {
    sniprintf(b, cap, "%s", v < 8 ? "LP" : v < 56 ? "LP>BP" : v < 72 ? "BP" : v < 120 ? "BP>HP" : "HP");
  } else if ((t == kFilter && k == 3) || (t == kComp && k == 3) || (t == kSat && k == 1)) {
    sniprintf(b, cap, "+%dDB", (v * 24 + 63) / 127);
  } else if (t == kCrush && k == 1) {
    sniprintf(b, cap, "%dBIT", 16 - (v * 14 + 63) / 127);
  } else if (t == kDrive && k == 0) {
    sniprintf(b, cap, "+%dDB", (v * 30 + 63) / 127);
  } else if (t == kDrive && k == 2) {
    hz_text(18000.0f * exp2c(-4.17f * p), b, cap);
  } else if (t == kEq && k < 3) {
    tenths_text((v - 64) * 150 / (v > 64 ? 63 : 64), "0DB", b, cap);
  } else if (t == kEq) {
    hz_text(200.0f * exp2c(5.32f * p), b, cap);
  } else if (t == kComp && k == 0) {
    sniprintf(b, cap, "-%dDB", (v * 40 + 63) / 127);
  } else if (t == kComp && k == 1) {
    ratio_text(p, b, cap);
  } else if (t == kDelay && k == 0) {
    const int ms10 = (int)(10.0f * exp2c(6.3219f * p) + 0.5f);
    if (ms10 < 100) sniprintf(b, cap, "%d.%dMS", ms10 / 10, ms10 % 10);
    else sniprintf(b, cap, "%dMS", (ms10 + 5) / 10);
  } else if (t == kTrem && k == 0) {
    const int c = (int)(100.0f * 0.1f * exp2c(7.6439f * p) + 0.5f);
    if (c >= 1000) sniprintf(b, cap, "%dHZ", (c + 50) / 100);
    else sniprintf(b, cap, "%d.%02dHZ", c / 100, c % 100);
  } else if (t == kRing && k == 0) {
    hz_text(10.0f * exp2c(8.9658f * p), b, cap);
  } else if (t == kAmp && k) {                  // GAIN TONE LEV
    const int db = k == 1 ? (v * 36 + 63) / 127 - 18 : k == 2 ? ((v - 64) * 6 + (v >= 64 ? 31 : -31)) / 63 : (v * 42 + 63) / 127 - 36;
    if (db || k == 2) db_text(db, b, cap);
    else sniprintf(b, cap, "0DB");
  } else if (t == kSat && k == 0) {
    sniprintf(b, cap, "%s", satfx::char_name(satfx::char_of(v)));
  } else if (t == kSat && k == 2) {
    db_text(((v - 64) * 6 + (v >= 64 ? 31 : -31)) / 63, b, cap);
  } else if (t < kTypes || !zone_text(t, k, v, b, cap)) {
    sniprintf(b, cap, "%d", v);
  }
}

int lpf_of(int base, int width) { return base + width >= 127 ? 0 : 127 - base - width; }
}  // namespace

namespace ins {
// ---- names
const Labels& labels(int t) {
  static Labels send[kAllTypes - kTypes];
  if (t < 0 || t >= kAllTypes) t = kOff;
  if (t < kTypes) return kLabels[t];
  Labels& l = send[t - kTypes];                 // (upstream's table of these has the effects' own labels too)
  if (!l.name) {
    memcpy(l.label, chains::send_labels(t - kTypes)->label, sizeof l.label);
    memcpy(l.def, kSendDefs[t - kTypes], sizeof l.def);
    l.name = kSendNames[t - kTypes];
  }
  return l;
}
const Labels& eq_labels() { return kEqLabels; }
const char* type_name(int t) { return t >= 0 && t < kAllTypes ? labels(t).name : "?"; }
const char* chain_name(int c) {
  static const char* const k[kChains] = {"V1", "V2", "V3", "V4", "V5", "V6", "V7", "V8", "B1", "B2", "B3", "M1", "M2"};
  return valid(c) ? k[c] : "?";
}
void slot_value_text(int c, int s, int k, int v, char* b, int cap) {
  if (valid(c, s, k) && control.type[c][s] == kAmp && k == 0) return captures::text(c, s, v, b, cap);
  value_text(valid(c, s, k) ? control.type[c][s] : kOff, k, u7(v), b, cap);
}
void eq_value_text(int k, int v, char* b, int cap) {
  v = u7(v);
  const float p = (float)v / 127.0f;
  if (k < 2 && !v) return (void)sniprintf(b, cap, "OFF");
  if (k < 2) return hz_text(k == 0 ? 20.0f * exp2c(10.0f * p) : 20000.0f * exp2c(-10.0f * p), b, cap);
  const int d = v - 64;
  tenths_text((int)((float)d * (d > 0 ? 150.0f / 63.0f : 150.0f / 64.0f) + (d > 0 ? 0.5f : -0.5f)), "FLAT", b, cap);
}
void sc_value_text(int m, int k, int v, char* b, int cap) {
  v = u7(v);
  const float p = (float)v / 127.0f;
  sniprintf(b, cap, "-");
  if (m == sc::kPump) {
    if (k == 0) sniprintf(b, cap, "%d%%", (int)(100.0f * p + 0.5f));
    else if (k == 1 && !v) sniprintf(b, cap, "INST");
    else if (k == 1) ms_text((int)(300.0f * p * p + 0.5f), b, cap);
    else if (k == 2) ms_text((int)(2500.0f * p * p + 0.5f), b, cap);
    else if (k == 3) ms_text((int)((10.0f + 1490.0f * p * p) * 10.0f + 0.5f), b, cap);
    else if (k == 4 && v == 64) sniprintf(b, cap, "LIN");
    else if (k == 4) sniprintf(b, cap, "%c%d", v < 64 ? '-' : '+', v < 64 ? 64 - v : v - 64);
    else if (k == 5) sniprintf(b, cap, "-%dDB", (int)(60.0f * (1.0f - p) + 0.5f));
  } else if (m == sc::kDuck) {
    // (KBAS and KWID, upstream's sidechain.h kbas_hz and kwid_oct)
    if (k == 0) sniprintf(b, cap, "-%dDB", (v * 40 + 63) / 127);
    else if (k == 1) ratio_text(p, b, cap);
    else if (k == 2) ms_text((int)((0.3f + 30.0f * p * p) * 10.0f + 0.5f), b, cap);
    else if (k == 3) ms_text((int)((40.0f + 600.0f * p) * 10.0f + 0.5f), b, cap);
    else if (!v) sniprintf(b, cap, "OFF");
    else if (k == 4) {
      const int h = (int)(20.0f * exp2f(9.93709f * (float)(v - 1) / 126.0f) + 0.5f);
      if (h < 1000) sniprintf(b, cap, "%dHZ", h);
      else sniprintf(b, cap, "%d.%dK", h / 1000, (h % 1000) / 100);
    } else if (k == 5) {
      const int o = (int)((0.5f + 9.4f * (float)(v - 1) / 126.0f) * 10.0f + 0.5f);
      sniprintf(b, cap, "%d.%d OCT", o / 10, o % 10);
    }
  }
}

// ---- the settings
void set_type(int c, int s, int t) {
  if (!valid(c, s) || !takes(c, s, t)) return;
  control.type[c][s] = (uint8_t)t, defaults(c, s, t), g_file[c][s][0] = 0, changed();
  if (t == kAmp) captures::look();
}
void set_param(int c, int s, int k, int v) {
  if (!valid(c, s, k)) return;
  g_knob[c][s][k] = u7(v), changed();
  if (k || control.type[c][s] != kAmp) return;
  sniprintf(g_file[c][s], captures::kNameMax, "%s", captures::file_for(v));
  if (!g_file[c][s][0]) captures::look();       // none there yet
}
int param(int c, int s, int k) { return valid(c, s, k) ? g_knob[c][s][k] : 0; }
int eq_param(int c, int k) {
  if (!valid(c, 0, k)) return 0;
  if (!filtered(c, k)) return g_eq[c][k];
  const Filter& f = g_filter[c - kBus0];
  return k == 0 ? f.base : lpf_of(f.base, f.width);
}
void set_eq(int c, int k, int v) {
  if (!valid(c, 0, k)) return;
  if (!filtered(c, k)) return g_eq[c][k] = u7(v), changed();
  const int hpf = k == 0 ? u7(v) : eq_param(c, 0), lpf = k == 1 ? u7(v) : eq_param(c, 1);
  g_filter[c - kBus0] = {(uint8_t)hpf, u7(lpf ? 127 - hpf - lpf : 127), true};
}
bool eq_on(int c) {
  for (int k = 0; k < kEqParams; ++k)
    if (eq_param(c, k) != kEqFlat(k) && valid(c)) return true;
  return false;
}
void set_route3(int post) { control.route3 = post != 0, changed(); }
void set_sc_mode(int c, int m) {
  if (!valid(c) || m < 0 || m >= sc::kModes || g_mode[c] == m) return;
  g_mode[c] = (uint8_t)m, g_mon[c] = 0;
  for (int k = 0; k < sc::kParams; ++k) g_scp[c][k] = sc::def(m, k);
  changed();
}
void set_sc_src(int c, int s) {
  if (!valid(c) || s < 0 || s >= sc::kSrcs) return;
  if (g_src[c] != s) g_mon[c] = 0;
  g_src[c] = (uint8_t)s, changed();
}
void set_sc_param(int c, int k, int v) {
  if (valid(c) && k >= 0 && k < sc::kParams) g_scp[c][k] = u7(v), changed();
}
int sc_mode(int c) { return valid(c) ? g_mode[c] : 0; }
int sc_src(int c) { return valid(c) ? g_src[c] : 0; }
int sc_param(int c, int k) { return valid(c) && k >= 0 && k < sc::kParams ? g_scp[c][k] : 0; }
void set_sc_mon(int c, bool on) {               // (heard, never kept)
  if (valid(c)) g_mon_until[c] = 0, g_mon[c] = on && g_mode[c] == sc::kDuck, g_changed = true;
}
bool sc_mon(int c) { return valid(c) && g_mon[c]; }
void sc_mon_off_all() {
  for (int c = 0; c < kChains; ++c) g_changed |= g_mon[c] != 0, g_mon[c] = 0;
}
int send_knob(int v, int b) { return v >= 0 && v < kVoices && b >= 0 && b < kBuses ? g_send[v][b] : 0; }
void set_send(int v, int b, int x) {
  if (v >= 0 && v < kVoices && b >= 0 && b < kBuses) g_send[v][b] = u7(x), changed();
}
bool any_on() {
  for (int c = 0; c < kChains; ++c)
    if (chains::on(c)) return true;
  return false;
}
}  // namespace ins

namespace sc {
const char* mode_name(int m) { return m == kPump ? "PUMP" : m == kDuck ? "DUCK" : "OFF"; }
const char* src_name(int s) {
  static const char* const k[kSrcs] = {"BD", "SD", "RS", "CP", "BT", "LT", "MT", "HT", "CH", "OH", "CY", "CB",
                                       "AINL", "AINR", "AINLR", "V1", "V2", "V3", "V4", "V5", "V6", "V7", "V8"};
  return s >= 0 && s < kSrcs ? k[s] : "?";
}
const char* label(int m, int k) {
  static const char* const n[2][kParams] = {{"DPTH", "ATT", "HOLD", "REL", "SHAP", "THR"}, {"THR", "RAT", "ATT", "REL", "KBAS", "KWID"}};
  return m > kOff && m < kModes && k >= 0 && k < kParams ? n[m - 1][k] : "-";
}
uint8_t def(int m, int k) {
  static const uint8_t d[kModes][kParams] = {{0, 0, 0, 0, 0, 0}, {90, 0, 20, 60, 40, 50}, {50, 70, 10, 50, 0, 0}};
  return m >= 0 && m < kModes && k >= 0 && k < kParams ? d[m][k] : 0;
}
}  // namespace sc

namespace master {
bool on() { return chains::on(ins::kM0) || chains::on(ins::kM0 + 1); }
bool room(int i) {
  if (i < 0 || i >= kAllSlots) return false;
  const int c = i < kSlots ? chain(i) : ins::kBus0 + (i - kSlots) / ins::kSlots;
  return send_type(ins::control.type[c][slot(i)]) || sends_used() < kFxSlots;
}
int next_type(int i, int t, int d) {            // (the master's only)
  const int n = ins::kAllTypes;
  for (int k = 1; k < n; ++k)
    if (const int v = (t + d * k + n * 2) % n; takes(chain(i), slot(i), v)) return v;
  return t;
}
void set_byp(int v) { control.byp = v != 0, changed(); }
void set_src(int v) { control.src = v == kMix ? kMix : kRet, changed(); }
void set_lev(int v) { control.lev = u7(v), changed(); }
void set_trim(int v) { control.trim = (uint8_t)clampi(v, 0, kTrimMax), changed(); }
void set_mix(int i, int v) {
  if (i >= 0 && i < kAllSlots) control.mix[i] = u7(v), changed();
}
void set_pair(int i, int v) {
  if (i >= 0 && i < kSlots) g_pair[i] = v != 0, changed();
}
bool pair(int i) { return i >= 0 && i < kSlots && g_pair[i]; }
int stems_on_main() { return control.known ? kStems - __builtin_popcount(control.off_main) : 0; }
}  // namespace master
}  // namespace core

namespace chains {
using namespace core;
static_assert(kChains == ins::kChains && kKnobs == 2 * 6 + ins::kEqParams + 2 + sc::kParams + 1, "../fx/chain.h's order");

int knob(int c, int j) {
  if (j < 0) return 0;
  if (c == kGlobal) {
    const uint8_t v[kGlobals] = {master::control.byp, master::control.src, master::control.lev, master::control.trim,
                                 g_pair[0], g_pair[1], g_pair[2], g_pair[3], ins::control.route3};
    return j < kGlobals ? v[j] : 0;
  }
  if (!valid(c) || j >= kKnobs) return 0;
  const int s = j / 6, k = j % 6;
  if (j >= kMonAt) return g_mon[c];
  if (j >= kScAt) return j == kScAt ? g_mode[c] : j == kScAt + 1 ? g_src[c] : g_scp[c][j - kScAt - 2];
  if (j >= kEqAt) return ins::eq_param(c, j - kEqAt);
  if (k == 5) return c < ins::kBus0 ? master::kMixDef : master::control.mix[master::slot_index(c, s)];
  return k ? g_knob[c][s][k - 1] : ins::control.type[c][s];
}
void set(int c, int j, int v) {
  if (j < 0) return;
  if (c == kGlobal) {
    if (j == 0) master::set_byp(v);
    else if (j == 1) master::set_src(v);
    else if (j == 2) master::set_lev(v);
    else if (j == 3) master::set_trim(v);
    else if (j < 8) master::set_pair(j - 4, v);
    else if (j == 8) ins::set_route3(v);
    return;
  }
  if (c == kLevels) return ins::set_send(j / ins::kBuses, j % ins::kBuses, v);
  if (!valid(c) || j >= kKnobs) return;
  const int s = j / 6, k = j % 6;
  if (j == kMonAt) ins::set_sc_mon(c, v != 0);
  else if (j == kScAt) ins::set_sc_mode(c, v);
  else if (j == kScAt + 1) ins::set_sc_src(c, v);
  else if (j > kScAt) ins::set_sc_param(c, j - kScAt - 2, v);
  else if (j >= kEqAt) ins::set_eq(c, j - kEqAt, v);
  else if (k == 0) ins::set_type(c, s, v);
  else if (k == 5) master::set_mix(master::slot_index(c, s), v);
  else ins::set_param(c, s, k - 1, v);
}
void clear() {
  const uint8_t off = master::control.off_main, known = master::control.known;
  memset(&ins::control, 0, sizeof ins::control), memset(&master::control, 0, sizeof master::control);
  memset(g_knob, 0, sizeof g_knob), memset(g_mode, 0, sizeof g_mode), memset(g_src, 0, sizeof g_src);
  memset(g_file, 0, sizeof g_file), memset(g_scp, 0, sizeof g_scp), memset(g_mon, 0, sizeof g_mon), memset(g_pair, 0, sizeof g_pair);
  memset(g_send, 0, sizeof g_send);
  for (auto& e : g_eq)
    for (int k = 0; k < ins::kEqParams; ++k) e[k] = ins::kEqFlat(k);
  master::control.lev = master::kLevUnity, master::control.trim = master::kTrimDef;
  memset(master::control.mix, master::kMixDef, sizeof master::control.mix);
  master::control.off_main = off, master::control.known = known;   // (the box's, not the kit's)
  g_changed = true;
}

int put(uint8_t* rec) {
  uint8_t* p = rec;
  *p++ = 1, *p++ = 0, *p++ = 0, *p++ = 0;
  for (int c = 0; c < kChains; ++c)
    for (int j = 0; j < kMonAt; ++j) *p++ = filtered(c, j - kEqAt) && j >= kEqAt ? 0 : (uint8_t)knob(c, j);
  for (int j = 0; j < kGlobals; ++j) *p++ = (uint8_t)knob(kGlobal, j);
  bool sends = false;                           // (a kit without one is still read by a build from before them)
  for (const auto& v : g_send)
    for (uint8_t x : v) sends |= x != 0;
  if (sends) rec[0] = 3, memcpy(p, g_send, sizeof g_send), p += sizeof g_send;
  name_captures();
  for (int k = 0; k < 2 * kChains; ++k)
    if (const char* f = g_file[k >> 1][k & 1]; has_amp(k >> 1) && *f) {
      rec[0] = sends ? 3 : 2, *p++ = (uint8_t)k;
      do *p++ = (uint8_t)*f;
      while (*f++);
    }
  return (int)(p - rec);
}
bool take(const uint8_t* rec, int n) {
  clear();
  if (n < kFxBytes || rec[0] > kFxVersion) return false;
  const uint8_t* p = rec + 4;
  for (int c = 0; c < kChains; ++c)
    for (int j = 0; j < kMonAt; ++j, ++p)
      if (!(j >= kEqAt && filtered(c, j - kEqAt))) set(c, j, *p);   // (a TYPE and a MODE come before their knobs)
  for (int j = 0; j < kGlobals; ++j) set(kGlobal, j, *p++);
  if (rec[0] > 2 && n >= kFxBytes + kSendBytes)
    for (int k = 0; k < kSendBytes; ++k) ins::set_send(k / ins::kBuses, k % ins::kBuses, *p++);
  for (const uint8_t* end = rec + n; rec[0] > 1 && p + 1 < end;) {
    const int k = *p++;
    int m = 0;
    while (p + m < end && p[m]) ++m;
    if (k < 2 * kChains && m < captures::kNameMax && p + m < end) memcpy(g_file[k >> 1][k & 1], p, (size_t)m + 1);
    p += m + 1;
  }
  find_captures();
  g_edited = false;
  return true;
}

bool take_edited() { return g_edited && !(g_edited = false); }
bool take_changed() { return g_changed && !(g_changed = false); }
bool take_filter(int bus, uint8_t* base, uint8_t* width) {
  Filter& f = g_filter[bus];
  *base = f.base, *width = f.width;
  return f.turned && !(f.turned = false);
}
void off_main_is(uint8_t stems) { master::control.off_main = stems, master::control.known = 1; }
void filter_is(int bus, int base, int width) {
  if (bus >= 0 && bus < kFiltered) g_filter[bus] = {u7(base), u7(width), false};
}
void filter(int bus, int* base, int* width) { *base = g_filter[bus].base, *width = g_filter[bus].width; }
void turn_filter(int bus, int base, int width) { g_filter[bus] = {u7(base), u7(width), true}; }
int sends() { return sends_used(); }

void lease_mon(int c, bool on, uint32_t ms) {
  ins::set_sc_mon(c, on);
  if (on && ins::sc_mon(c)) g_mon_until[c] = (ms + 3000) | 1;
}
void renew_mon(int c, uint32_t ms) {
  if (valid(c) && g_mon[c] && g_mon_until[c]) g_mon_until[c] = (ms + 3000) | 1;
}
bool end_mons(uint32_t ms) {
  bool runs = false;
  for (int c = 0; c < kChains; ++c) {
    if (!g_mon_until[c]) continue;
    if (!g_mon[c]) g_mon_until[c] = 0;          // (another way ended it)
    else if ((int32_t)(ms - g_mon_until[c]) > 0) ins::set_sc_mon(c, false);
    else runs = true;
  }
  return runs;
}

bool on(int c) {
  return ins::control.type[c][0] || ins::control.type[c][1] || g_mode[c] || ins::eq_on(c);
}
bool has_amp(int c) { return ins::control.type[c][0] == ins::kAmp || ins::control.type[c][1] == ins::kAmp; }
const char* file(int c, int s) { return valid(c, s) && ins::control.type[c][s] == ins::kAmp ? g_file[c][s] : ""; }
void set_file(int c, int s, const char* name) {
  if (valid(c, s) && ins::control.type[c][s] == ins::kAmp) sniprintf(g_file[c][s], captures::kNameMax, "%s", name), changed();
}
void name_captures() {
  for (int c = 0; c < kChains; ++c)
    for (int s = 0; s < ins::kSlots; ++s)
      if (char* f = g_file[c][s]; ins::control.type[c][s] == ins::kAmp) {
        if (!*f) sniprintf(f, captures::kNameMax, "%s", captures::file_for(g_knob[c][s][0]));
      } else {
        *f = 0;
      }
}
void find_captures() {                          // (one that is gone plays what MODL picks, as upstream's, and comes back with its file)
  for (int c = 0; c < kChains; ++c)
    for (int s = 0; s < ins::kSlots; ++s) {
      if (ins::control.type[c][s] != ins::kAmp || !g_file[c][s][0]) continue;
      const int v = captures::knob_for(g_file[c][s], g_knob[c][s][0]);
      if (v >= 0 && v != g_knob[c][s][0]) g_knob[c][s][0] = (uint8_t)v, g_changed = true;
    }
}
bool has_send(int c) { return master::send_type(ins::control.type[c][0]) || master::send_type(ins::control.type[c][1]); }
}  // namespace chains
