// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/ins_text.cpp - see ins_text.h.
#include "ins_text.h"

#include <string.h>

#include "../modulation/captures.h"
#include "../modulation/chains.h"
#include "fx/insert.h"
#include "fx/master.h"

// chains.cpp asks these of the card's captures, which only Modulation lists: here a capture is the name its record has
namespace captures {
void look() {}
const char* file_for(int) { return ""; }
int knob_for(const char*, int) { return -1; }
void text(int, int, int, char* b, int) { b[0] = 0; }
}  // namespace captures

namespace ins_text {
Kit kit;
bool decays;

namespace {
using namespace core;
constexpr int kWords = 10, kWord = 12;          // upstream's kLineWords, and the most it keeps of one
constexpr const char* kRoutes[3] = {"TRK", "PRE", "POST"};
constexpr uint8_t kPlain[4] = {0, 100, 64, 64};

uint8_t decay[kVoices];
char files[ins::kChains][ins::kSlots][captures::kNameMax];

int num(const char* p) {                        // -1 none
  if (*p < '0' || *p > '9') return -1;
  int v = 0;
  while (*p >= '0' && *p <= '9' && v < 100000) v = v * 10 + (*p++ - '0');
  return v;
}
uint8_t u7(int v) { return (uint8_t)(v > 127 ? 127 : v); }
template <class F>
int named(const char* s, int n, F name) {
  for (int k = 0; k < n; ++k)
    if (txt::same_nocase(s, name(k))) return k;
  return -1;
}
int chain_of(const char* s) { return named(s, ins::kChains, ins::chain_name); }
int slot_of(const char* s) { return txt::same_nocase(s, "A") ? 0 : txt::same_nocase(s, "B") ? 1 : -1; }
int type_of(const char* s) {
  const int t = named(s, ins::kAllTypes, ins::type_name);
  if (t >= 0) return t;
  if (txt::same_nocase(s, "TREM")) return ins::kTrem;
  if (txt::same_nocase(s, "RING")) return ins::kRing;
  const int v = num(s);
  return v < ins::kAllTypes ? v : -1;
}
int mode_of(const char* s) {
  const int m = named(s, sc::kModes, sc::mode_name);
  return m >= 0 ? m : s[0] >= '0' && s[0] < '0' + sc::kModes && !s[1] ? s[0] - '0' : -1;
}
int source_of(const char* s) {
  const int k = named(s, sc::kSrcs, sc::src_name);
  return k < 0 && txt::same_nocase(s, "AIN") ? (int)sc::kAinLR : k;
}
// DUCK's fifth knob was an HPF before 0.5.2: the KBAS with the same corner (upstream's kbas_from_old_hpf, whose
// log2f(2 * exp2f(x)) is 1 + x)
int kbas_of(int hpf) {
  if (hpf <= 0) return 0;
  const int k = 1 + (int)(126.0f * (1.0f + 6.0f * (float)u7(hpf) / 127.0f) / 9.93709f + 0.5f);
  return u7(k);
}
bool out_line(char (*w)[kWord], int n) {
  const char* s = w[1];
  if (txt::lower(*s) == 'v') ++s;
  const int v = s[0] - '1', route = txt::same_nocase(w[2], "TRACK") ? 0 : named(w[2], 3, [](int k) { return kRoutes[k]; });
  if (v < 0 || v >= kVoices || s[1] || route < 0) return false;
  kit.out[v][0] = (uint8_t)route;
  for (int k = 0; k < 4 && 3 + k < n; ++k) {
    const char* const p = w[3 + k];             // (its reader takes a '-': only -0 is a value)
    const int x = txt::same_nocase(p, "OFF") || (*p == '-' && !num(p + 1)) ? 0 : num(p);
    if (x < 0 || x > 127) return false;
    (k < 3 ? kit.out[v][1 + k] : decay[v]) = (uint8_t)x;
  }
  return true;
}
void master_line(char (*w)[kWord], int n) {
  if (num(w[1]) >= 0) master::set_byp(num(w[1]));
  if (n > 2) master::set_src(txt::same_nocase(w[2], "MIX") ? master::kMix : master::kRet);
  if (n > 3 && num(w[3]) >= 0) master::set_lev(num(w[3]));
  for (int i = 0; i < master::kSlots && 4 + i < n; ++i)
    if (num(w[4 + i]) >= 0) master::set_mix(i, num(w[4 + i]));
  if (n > 8 && num(w[8]) >= 0)
    for (int i = 0; i < master::kSlots; ++i) master::set_pair(i, num(w[8]) >> i & 1);
  if (n <= 9) return;
  const int down = w[9][0] == '-' ? num(w[9] + 1) : num(w[9]) == 0 ? 0 : -1;
  if (down >= 0) master::set_trim(down);
}
bool sidechain_line(char (*w)[kWord], int n) {
  const int c = chain_of(w[1]), m = mode_of(w[2]);
  const bool sc = txt::same_nocase(w[0], "SC");
  if (sc && m == sc::kOff) return c >= 0 && (ins::set_sc_mode(c, m), true);
  const int from = n >= 4 ? source_of(w[3]) : -1;
  if (c < 0 || m <= 0 || from < 0) return false;
  const bool old = m == sc::kDuck && sc;
  ins::set_sc_mode(c, m), ins::set_sc_src(c, from);
  for (int k = 0; k < sc::kParams && 4 + k < n; ++k) {
    int v = num(w[4 + k]);
    if (old && k == 4 && v >= 0) v = kbas_of(v);
    if (old && k == 5) v = 0;
    if (v >= 0) ins::set_sc_param(c, k, v);
  }
  if (old && n < 9) ins::set_sc_param(c, 4, kbas_of(40)), ins::set_sc_param(c, 5, 0);
  return true;
}
bool slot_line(char (*w)[kWord], int n) {
  const int c = chain_of(w[0]), s = slot_of(w[1]), t = type_of(w[2]);
  if (c < 0 || s < 0 || t < 0) return false;
  ins::set_type(c, s, t);
  if (ins::control.type[c][s] != t) return false;   // (a TYPE the slot cannot take)
  for (int k = 0; k < ins::kParams && 3 + k < n; ++k)
    if (num(w[3 + k]) >= 0) ins::set_param(c, s, k, num(w[3 + k]));
  const int mix = 3 + ins::kParams;
  if (master::send_type(t) && c < ins::kM0 && n > mix && num(w[mix]) >= 0) master::set_mix(master::slot_index(c, s), num(w[mix]));
  return true;
}
txt::Out& words(txt::Out* o, const char* a, const char* b, const char* c = nullptr) {
  o->raw(a).ch(' ').raw(b);
  if (c) o->ch(' ').raw(c);
  return *o;
}
}  // namespace

void kit_clear() {
  for (auto& v : kit.out) memcpy(v, kPlain, sizeof v);
  for (auto& f : kit.filter) f[0] = 0, f[1] = 127;
}
bool kit_plain() {
  const Kit is = kit;
  kit_clear();
  const bool plain = !memcmp(&is, &kit, sizeof is);
  return kit = is, plain;
}

int text(const uint8_t* rec, int n, txt::Out* o) {
  if (!n) chains::clear();
  else if (!chains::take(rec, n)) return 0;
  for (int b = 0; b < kFilters; ++b) chains::filter_is(b, kit.filter[b][0], kit.filter[b][1]);
  o->raw("# Sidecar inserts: CHAIN SLOT TYPE P1 P2 P3 P4 / PEQ CHAIN HPF LPF LOW HIGH / AMP CHAIN SLOT FILE / SEND Vn B1 B2 B3 / "
         "ROUTE B3 PRE|POST / OUT Vn TRK|PRE|POST LEV PAN WID DEC\n");
  auto value = [&](int v) { o->ch(' ').num((uint32_t)v); };
  for (int c = 0; c < ins::kChains; ++c)
    for (int s = 0; s < ins::kSlots; ++s) {
      const int t = ins::control.type[c][s];
      const char* const slot = s ? "B" : "A";
      if (!t) continue;
      words(o, ins::chain_name(c), slot, ins::type_name(t));
      for (int k = 0; k < ins::kParams; ++k) value(ins::param(c, s, k));
      if (master::send_type(t) && c < ins::kM0) value(master::control.mix[master::slot_index(c, s)]);
      o->ch('\n');
      if (const char* f = chains::file(c, s); *f) words(&o->raw("AMP "), ins::chain_name(c), slot, f).ch('\n');
    }
  for (int c = 0; c < ins::kChains; ++c) {
    if (!ins::eq_on(c)) continue;
    words(o, "PEQ", ins::chain_name(c));
    for (int k = 0; k < ins::kEqParams; ++k) value(ins::eq_param(c, k));
    o->ch('\n');
  }
  for (int c = 0; c < ins::kChains; ++c) {
    if (!ins::sc_on(c)) continue;
    words(o, ins::sc_mode(c) == sc::kDuck ? "SCK" : "SC", ins::chain_name(c), sc::mode_name(ins::sc_mode(c)));
    o->ch(' ').raw(sc::src_name(ins::sc_src(c)));
    for (int k = 0; k < sc::kParams; ++k) value(ins::sc_param(c, k));
    o->ch('\n');
  }
  for (int v = 0; v < kVoices; ++v) {
    if (!ins::send_knob(v, 0) && !ins::send_knob(v, 1) && !ins::send_knob(v, 2)) continue;
    words(o, "SEND", ins::chain_name(v));
    for (int bus = 0; bus < ins::kBuses; ++bus) value(ins::send_knob(v, bus));
    o->ch('\n');
  }
  if (ins::control.route3) o->raw("ROUTE B3 POST\n");
  for (int v = 0; v < kVoices; ++v) {
    const uint8_t* q = kit.out[v];
    if (!memcmp(q, kPlain, sizeof kPlain)) continue;
    words(o, "OUT", ins::chain_name(v), kRoutes[q[0] < 3 ? q[0] : 0]);
    for (int k = 1; k < 4; ++k) value(q[k]);
    o->raw(" 0\n");                             // (DEC: no page of the port sets it yet)
  }
  const master::Control& m = master::control;
  int pairs = 0;
  bool plain = !m.byp && m.src == master::kRet && m.lev == master::kLevUnity && m.trim == master::kTrimDef;
  for (int i = 0; i < master::kSlots; ++i) pairs |= master::pair(i) << i, plain &= m.mix[i] == master::kMixDef;
  if (plain && !pairs) return o->n;
  o->raw("MFX ").num(m.byp).raw(m.src == master::kMix ? " MIX" : " RET"), value(m.lev);
  for (int i = 0; i < master::kSlots; ++i) value(m.mix[i]);
  value(pairs);
  if (m.trim != master::kTrimDef) o->raw(m.trim ? " -" : " ").num(m.trim);
  o->ch('\n');
  return o->n;
}

void begin() {
  chains::clear(), kit_clear();
  for (int b = 0; b < kFilters; ++b) chains::filter_is(b, 0, 127);
  memset(decay, 0, sizeof decay), memset(files, 0, sizeof files);
}
bool line(const char* b) {
  char w[kWords][kWord];
  int n = 0;
  for (const char* p = b; n < kWords; ++n) {
    while (*p == ' ') ++p;
    if (!*p) break;
    int k = 0;
    for (; *p && *p != ' '; ++p)
      if (k < kWord - 1) w[n][k++] = *p;
    w[n][k] = 0;
  }
  auto is = [&](const char* name, int least) { return n >= least && txt::same_nocase(w[0], name); };
  if (is("OUT", 3)) return out_line(w, n);
  if (is("MFX", 2)) return master_line(w, n), true;
  if (is("SEND", 5)) {
    const int c = chain_of(w[1]);
    if (c < 0 || c >= kVoices) return false;
    for (int bus = 0; bus < ins::kBuses; ++bus) {
      if (num(w[2 + bus]) < 0) return false;
      ins::set_send(c, bus, u7(num(w[2 + bus])));
    }
    return true;
  }
  if (is("AMP", 4)) {                           // the file: the rest of the line, with its spaces
    const int c = chain_of(w[1]), s = slot_of(w[2]);
    if (c < 0 || (c >= ins::kBus0 && c < ins::kM0) || s < 0) return false;
    const char* p = b;
    for (int k = 0; k < 3; ++k) {
      while (*p == ' ') ++p;
      while (*p && *p != ' ') ++p;
    }
    while (*p == ' ') ++p;
    return txt::copy(files[c][s], captures::kNameMax, p), true;
  }
  if (is("ROUTE", 3)) return ins::set_route3(txt::same_nocase(w[2], "POST")), true;
  if (is("PEQ", 3)) {
    const int c = chain_of(w[1]);
    if (c < 0) return false;
    for (int k = 0; k < ins::kEqParams; ++k) {
      const int v = 2 + k < n ? num(w[2 + k]) : -1;
      ins::set_eq(c, k, v >= 0 ? v : ins::kEqFlat(k));
    }
    return true;
  }
  if (is("SC", 3) || is("SCK", 4)) return sidechain_line(w, n);
  return n >= 3 && slot_line(w, n);
}
int end(uint8_t* rec) {
  for (int c = 0; c < ins::kChains; ++c)
    for (int s = 0; s < ins::kSlots; ++s)
      if (files[c][s][0]) chains::set_file(c, s, files[c][s]);
  for (int b = 0; b < kFilters; ++b) chains::take_filter(b, &kit.filter[b][0], &kit.filter[b][1]);
  decays = false;
  for (const uint8_t d : decay) decays |= d != 0;
  return chains::put(rec);
}
}  // namespace ins_text
