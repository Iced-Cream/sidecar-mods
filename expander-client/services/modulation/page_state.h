// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/page_state.h - what the LFO and MORPH pages ask for and set (shim/lfo.h, shim/mod/), on the service's
// own state: upstream core/lfo.cpp's names and the order of its lists, and of core/mod's what the pages call. Included at the
// end of modulation_svc.cpp, which has the state.
//
// Different from upstream: TGT lists only what the port's LFOs move (Mod::offers), so not an insert the box has not. A
// target another way set, by a console line or in a kit, still shows. A voice's P is unused ("-") where its service calls it
// "P<n>", which is how the services name those the machine has no label for, and on a voice that plays no machine.
#pragma once

namespace {
Mod* it;                                        // the instance the pages are of: the blob has one

// ---- the LFOs' targets by upstream's numbers
bool is_voice(int t) { return t >= core::lfo::kTVoice && t < core::lfo::kTFx; }
Tid lfo_tid(int t, int p) {
  using namespace core::lfo;
  if (t <= 0 || t >= kTRt) return 0;
  return t < kTFx       ? tid(kV, t - kTVoice, p)
         : t < kTIns    ? tid(kFx, t - kTFx, p)
         : t < kTOut    ? tid(kIns, t - kTIns, p)
         : t < kTMaster ? tid(kOut, t - kTOut, p)
         : t < kTMfx    ? tid(kIns, 11 + t - kTMaster, p)
         : t < kTSnd    ? tid(kMfx, 0, p)
         : t < kTIsnd   ? tid(kSnd, t - kTSnd, p)
                        : tid(kIsnd, t - kTIsnd, p);
}
int lfo_target(Tid x) {
  using namespace core::lfo;
  const int i = index_of(x);
  switch (kind_of(x)) {
    case kV: return kTVoice + i;
    case kFx: return kTFx + i;
    case kIns: return i < 11 ? kTIns + i : kTMaster + i - 11;
    case kOut: return kTOut + i;
    case kMfx: return kTMfx;
    case kSnd: return kTSnd + i;
    case kIsnd: return kTIsnd + i;
    default: return 0;
  }
}
// A voice shows under one of its tracks: the first that plays a machine of Sidecar's (before the box has said: may play
// one), else its first
int track_of_voice(int v) {
  int first = -1;
  for (int t = 0; t < kTracks; ++t) {
    if (kTrackVoice[t] != v) continue;
    if (!it->rytm.on || it->rytm.machine[t] == kNoMachine) return t;
    if (first < 0) first = t;
  }
  return first;
}
int voice_rank(int v) {                         // its place among the eight, in track order
  int r = 0;
  for (int o = 0; o < 8; ++o) r += track_of_voice(o) < track_of_voice(v);
  return r;
}
int nth_param(uint32_t used, int n) {
  for (int k = 0; k < kVoiceParams; ++k)
    if (used >> k & 1 && n-- == 0) return k;
  return 0;
}
}  // namespace

namespace core {
namespace lfo {
namespace {
void from_set(const modsvc::LfoSet& x, Settings* s) {
  *s = Settings{(uint8_t)lfo_target(x.t), (uint8_t)(x.t ? mod::param_of(x.t) : 0), x.wave, x.rate, x.sync, x.retrig, x.depth, {}, {}};
  memcpy(s->step, x.step, sizeof s->step), memcpy(s->shape, x.shape, sizeof s->shape);
}
modsvc::LfoSet to_set(const Settings& s) {
  modsvc::LfoSet x = {lfo_tid(s.target, s.param), s.wave, s.rate, s.sync, s.retrig, s.depth, 0, {}, {}};
  memcpy(x.step, s.step, sizeof x.step), memcpy(x.shape, s.shape, sizeof x.shape);
  return x;
}
int in(int v, int n) { return v < 0 ? 0 : v >= n ? n - 1 : v; }
}  // namespace

const Settings& get(int i) {
  static Settings s;
  from_set(it->lfo.set[in(i, kLfos)], &s);
  return s;
}
bool set(int i, const Settings& s) {
  if (i < 0 || i >= kLfos) return false;
  const modsvc::LfoSet was = it->lfo.set[i];
  if (!it->lfo.put(i, to_set(s), it->tp)) return false;
  if (memcmp(&was, &it->lfo.set[i], sizeof was)) it->lfo_dirty = true;
  return true;
}
void preset(Settings* s, int which) {
  modsvc::LfoSet x = to_set(*s);
  modsvc::Lfos::preset(&x, which, it->next_seed());
  memcpy(s->step, x.step, sizeof s->step), memcpy(s->shape, x.shape, sizeof s->shape);
}
float phase(int i) { return it->lfo.run[in(i, kLfos)].ph; }
float out(int i) { return it->lfo.run[in(i, kLfos)].w; }
float design_at(const Settings& s, float ph) { return modsvc::design_at(to_set(s), ph); }
float wave_at(const Settings& s, float ph, uint32_t seed) {
  using namespace modsvc;
  if (s.wave == lfo::kSampleHold || s.wave == lfo::kRandom) {   // a picture that stands still: four values a cycle
    uint32_t r = seed | 1;
    float v[5];
    for (float& x : v) x = rnd(r);
    v[4] = v[0];
    const float x = clampf(ph, 0.0f, 0.99999f) * 4;
    const int k = (int)x;
    return s.wave == lfo::kSampleHold ? v[k] : v[k] + (v[k + 1] - v[k]) * smooth(x - k);
  }
  Lfos::Run r = {};
  return Lfos::shaped(to_set(s), ph, r, false);
}

// ---- names
const char* preset_name(int w) {
  static const char* const k[kPresets] = {"RAMP", "TRI", "STEPS", "RND"};
  return k[in(w, kPresets)];
}
const char* wave_name(int w) {
  static const char* const k[kWaves] = {"SINE", "TRI", "SAW+", "SAW-", "SQR", "S&H", "RND", "DESIGN"};
  return k[in(w, kWaves)];
}
const char* retrig_name(int r) {
  static const char* const k[kRetrigs] = {"FREE", "TRIG", "PLAY"};
  return k[in(r, kRetrigs)];
}
const char* shape_name(int s) {
  static const char* const k[kShapes] = {"HOLD", "RAMP", "SMTH"};
  return k[in(s, kShapes)];
}
void rate_name(const Settings& s, char* b, int cap) {
  static const char* const k[kDivs] = {"1/32", "1/16T", "1/16", "1/8T", "1/16D", "1/8", "1/4T", "1/8D", "1/4", "1/2T",
                                       "1/4D", "1/2", "1BART", "1/2D", "1BAR", "1BARD", "2BAR", "4BAR", "8BAR"};
  if (s.sync) return (void)sniprintf(b, cap, "%s", k[in(s.rate, kDivs)]);
  const int c = (int)(modsvc::rate_hz(in(s.rate, kFreeRates)) * 100.0f + 0.5f);
  if (c >= 1000) sniprintf(b, cap, "%dHZ", (c + 50) / 100);
  else sniprintf(b, cap, "%d.%02dHZ", c / 100, c % 100);
}
const char* target_label(int t) {
  static const char* const kTrack[req::kTracks] = {"BD", "SD", "RS", "CP", "BT", "LT", "MT", "HT", "CH", "OH", "CY", "CB"};
  static char b[8];
  if (is_voice(t)) return kTrack[track_of_voice(t - kTVoice)];
  const mod::Tid x = lfo_tid(t, 0);
  if (!x) return "OFF";
  modsvc::Text o(b, sizeof b);
  modsvc::prefix_name(x, o);
  return b;
}
const char* param_name(int t, int p, char* b, int cap) {
  b[0] = 0;
  if (const mod::Tid x = lfo_tid(t, p)) return mod::param_label(x, b, cap);
  sniprintf(b, cap, "-");
  return b;
}

// ---- TGT and PAR: OFF, the eight voices in their tracks' order, then the others by number
bool target_step(Settings* s, int d) {
  int at = is_voice(s->target) ? kTVoice + voice_rank(s->target - kTVoice) : s->target;
  const int was = at, dir = d < 0 ? -1 : 1;
  for (int n = d < 0 ? -d : d; n > 0; --n) {
    int to = at + dir;
    while (to > 0 && to < kTRt && !it->offers(lfo_tid(to, 0))) to += dir;
    if (to < 0 || to >= kTRt) break;
    at = to;
  }
  if (at == was) return false;
  int t = at;
  for (int v = 0; is_voice(at) && v < 8; ++v)
    if (kTVoice + voice_rank(v) == at) t = kTVoice + v;
  s->target = (uint8_t)t, s->param = 0;
  if (is_voice(t)) {                             // P2 where the machine has one, else its first
    const uint32_t used = it->voice_used(t - kTVoice);
    s->param = (uint8_t)(used >> 1 & 1 ? 1 : nth_param(used, 0));
  }
  return true;
}
void param_step(Settings* s, int d) {
  if (!s->target) return;
  if (!is_voice(s->target)) {
    s->param = (uint8_t)in(s->param + d, modsvc::Lfos::params(mod::kind_of(lfo_tid(s->target, 0))));
    return;
  }
  const uint32_t used = it->voice_used(s->target - kTVoice) | 1u << (s->param & 15);   // (the one it has, used or not)
  const int n = __builtin_popcount(used), at = __builtin_popcount(used & ((1u << (s->param & 15)) - 1));
  s->param = (uint8_t)nth_param(used, in(at + d, n));
}
}  // namespace lfo

namespace mod {
bool valid(Tid t) { return modsvc::valid(t); }
bool is_offset(Kind k) { return modsvc::knob_offset(k); }
bool rytm_word(Tid t, int* track, int* word) { return modsvc::rytm_word(t, track, word); }
Range range(Tid t) {
  const modsvc::Span r = modsvc::range(t);
  return {r.lo, r.hi, kCont};
}
const char* name(Tid t, char* b, int cap) {
  modsvc::Text o(b, cap);
  modsvc::name(t, o);
  return b;
}
const char* param_label(Tid t, char* b, int cap) {
  modsvc::Text o(b, cap);
  if (!modsvc::valid(t)) return b;
  if (kind_of(t) != kV) return it->rytm.param_label(t, o), b;
  if (it->voice_plays(index_of(t)) && it->voice_used(index_of(t)) >> param_of(t) & 1) it->voice_name(index_of(t), param_of(t), b, cap < 5 ? cap : 5);
  else o.c('-');
  return b;
}
const char* label(Tid t, char* b, int cap) {     // "V3:HRM"
  modsvc::Text o(b, cap);
  if (!modsvc::valid(t)) return b;
  char p[8];
  modsvc::prefix_name(t, o), o.c(':').s(param_label(t, p, sizeof p));
  return b;
}
float base(Tid t) { return it->base(t); }
void manual_knob(Tid t) {                        // (a target whose knob is its base: that plays while the edit is held)
  if (Ent* x = it->at[t] ? &it->e[it->at[t] - 1] : nullptr; x && x->morph) x->held = true;
}
bool rp_on() { return it->rytm.on; }
bool rp_word_active(int track, int word) { return it->rytm.active(track, word); }
}  // namespace mod

namespace scene {
namespace {
void did(bool changed) { it->scene_dirty |= changed; }
}  // namespace
const State& state() { return it->sc; }
bool lock(int n, mod::Tid t, uint16_t v) {       // (its value again is no edit)
  const int i = State::ok(n) ? State::find(it->sc.s[n], t) : -1;
  if (i >= 0 && it->sc.s[n].l[i].v == v) return true;
  const bool ok = it->sc.lock(n, t, v);
  return did(ok), ok;
}
bool unlock(int n, mod::Tid t) {
  const bool ok = it->sc.unlock(n, t);
  return did(ok), ok;
}
void clear(int n) { did(it->sc.clear(n)); }
void set_ab(int a, int b) { did(it->sc.set_ab(a, b)); }
void set_sel(int n) { did(it->sc.select(n)); }
void set_fader(uint16_t v, int source) { it->moved(it->sc.move(v, source, modsvc::kSmoothMs, now_ms())); }
int fader_played() { return it->sc.played; }
int fader_source() { return it->sc.src; }
QpView qperf_view() { return it->sc.qv; }
int qp_mode() { return it->sc.qp_mode; }
bool qp_wants_knob() { return it->sc.qp_mode != modsvc::kQpOff; }
int rytm_kit() { return it->kit; }
int kit_note(uint32_t now) { return it->kit_ms && it->kit >= 0 && now - it->kit_ms < 2000 ? it->kit : -1; }
bool locked() { return it->scene_locked; }
}  // namespace scene

namespace ui {
int remote_lfo_track(uint32_t* gen) {
  if (gen) *gen = it->selections;
  return it->selected;
}
int remote_selected_track(uint32_t* gen) { return remote_lfo_track(gen); }
int remote_track_voice(int t) { return kTrackVoice[t]; }
int remote_track_machine(int t) {                // whether one of Sidecar's plays it: 0x7F none, as upstream's voice byte
  for (const Group& x : it->g[t])
    if (x.first >= 0) return 0;
  return it->midi_tracks >> t & 1 ? 0 : 0x7F;
}
int out_route(int v) {                           // TRACK OUT's fourth parameter, 1 + the route
  for (int t = 0; t < kTracks; ++t)
    if (const int r = kTrackVoice[t] == v && it->fx.out[t] >= 0 ? exb_param_value(it->fx.out[t], 3) : -1; r > 0) return r - 1;
  return 0;
}
int remote_voice_machine(int) { return -1; }     // (../../upstream/core/ui/page_lfo.cpp's own labels are not used)
}  // namespace ui
}  // namespace core
