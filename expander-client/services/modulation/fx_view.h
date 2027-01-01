// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/fx_view.h - INSERTS and MASTER on the touchscreen: what the two pages show (sidecar-firmware ace19d7
// pi/engine/insfx_pi.cpp) and what their keys say, the console's ins=, mfx= and out=Vn: (core/fx/insert.cpp, master.cpp,
// out.cpp). Included at the end of modulation_svc.cpp, after scene_line.h.
//
// OUT, LEV, PAN and WID are the Rytm's kit's: a line for them goes on to the client mod ('I' 'V', box/inserts.c), and what is
// shown is what the voice's TRACK OUT has. A voice on no machine of Sidecar's has none: TRK. The meters are asked of TRACK OUT
// and MASTER with each view ('K' 'P', ../common/meters.h).
#pragma once
#include "../common/meters.h"
#include "../common/send_names.h"
#include "fx/insert.h"
#include "fx/master.h"
#include "fx/send_fx.h"
#include "sidecar_insfx.h"
#include "sidecar_mfx.h"

namespace {
constexpr int kOutKnobs = 3;                    // LEV PAN WID
constexpr uint8_t kOutDef[kOutKnobs] = {100, 64, 64};

int whole(float x) { return x < 0 ? 0 : x > 127 ? 127 : (int)(x + 0.5f); }

template <class V>
void eq_line(char* to, int cap, V playing) {
  const core::ins::Labels& l = core::ins::eq_labels();
  Text o(to, cap);
  for (int k = 0; k < core::ins::kEqParams; ++k) {
    char b[12];
    core::ins::eq_value_text(k, playing(k), b, sizeof b);
    o.s(k ? "  " : "").s(l.label[k]).c(' ').s(b);
  }
}
template <class S, class V>
void slot_view(S& x, int c, int s, V playing) {
  using namespace core::ins;
  const int type = control.type[c][s];
  const Labels& l = labels(type);
  x.type = type;
  Text(x.name, sizeof x.name).s(l.name);
  for (int k = 0; k < kParams; ++k) {
    Text(x.label[k], sizeof x.label[k]).s(l.label[k]);
    x.v[k] = (unsigned char)playing(4 * s + k), x.base[k] = (unsigned char)param(c, s, k), x.def[k] = l.def[k];
    if (type) slot_value_text(c, s, k, param(c, s, k), x.val[k], sizeof x.val[k]);
    else x.val[k][0] = 0;
  }
}
}  // namespace

// A chain's P1..P8 or EQ knob 8..11 as it plays: under LFO and MORPH
int Mod::fx_playing(int c, int p) const {
  const Tid t = tid(kIns, c, p);
  const int v = moved_eq(t) ? whole(base(t)) : chains::knob(c, chain_at(p)), k = at[t];
  return k ? whole((float)v * (float)e[k - 1].s / EXB_MOD_ONE + (float)e[k - 1].o) : v;
}
void Mod::ask_meters(int inst) {
  const uint8_t m[2] = {meters::kAsk[0], meters::kAsk[1]};
  if (inst >= 0) exb_send(inst, EXB_EV_MSG, 0, 0, m, sizeof m, 0);
}
bool Mod::meter(int from, const uint8_t* d, int n) {
  if (n != meters::kAnswer || d[0] != meters::kAsk[0] || d[1] != meters::kAsk[1]) return false;
  for (int c = 0; c < 2; ++c) {
    if (from == fx.master) mfx_peak[c] = d[2 + c];
    for (int t = 0; t < kTracks; ++t)
      if (uint8_t& p = out_peak[kTrackVoice[t]][c]; from == fx.out[t] && d[2 + c] > p) p = d[2 + c];
  }
  page_meter(from, d + 4);
  return true;
}

// A few chains a step: some 90 texts
bool Mod::compose_ins() {
  sidecar_insfx_view_t& v = ins_view;
  constexpr int kChainsNow = 2;
  if (ins_at < SIF_CHAINS) {
    for (int i = 0; i < kChainsNow && ins_at < SIF_CHAINS; ++i, ++ins_at) {
      const int c = ins_at;
      const auto now = [&](int p) { return fx_playing(c, p); };
      for (int s = 0; s < core::ins::kSlots; ++s) slot_view(v.slot[c][s], c, s, now);
      memset(v.peq[c], 0, sizeof v.peq[c]);
      if (core::ins::eq_on(c)) eq_line(v.peq[c], sizeof v.peq[c], [&](int k) { return now(8 + k); });
    }
    return false;
  }
  ins_at = 0;
  v.valid = 1;
  v.track = selected < kTracks ? selected : -1, v.voice = v.track < 0 ? -1 : kTrackVoice[v.track];
  for (int i = 0; i < SIF_VOICES; ++i)
    for (int b = 0; b < SIF_BUSES; ++b) v.send[i][b] = (unsigned char)core::ins::send_knob(i, b);
  for (int k = 0; k < 2; ++k) {
    const int t = core::fx::control.knob[k][0];
    Text o(v.bus_fx[k], sizeof v.bus_fx[k]);
    if (const char* n = send_names::builtin(t)) o.s(n);
    else o.s("UFX").d(t - send_names::kFirstUser + 1);
    v.bus_post[k] = core::fx::control.knob[k][1] >= 64;
  }
  v.bus_post[2] = core::ins::control.route3;
  memcpy(v.out_def, kOutDef, sizeof v.out_def);
  for (int i = 0; i < SIF_VOICES; ++i) {
    int inst = -1;
    for (int t = 0; inst < 0 && t < kTracks; ++t)
      if (kTrackVoice[t] == i) inst = fx.out[t];
    v.out_route[i] = (unsigned char)core::ui::out_route(i);
    for (int k = 0; k < kOutKnobs; ++k) {
      const int x = inst < 0 ? -1 : exb_param_value(inst, k), set = x < 0 ? kOutDef[k] : x >> 7, y = at[tid(kOut, i, k)];
      v.out_base[i][k] = (unsigned char)set;
      v.out_v[i][k] = (unsigned char)(y && x >= 0 ? whole(((float)x * (float)e[y - 1].s / EXB_MOD_ONE + (float)e[y - 1].o) / 128.0f) : set);
      Text o(v.out_val[i][k], sizeof v.out_val[i][k]);
      if (k == 1 && set == 64) o.c('C');
      else if (k == 1) o.c(set < 64 ? 'L' : 'R').d(set < 64 ? 64 - set : set - 64);
      else o.d(set);
    }
    memcpy(v.out_peak[i], out_peak[i], sizeof v.out_peak[i]);
  }
  memset(out_peak, 0, sizeof out_peak);
  for (int t = 0; t < kTracks; ++t)
    if (v.out_route[kTrackVoice[t]]) ask_meters(fx.out[t]);
  v.gen = hash(&v, offsetof(sidecar_insfx_view_t, gen));
  return true;
}
void Mod::compose_mfx() {
  namespace m = core::master;
  sidecar_mfx_view_t& v = mfx_view;
  memset(&v, 0, sizeof v);
  v.valid = 1, v.on = m::on(), v.byp = m::control.byp, v.mix = m::control.src == m::kMix;
  v.lev = m::control.lev, v.lev_def = m::kLevUnity, v.rep = m::control.known, v.onmain = (unsigned char)m::stems_on_main();
  v.in = mfx_peak[0], v.out = mfx_peak[1];
  for (int i = 0; i < SMF_SLOTS; ++i) {
    const int c = m::chain(i), s = m::slot(i), type = core::ins::control.type[c][s];
    sidecar_mfx_slot_t& x = v.slot[i];
    slot_view(x, c, s, [&](int p) { return fx_playing(c, p); });
    Text(x.next, sizeof x.next).s(core::ins::type_name(m::next_type(i, type, 1)));
    x.send = m::send_type(type), x.mix = m::control.mix[i], x.mixdef = m::kMixDef;
    x.amp = type == core::ins::kAmp, x.pair = m::pair(i);
  }
  if (core::ins::eq_on(m::kEqChain)) eq_line(v.peq, sizeof v.peq, [&](int k) { return fx_playing(m::kEqChain, 8 + k); });
  mfx_peak[0] = mfx_peak[1] = 0;
  if (v.on) ask_meters(fx.master);
  v.gen = hash(&v, offsetof(sidecar_mfx_view_t, gen));
}

// A knob set here is the knob itself: MORPH lets go of it until the fader moves (upstream's fx::edited)
void Mod::fx_edited(Tid t) {
  if (at[t] && e[at[t] - 1].morph) e[at[t] - 1].held = true;
  pages::changed();
}
// ins=C:S:type:T | C:S:p1..p4:V | C:S:off | Bn:S:mix:V | C:eq:hpf|lpf|low|high:V | C:eq:off | B1|B2:eq:base|width:V | Vn:send:B:V |
// B3:route:pre|post | C:sc:... (web_status.h)
bool Mod::ins_line(const SceneLine& x, Text& o) {
  using namespace core::ins;
  int c = 0, v = 0;
  while (c < kChains && !x.is(0, chain_name(c))) ++c;
  if (c == kChains) return false;
  const int s = x.is(1, "A") ? 0 : x.is(1, "B") ? 1 : -1;
  if (s >= 0 && !slot_words(x, 2, c, s, o)) return false;
  if (s >= 0) {
    if (o.n) return true;                       // refused: it has said why
  } else if (x.is(1, "sc")) {
    if (!sc_line(x, c, o)) return false;
    if (o.n) return true;
  } else if (x.is(1, "eq") && (x.is(2, "base") || x.is(2, "width")) && (c == kBus0 || c == kBus0 + 1)) {
    int b = 0, w = 0;
    if (!x.dec(3, 0, 127, &v)) return false;
    chains::filter(c - kBus0, &b, &w), chains::turn_filter(c - kBus0, x.is(2, "base") ? v : b, x.is(2, "base") ? w : v);
    fx_edited(tid(kIns, c, 8)), fx_edited(tid(kIns, c, 9));
  } else if (x.is(1, "eq")) {
    if (!eq_words(x, 2, c)) return false;
  } else if (x.is(1, "send") && c < kVoices && x.dec(2, 1, kBuses, &v)) {
    const int b = v - 1;
    if (!x.dec(3, 0, 127, &v)) return false;
    set_send(c, b, v), fx_edited(tid(kIsnd, c, b));
  } else if (x.is(1, "route") && c == kBus0 + 2 && (x.is(2, "pre") || x.is(2, "post"))) {
    set_route3(x.is(2, "post"));
  } else {
    return false;
  }
  o.s("ins: ").s(chain_name(c)).c(' ').s(type_name(control.type[c][0])).c('/').s(type_name(control.type[c][1])).s(eq_on(c) ? "/EQ" : "");
  return true;
}
// type:T, p1..p4:V, mix:V or off from field `i` on; text in `o`: the slot does not take it
bool Mod::slot_words(const SceneLine& x, int i, int c, int s, Text& o) {
  using namespace core::ins;
  const int slot = core::master::slot_index(c, s);
  int v = 0, t = 0;
  if (x.is(i, "off")) return set_type(c, s, core::ins::kOff), true;
  if (x.is(i, "type")) {
    while (t < kAllTypes && !x.is(i + 1, type_name(t))) ++t;
    if (t == kAllTypes) return false;
    set_type(c, s, t);
    if (control.type[c][s] != t) no(o).s("ins: ").s(type_name(t)).s(t == kAmp ? " is not for a bus" : c < kBus0 ? " is not for a voice" : ": no room for another send FX");
    return true;
  }
  if (!x.dec(i + 1, 0, 127, &v)) return false;
  if (x.is(i, "mix") && slot >= 0) return core::master::set_mix(slot, v), fx_edited(tid(kMfx, 0, 1 + slot)), true;
  for (int k = 0; k < kParams; ++k) {
    const char name[3] = {'p', (char)('1' + k), 0};
    if (x.is(i, name)) return set_param(c, s, k, v), fx_edited(tid(kIns, c, 4 * s + k)), true;
  }
  return false;
}
bool Mod::eq_words(const SceneLine& x, int i, int c) {
  using namespace core::ins;
  static const char* const kEq[kEqParams] = {"hpf", "lpf", "low", "high"};
  int v = 0;
  for (int k = 0; k < kEqParams; ++k) {
    if (x.is(i, "off")) set_eq(c, k, kEqFlat(k));
    else if (x.is(i, kEq[k])) return x.dec(i + 1, 0, 127, &v) && (set_eq(c, k, v), fx_edited(tid(kIns, c, 8 + k)), true);
  }
  return x.is(i, "off");
}
// mfx=byp:0|1 | src:ret|mix | lev:V | trim:0..-24 | reset | stats | S:type:T | S:p1..p4:V | S:mix:V | S:pair:0|1 | S:off (S 1..4) | eq:...
bool Mod::mfx_line(const SceneLine& x, Text& o) {
  namespace m = core::master;
  int v = 0, i = 0;
  if (x.is(0, "byp") && x.dec(1, 0, 1, &v)) m::set_byp(v);
  else if (x.is(0, "src") && (x.is(1, "ret") || x.is(1, "mix"))) m::set_src(x.is(1, "mix") ? m::kMix : m::kRet);
  else if (x.is(0, "lev") && x.dec(1, 0, 127, &v)) m::set_lev(v), fx_edited(tid(kMfx, 0, 0));
  else if (x.is(0, "trim")) {
    if (x.n != 2 || !number(x.f[1], x.len[1], -m::kTrimMax, 0, &v)) return false;
    m::set_trim(-v);
  } else if (x.n == 1 && x.is(0, "reset")) {    // the buses' slots keep their TYPEs and MIX
    for (int k = 0; k < m::kSlots; ++k) core::ins::set_type(m::chain(k), m::slot(k), core::ins::kOff), m::set_mix(k, m::kMixDef), m::set_pair(k, 0);
    for (int k = 0; k < core::ins::kEqParams; ++k) core::ins::set_eq(m::kEqChain, k, core::ins::kEqFlat(k));
    m::set_byp(0), m::set_src(m::kRet), m::set_lev(m::kLevUnity), m::set_trim(m::kTrimDef), pages::changed();
  } else if (x.n == 1 && x.is(0, "stats")) {    // (upstream's are its board's: here the line below is all there is)
  } else if (x.is(0, "eq")) { if (!eq_words(x, 1, m::kEqChain)) return false; }
  else if (!x.dec(0, 1, m::kSlots, &i)) return false;
  else if (x.is(1, "pair") && x.dec(2, 0, 1, &v)) m::set_pair(i - 1, v);
  else if (!slot_words(x, 1, m::chain(i - 1), m::slot(i - 1), o)) return false;
  else if (o.n) return true;
  o.s("mfx: ").s(m::control.byp ? "BYPASS" : "on").s(", src ").s(m::control.src == m::kMix ? "MIX" : "RET").s(", lev ").d(m::control.lev).s(", trim ").d(-(int)m::control.trim);
  for (i = 0; i < m::kSlots; ++i)
    if (const int t = core::ins::control.type[m::chain(i)][m::slot(i)]) o.s(", ").d(i + 1).c(' ').s(core::ins::type_name(t));
  return true;
}
// out=Vn:trk|pre|post | Vn:lev|pan|wid:V: the kit's values, which the mod keeps
bool Mod::out_line(const SceneLine& x, Text& o) {
  static const char* const kWord[] = {"trk", "pre", "post", "lev", "pan", "wid"};
  int c = 0, w = 0, v = 0;
  while (c < SIF_VOICES && !x.is(0, core::ins::chain_name(c))) ++c;
  while (w < 6 && !x.is(1, kWord[w])) ++w;
  if (c == SIF_VOICES || w == 6 || (w >= 3 && !x.dec(2, 0, 127, &v))) return false;
  bool there = false;
  for (int t = 0; t < kTracks; ++t) there |= kTrackVoice[t] == c && fx.out[t] >= 0;
  const uint8_t m[5] = {'I', 'V', (uint8_t)c, (uint8_t)(w < 3 ? 0 : w - 2), (uint8_t)(w < 3 ? w : v)};
  o.s("out: ").s(core::ins::chain_name(c)).c(' ');
  if (!there) return no(o).s("plays no machine of Sidecar's"), true;
  if (!tell(m, sizeof m)) return no(o).s("NOT SET"), true;
  o.s(kWord[w]);
  if (w >= 3) o.c(' ').d(v), fx_edited(tid(kOut, c, w - 3));
  return true;
}

bool Mod::fx_line(int from, const char* l, int n, Text& o) {
  const SceneLine x(l + 4, n - 4);
  const bool ins = !memcmp(l, "ins", 3), mfx = !memcmp(l, "mfx", 3), out = !memcmp(l, "out", 3);
  if (!ins && !mfx && !out) return false;
  if (x.n && (ins ? ins_line(x, o) : mfx ? mfx_line(x, o) : out_line(x, o))) return say(from, o), true;
  o = Text(o.b, o.cap);
  if (ins) cannot(o, "ins", l, n, "ins=C:A|B:type:T|p1..p4:V|mix:V|off | C:eq:hpf|lpf|low|high|base|width:V | C:sc:mode|src|p1..p6|mon|off | Vn:send:B:V | B3:route:pre|post");
  else if (mfx) cannot(o, "mfx", l, n, "mfx=byp:0|1 | src:ret|mix | lev:V | trim:-N | reset | N:type:T|p1..p4:V|mix:V|pair:0|1|off | eq:hpf|lpf|low|high:V");
  else cannot(o, "out", l, n, "out=Vn:trk|pre|post|lev:V|pan:V|wid:V");
  return say(from, o), true;
}
