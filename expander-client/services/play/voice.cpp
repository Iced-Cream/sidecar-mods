// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/voice.cpp - the tracks' render instances, for the sequencer, the arpeggiator and the pads: what upstream
// core/inst.cpp (sidecar-firmware ace19d7) does with a pool of engines inside the audio program. Here a track's
// instances are part 0 of the mod's request 16 + track, one voice each, and a note is a TRIG sent for its own frame.
//
// A poly config (seq.h PolyCfg) resolves as upstream's (inst_alloc.cpp, unchanged), then to at most the instances the box
// granted. The machines with a note pool of their own upstream (6-OP FM, WAVETABLE ...) are allocated the same way: their
// services are one voice an instance too. UNISON plays one instance a note: the services take no detune or pan yet.
#include "exb.h"
#include "inst.h"
#include "nmach.h"
#include "play.h"
#include "ui/remote.h"
#include "voices.h"

extern "C" void* memset(void*, int, size_t);

namespace core {
V v[kVoices];

namespace {
constexpr int kTracks = seq::kRytmTracks;
constexpr int kChd = 12;                 // 6-OP FM's P13: its service plays a trig's chord itself
constexpr uint32_t kTailMs = 10000;      // a released note may still sound this long (upstream frees a drone's then too)
struct Tk {
  int vb;                                // the 33's byte, -1 not reported
  int first, count;                      // its instances now
  int lanes;                             // the notes at once as last resolved; 1: `mono` is the note
  int mono;                              // -1 none
  inst::Alloc a;
  uint32_t off_ms[inst::kMaxInst];       // when the lane's note ended
  uint32_t last_ms;                      // the last note on or off, 0 none yet
  uint16_t locked;
  uint16_t val[16];                      // the locked values
  int16_t base[16];                      // the box's value when the lock was last sent
  bool chd_off;                          // CHD held at OFF in its instances: the notes come one by one
  int16_t chd_base;
};
Tk tk[kTracks];
int8_t on_voice[kVoices];                // the track whose notes voice vi plays, -1 none
int64_t frame = 0;

void send(int inst, int type, int a, int b) {
  int64_t d = frame - stream_next();
  exb_send(inst, type, a, b, nullptr, 0, d > 0 ? (int)d : 0);
}
void param(int r, int k, int value) {    // to every instance of the track: a sounding note follows a lock, as upstream
  for (int i = 0; i < tk[r].count; ++i) send(tk[r].first + i, EXB_EV_PARAM, k, value);
}
void release_track(int r) {
  Tk& t = tk[r];
  if (t.mono >= 0) send(t.first, EXB_EV_RELEASE, t.mono, 0), t.mono = -1, t.last_ms = now_ms();
  for (int l = 0; l < t.a.lanes; ++l)
    if (t.a.lane[l].held) {
      send(t.first + l, EXB_EV_RELEASE, t.a.lane[l].note, 0);
      t.a.lane[l].held = false, t.off_ms[l] = t.last_ms = now_ms();
    }
}
void look(int r) {                       // the instances granted now
  Tk& t = tk[r];
  int first = -1, count = 0;
  if (exb_part(kRequest0 + r, 0, &first, &count) || count < 0) first = -1, count = 0;
  if (first == t.first && count == t.count) return;
  t.first = first, t.count = count;      // (instances that went took their notes along)
  t.mono = -1, t.lanes = 0, inst::reset(t.a, 1);
  if (t.locked)
    for (int k = 0; k < 16; ++k)
      if (t.locked >> k & 1) param(r, k, t.val[k]);
  t.chd_off = false;
}
void chord_words_off(int r, bool off) {  // notes the sequencer, the arpeggiator or the pads chose: FM's CHD adds none
  Tk& t = tk[r];
  if (t.vb < 0 || machine_of((uint8_t)t.vb) != kFm || off == t.chd_off) return;
  t.chd_off = off, t.chd_base = (int16_t)voice::held(r, kChd);
  param(r, kChd, off ? 0 : t.locked >> kChd & 1 ? t.val[kChd] : t.chd_base < 0 ? 0 : t.chd_base);
}
}  // namespace

namespace ui {
int remote_track_voice(int r) { return r < 0 || r >= kTracks || tk[r].vb < 0 || tk[r].vb == 0x7F ? -1 : tk[r].vb & 7; }
int remote_track_machine(int r) {
  return r < 0 || r >= kTracks || tk[r].vb < 0 ? -1 : tk[r].vb == 0x7F ? 0x7F : machine_of((uint8_t)tk[r].vb);
}
}  // namespace ui

namespace nm {
int of(int vi) {
  for (int r = 0; r < kTracks; ++r) {
    int m = ui::remote_track_voice(r) == vi ? ui::remote_track_machine(r) : 0;
    if (m == kMultiMachine || m == kWaveMachine || m == kGranMachine) return m;
  }
  return 0;
}
}  // namespace nm

namespace voice {
void reset() {
  memset(tk, 0, sizeof tk), memset(v, 0, sizeof v), memset(on_voice, -1, sizeof on_voice);
  for (Tk& t : tk) t.vb = t.first = t.mono = -1, inst::reset(t.a, 1);
  frame = 0;
}
void at(int64_t f) { frame = f; }
void grants() {
  for (int r = 0; r < kTracks; ++r) look(r);
}
void machines(const uint8_t* b, int n) {
  for (int r = 0; r < kTracks && r < n; ++r) {
    if (tk[r].vb == b[r]) continue;
    release_track(r);
    tk[r].vb = b[r], tk[r].chd_off = false;
  }
  for (V& x : v) x = V{};
  for (int r = 0; r < kTracks; ++r)
    if (int vi = ui::remote_track_voice(r); vi >= 0 && ui::remote_track_machine(r) == kFm) v[vi].fm = true;
  grants();
  arp::machines();
}
void track(int vi, int r) {
  if (vi < 0 || vi >= kVoices || r < 0 || r >= kTracks || on_voice[vi] == r) return;
  if (on_voice[vi] >= 0) release_track(on_voice[vi]);   // one voice of the Rytm's plays one of its tracks at a time
  on_voice[vi] = (int8_t)r;
}
int part(int r, int* first) { return *first = tk[r].first, tk[r].count; }
int held(int r, int k) { return r >= 0 && r < kTracks && tk[r].count > 0 ? exb_param_value(tk[r].first, k) : -1; }
int playing(int r, int k) { return r >= 0 && r < kTracks && tk[r].locked >> k & 1 ? tk[r].val[k] : held(r, k); }
// TEMPORARY (decided 2026-12-21): the runtime will keep step locks itself, between the base and the modulation, and Play
// will only say lock and unlock. Until it has that call, a lock is a PARAM and its end the box's value again, and
// poll_locks sends the lock again when a knob moved under it. lock(), poll_locks(), playing() and Tk's base, val and
// chd_base are all there is of it.
void lock(int r, uint16_t mask, const uint16_t* val) {
  Tk& t = tk[r];
  uint16_t any = (uint16_t)(mask | t.locked);
  for (int k = 0; any && k < 16; ++k) {
    if (!(any >> k & 1)) continue;
    bool was = t.locked >> k & 1, now = mask >> k & 1;
    if (now && was && t.val[k] == val[k]) continue;
    int h = held(r, k);
    if (now) t.val[k] = val[k], t.base[k] = (int16_t)h;
    if (k == kChd && t.chd_off) continue;
    if (now) param(r, k, val[k]);
    else if (h >= 0) param(r, k, h);
  }
  t.locked = mask;
}
void poll_locks() {
  for (int r = 0; r < kTracks; ++r) {
    Tk& t = tk[r];
    if (!t.locked && !t.chd_off) continue;
    for (int k = 0; k < 16; ++k) {
      bool chd = k == kChd && t.chd_off;
      if (!chd && !(t.locked >> k & 1)) continue;
      int h = held(r, k);
      int16_t& was = chd ? t.chd_base : t.base[k];
      if (h == was) continue;
      was = (int16_t)h;
      param(r, k, chd ? 0 : t.val[k]);
    }
  }
}
void trig(int r, int note, int vel) {
  Tk& t = tk[r];
  if (t.count <= 0) return;
  track(t.vb & 7, r);
  chord_words_off(r, false);
  if (t.lanes > 1) release_track(r);
  t.lanes = 1, t.mono = note, t.last_ms = now_ms();
  send(t.first, EXB_EV_TRIG, note, vel);
}
void trig_off(int r) { release_track(r); }
bool busy(int vi, uint32_t ms) {
  int r = vi >= 0 && vi < kVoices ? on_voice[vi] : -1;
  if (r < 0 || !tk[r].last_ms) return false;
  bool held = tk[r].mono >= 0;
  for (int l = 0; l < tk[r].a.lanes; ++l) held |= tk[r].a.lane[l].held;
  return held || ms - tk[r].last_ms < kTailMs;
}
void release_all() {
  for (int r = 0; r < kTracks; ++r) release_track(r);
}
bool watch() {
  for (const Tk& t : tk)
    if (t.locked || t.chd_off) return true;
  return false;
}
}  // namespace voice

namespace inst {
bool seq_on(int vi, int note, int vel, const seq::PolyCfg& cfg) {
  return arp::seq_on(vi, note, vel, cfg) || play_on(vi, note, vel, cfg);
}
void seq_off(int vi, int note) {
  if (!arp::seq_off(vi, note)) play_off(vi, note);
}
bool play_on(int vi, int note, int vel, const seq::PolyCfg& cfg) {
  int r = vi >= 0 && vi < kVoices ? on_voice[vi] : -1;
  if (r < 0 || r >= kTracks || note < 0 || note > 127) return false;
  Tk& t = tk[r];
  int m = ui::remote_track_machine(r);
  if (t.count <= 0 || m < 0 || m == 0x7F) return false;
  const Decl* d = builtin(m);
  if (!d) return false;
  seq::PolyCfg one = cfg;
  one.unison = 0;
  int lanes = resolve(one, *d).instances;
  if (lanes > t.count) lanes = t.count;
  if (lanes < 1) lanes = 1;
  chord_words_off(r, true);
  if (lanes != t.lanes) {                // (re)configured: a fresh set
    release_track(r);
    t.lanes = lanes, t.mono = -1;
    uint32_t steals = t.a.steals;
    reset(t.a, lanes);
    t.a.steals = steals;
  }
  int play = d->pitch == kPitchNone ? 60 : note;
  uint32_t ms = now_ms();
  t.last_ms = ms ? ms : 1;
  if (vel < 1) vel = 1;
  if (lanes == 1) {                      // mono: a new note retriggers it (the old one choked)
    if (t.mono >= 0 && t.mono != note) ++t.a.steals;
    t.mono = note;
    send(t.first, EXB_EV_TRIG, play, vel);
    return true;
  }
  for (int l = 0; l < lanes; ++l) {      // no word of a tail's level comes back: the longer released, the quieter
    Lane& L = t.a.lane[l];
    uint32_t age = ms - t.off_ms[l];
    L.sounding = L.held || (L.note >= 0 && age < kTailMs);
    L.level = 1.0f / (1.0f + (float)age);
  }
  int stole = 0, was[kMaxInst];
  bool held[kMaxInst];
  for (int l = 0; l < lanes; ++l) was[l] = t.a.lane[l].note, held[l] = t.a.lane[l].held;
  int l = note_on(t.a, one, note, &stole);
  if (held[l]) send(t.first + l, EXB_EV_RELEASE, was[l], 0);
  send(t.first + l, EXB_EV_TRIG, play, vel);
  return true;
}
void play_off(int vi, int note) {
  int r = vi >= 0 && vi < kVoices ? on_voice[vi] : -1;
  if (r < 0) return;
  Tk& t = tk[r];
  if (note < 0) return release_track(r);
  uint32_t ms = now_ms();
  if (t.lanes == 1) {
    if (t.mono == note) send(t.first, EXB_EV_RELEASE, note, 0), t.mono = -1, t.last_ms = ms ? ms : 1;
    return;
  }
  int l = note_off(t.a, note);
  if (l < 0) return;
  send(t.first + l, EXB_EV_RELEASE, note, 0);
  t.off_ms[l] = ms, t.last_ms = ms ? ms : 1;
}
}  // namespace inst
}  // namespace core
