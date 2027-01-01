// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/voice.cpp - the tracks' render instances, for the sequencer, the arpeggiator and the pads: what upstream
// core/inst.cpp (sidecar-firmware ace19d7) does with a pool of engines inside the audio program. Here a track's
// instances are part 0 of the mod's request 0..11, the track's number, one voice each, and a note is a TRIG sent for its
// own frame.
//
// A poly config (seq.h PolyCfg) resolves as upstream's (inst_alloc.cpp, unchanged), then to at most the instances the box
// granted. The machines with a note pool of their own upstream (6-OP FM, WAVETABLE ...) are allocated the same way: their
// services are one voice an instance too. Only CHOP plays its notes on one instance: its slices choke each other there.
// UNISON plays a note on that many instances of PLAITS, DAISYSP or JUNO, each told its detune and side before the trig
// (../common/svc.h Stack), and that it is one of several, so that the track's notes are turned down and limited together
// (Together there). The machines with a pool are told how loud upstream has such a note (Gain there). Lane l's are first +
// l x unison onwards. A track on the MIDI machine has no instances: its notes are midi.cpp's.
#include <math.h>
#include <string.h>

#include "exb.h"
#include "inst.h"
#include "nmach.h"
#include "play.h"
#include "svc.h"
#include "ui/remote.h"
#include "voices.h"

extern "C" void* memset(void*, int, size_t);

namespace core {
V v[kVoices];

namespace {
constexpr int kTracks = seq::kRytmTracks;
constexpr int kLane = 17;                // CHOP's LANE: on for a trig whose note is the slice
constexpr int kChd = 12;                 // P13 of 6-OP FM, MULTISAMPLE and GRANULAR: their services play a trig's chord themselves
constexpr uint32_t kTailMs = 10000;      // a released note may still sound this long (upstream frees a drone's then too)
struct Tk {
  int vb;                                // the 33's byte, -1 not reported
  int first, count;                      // its instances now
  int lanes;                             // the notes at once as last resolved; 1: `mono` is the note
  int unison;                            // the instances a note, as last resolved
  int mono;                              // -1 none
  uint16_t stack[inst::kMaxInst][svc::kStackParams];   // what each was told, FFFF not known (one kept in a new grant has its old values)
  inst::Alloc a;
  uint32_t off_ms[inst::kMaxInst];       // when the lane's note ended
  uint32_t last_ms;                      // the last note on or off, 0 none yet
  uint16_t locked;
  uint16_t val[16];                      // the locked values
  uint32_t slices[4];                    // CHOP: the notes held, a bit each. Its one instance plays them together
  bool chd_off;                          // CHD locked at OFF in its instances: the notes come one by one
  int64_t chd_at;                        // the frame of the last note that is for
};
Tk tk[kTracks];
int8_t on_voice[kVoices];                // the track whose notes voice vi plays, -1 none
int64_t frame = 0;

int delay() {
  int64_t d = frame - stream_next();
  return d > 0 ? (int)d : 0;
}
void send(int inst, int type, int a, int b) { exb_send(inst, type, a, b, nullptr, 0, delay()); }
// Parameter k's lock as it is now, to every instance of the track: a sounding note follows a lock, as upstream. The
// runtime keeps it in force (decided 2026-12-21): a knob turned under it is heard when it ends.
void lock_now(int r, int k) {
  const Tk& t = tk[r];
  int value = k == kChd && t.chd_off ? 0 : t.locked >> k & 1 ? t.val[k] : EXB_UNLOCK;
  for (int i = 0; i < t.count; ++i) exb_lock(t.first + i, k, value, delay());
}
// What an instance is told of its next note: a Stack's three on PLAITS, DAISYSP and JUNO, a NOTE GAIN on the machines with a
// pool. Plain: as the Rytm's own trigs play.
struct Told {
  int first, n;                          // the parameters' numbers, which are other knobs on other machines
  uint16_t plain[svc::kStackParams];
};
Told told(int r) {
  switch (ui::remote_track_machine(r)) {
    case kPlaits: case kJuno: case kDaisy: return {svc::kStackParam, svc::kStackParams, {8192, 8192, 0}};
    case kFm: case kMultiMachine: return {17, 1, {16383}};
    case kWaveMachine: case kGranMachine: return {18, 1, {16383}};
    default: return {0, 0, {}};
  }
}
void tell_note(int r, int i, const uint16_t* want) {   // for instance i's next trig
  Tk& t = tk[r];
  const Told p = told(r);
  if (!want) want = p.plain;
  for (int k = 0; i < t.count && k < p.n; ++k)
    if (t.stack[i][k] != want[k] && !exb_send(t.first + i, EXB_EV_PARAM, p.first + k, want[k], nullptr, 0, delay()))
      t.stack[i][k] = want[k];
}
void note_to(const Tk& t, int lane, int type, int note, int vel) {   // to every instance of the lane's stack
  for (int k = 0; k < t.unison; ++k) send(t.first + lane * t.unison + k, type, note, vel);
}
void release_track(int r) {
  Tk& t = tk[r];
  if (midi::on(r)) return midi::trig_off(r, frame), midi::play_off(r, -1, frame);
  if (t.mono >= 0) note_to(t, 0, EXB_EV_RELEASE, t.mono, 0), t.mono = -1, t.last_ms = now_ms();
  for (int n = 0; n < 128; ++n)
    if (t.slices[n >> 5] >> (n & 31) & 1) send(t.first, EXB_EV_RELEASE, n, 0), t.last_ms = now_ms();
  memset(t.slices, 0, sizeof t.slices);
  for (int l = 0; l < t.a.lanes; ++l)
    if (t.a.lane[l].held) {
      note_to(t, l, EXB_EV_RELEASE, t.a.lane[l].note, 0);
      t.a.lane[l].held = false, t.off_ms[l] = t.last_ms = now_ms();
    }
}
void look(int r) {                       // the instances granted now
  Tk& t = tk[r];
  int first = -1, count = 0;
  if (exb_part(kRequest0 + r, 0, &first, &count) || count < 0) first = -1, count = 0;
  if (first == t.first && count == t.count) return;
  t.first = first, t.count = count;      // (instances that went took their notes and locks along)
  t.mono = -1, t.lanes = 0, t.unison = 1, inst::reset(t.a, 1);
  memset(t.stack, 0xFF, sizeof t.stack);
  memset(t.slices, 0, sizeof t.slices);
  for (int k = 0; k < 16; ++k)
    if (t.locked >> k & 1 || (k == kChd && t.chd_off)) lock_now(r, k);
}
// The effects a step may lock: send FX 1 and 2, the user plugins that play in their place, each track's INSERT. What is
// wanted is the send FX's or the voice's; an instance is told where it has something else, so one granted later, or a
// track that moves to another voice, gets what holds now.
constexpr int kTold = 8;
struct Fx {
  int inst;                              // -1 none
  int8_t told[kTold];                    // the values locked in it, -1 none
};
Fx send_fx[2], plugin[2], insert[kTracks];
int8_t fx_want[8], ins_want[kVoices][8];
template <class P>                       // P(j): parameter j's number there. by: a step of the knob is 1 << by of it
void settle(Fx& f, const int8_t* want, int n, int by, P at) {
  for (int j = 0; j < n && f.inst >= 0; ++j) {
    const int8_t x = want ? want[j] : -1;
    if (x != f.told[j] && !exb_lock(f.inst, at(j), x < 0 ? EXB_UNLOCK : x << by, delay())) f.told[j] = x;
  }
}
void settle_send(int s) {
  settle(send_fx[s], fx_want + 4 * s, 4, 0, [](int j) { return 2 + j; });
  settle(plugin[s], fx_want + 4 * s, 4, 7, [](int j) { return j; });
}
void settle_insert(int r) {              // (../fx/chain.h's numbers)
  const int vi = ui::remote_track_voice(r);
  settle(insert[r], vi < 0 ? nullptr : ins_want[vi], 8, 0, [](int j) { return (j >> 2) * 6 + 1 + (j & 3); });
}
void look_fx(Fx& f, int request) {
  int first = -1, count = 0;
  if (exb_part(request, 0, &first, &count) || count < 1) first = -1;
  if (first != f.inst) f.inst = first, memset(f.told, -1, sizeof f.told);   // (an instance that went took its locks along)
}
void chord_words_off(int r, bool off) {  // notes the sequencer, the arpeggiator or the pads chose: CHD adds none
  Tk& t = tk[r];
  int m = ui::remote_track_machine(r);
  if (off == t.chd_off || (m != kFm && m != kMultiMachine && m != kGranMachine)) return;
  t.chd_off = off;
  lock_now(r, kChd);
}
}  // namespace

namespace ui {
int remote_track_voice(int r) { return r < 0 || r >= kTracks || tk[r].vb < 0 || tk[r].vb == 0x7F ? -1 : tk[r].vb & 7; }
int remote_track_machine(int r) {
  return r < 0 || r >= kTracks || tk[r].vb < 0 ? -1 : tk[r].vb == 0x7F ? 0x7F : machine_of((uint8_t)tk[r].vb);
}
bool remote_track_smpl(int r) {   // the 33 has one byte for DSP SAMPLE and SAMPLER: their services name P12 differently
  struct exb_param p;
  return remote_track_machine(r) == kDspSample && tk[r].count > 0 && exb_param_info(tk[r].first, 11, &p) == 0 && !memcmp(p.name, "PLAY", 5);
}
int remote_track_param(int r, int k) {
  int x = voice::held(r, k);
  return x < 0 ? 64 : x >> 7;
}
}  // namespace ui

namespace nm {
int of(int vi) {
  for (int r = 0; r < kTracks; ++r) {
    int m = ui::remote_track_voice(r) == vi ? ui::remote_track_machine(r) : 0;
    if (m == kMultiMachine || m == kWaveMachine || m == kGranMachine || m == kMidiMachine) return m;
  }
  return 0;
}
}  // namespace nm

namespace voice {
void reset() {
  memset(tk, 0, sizeof tk), memset(v, 0, sizeof v), memset(on_voice, -1, sizeof on_voice);
  for (Tk& t : tk) {
    t.vb = t.first = t.mono = -1, t.unison = 1, inst::reset(t.a, 1);
    memset(t.stack, 0xFF, sizeof t.stack);
  }
  memset(send_fx, -1, sizeof send_fx), memset(plugin, -1, sizeof plugin), memset(insert, -1, sizeof insert);
  memset(fx_want, -1, sizeof fx_want), memset(ins_want, -1, sizeof ins_want);
  frame = 0;
}
void at(int64_t f) { frame = f; }
void grants() {
  for (int r = 0; r < kTracks; ++r) look(r), look_fx(insert[r], req::kInsert + r), settle_insert(r);
  for (int s = 0; s < 2; ++s) look_fx(send_fx[s], req::kSendFx + s), look_fx(plugin[s], req::kSendFxUser + s), settle_send(s);
}
void machines(const uint8_t* b, int n) {
  int mi = n >= kTracks + 2 ? b[kTracks] << 7 | b[kTracks + 1] : 0;   // the tracks on the MIDI machine: no byte is left for it
  for (int r = 0; r < kTracks && r < n; ++r) {
    int vb = mi >> r & 1 ? kMidiMachine | (b[r] & 7) : b[r];
    if (tk[r].vb == vb) continue;
    int vi = ui::remote_track_voice(r);
    bool was = midi::on(r), plays = vi >= 0 && on_voice[vi] == r;
    if (!was || plays) release_track(r);
    if (tk[r].chd_off) tk[r].chd_off = false, lock_now(r, kChd);
    if (plays && (was || mi >> r & 1)) on_voice[vi] = -1;
    tk[r].vb = vb, memset(tk[r].stack, 0xFF, sizeof tk[r].stack);
    midi::machine(r, mi >> r & 1, vb & 7);
    if (was) {                           // the voice's last track on the machine: its words are forgotten
      bool any = false;
      for (int k = 0; k < kTracks; ++k) any |= midi::on(k) && ui::remote_track_voice(k) == vi;
      if (!any) midi::leave(vi);
    }
  }
  for (V& x : v) x = V{};
  for (int r = 0; r < kTracks; ++r)
    if (int vi = ui::remote_track_voice(r); vi >= 0 && ui::remote_track_machine(r) == kFm) v[vi].fm = true;
  grants();
  arp::machines();
}
void track(int vi, int r) {
  if (vi < 0 || vi >= kVoices || r < 0 || r >= kTracks || on_voice[vi] == r) return;
  int was = on_voice[vi];
  bool both = midi::on(was) && midi::on(r);             // (upstream's machine is the voice's: its notes stay)
  if (was >= 0 && !both) release_track(was);            // one voice of the Rytm's plays one of its tracks at a time
  if (midi::on(was) && !both) midi::leave(vi);
  on_voice[vi] = (int8_t)r;
}
int on(int vi) { return on_voice[vi & 7]; }
int part(int r, int* first) { return *first = tk[r].first, tk[r].count; }
int sounds(int r) {                      // (its tails are not known here)
  const Tk& t = tk[r];
  if (t.mono >= 0) return t.unison;
  int n = 0;
  for (int l = 0; l < t.a.lanes; ++l) n += t.a.lane[l].held;
  return n * t.unison;
}
int held(int r, int k) { return midi::on(r) ? midi::word(r, k) : r >= 0 && r < kTracks && tk[r].count > 0 ? exb_param_value(tk[r].first, k) : -1; }
int playing(int r, int k) { return r >= 0 && r < kTracks && tk[r].locked >> k & 1 ? tk[r].val[k] : held(r, k); }
void lock(int r, uint16_t mask, const uint16_t* val) {
  Tk& t = tk[r];
  uint16_t was = t.locked, any = (uint16_t)(mask | was);
  t.locked = mask;
  if (midi::on(r)) {
    for (int k = 0; k < 16; ++k)
      if (mask >> k & 1) t.val[k] = val[k];
    if (any) midi::lock(r, mask, t.val, frame);
    return;
  }
  for (int k = 0; any && k < 16; ++k) {
    if (!(any >> k & 1)) continue;
    bool now = mask >> k & 1;
    if (now && was >> k & 1 && t.val[k] == val[k]) continue;
    if (now) t.val[k] = val[k];
    if (k != kChd || !t.chd_off) lock_now(r, k);
  }
}
void fx_lock(int j, int value) { fx_want[j] = (int8_t)value, settle_send(j / 4); }
void insert_lock(int vi, int j, int value) {
  ins_want[vi][j] = (int8_t)value;
  for (int r = 0; r < kTracks; ++r)
    if (ui::remote_track_voice(r) == vi) settle_insert(r);
}
void trig(int r, int note, int vel) {
  Tk& t = tk[r];
  if (midi::on(r)) return track(t.vb & 7, r), midi::trig(r, note, vel, frame);
  if (t.count <= 0) return;
  track(t.vb & 7, r);
  chord_words_off(r, false);
  if (t.lanes > 1 || t.unison > 1) release_track(r);
  tell_note(r, 0, nullptr);
  t.lanes = t.unison = 1, t.mono = note, t.last_ms = now_ms();
  send(t.first, EXB_EV_TRIG, note, vel);
}
void trig_off(int r) {
  if (midi::on(r)) return midi::trig_off(r, frame);   // (the sequencer's and the pads' notes have their own ends)
  release_track(r);
}
void own_trigs(int r) {
  Tk& t = tk[r];
  const Told p = told(r);
  if (!t.chd_off && (t.count <= 0 || !memcmp(t.stack[0], p.plain, p.n * sizeof *p.plain))) return;
  const int64_t was = frame;
  frame = tk[r].chd_at;                  // not before that note, which may still be ahead
  chord_words_off(r, false);
  tell_note(r, 0, nullptr);              // (what sounds keeps its own)
  frame = was;
}
bool busy(int vi, uint32_t ms) {
  int r = vi >= 0 && vi < kVoices ? on_voice[vi] : -1;
  if (r >= 0 && midi::on(r)) return midi::sounding(vi);
  if (r < 0 || !tk[r].last_ms) return false;
  const uint32_t* s = tk[r].slices;
  bool held = tk[r].mono >= 0 || s[0] || s[1] || s[2] || s[3];
  for (int l = 0; l < tk[r].a.lanes; ++l) held |= tk[r].a.lane[l].held;
  return held || ms - tk[r].last_ms < kTailMs;
}
void release_all() {
  for (int r = 0; r < kTracks; ++r) release_track(r);
}
}  // namespace voice

namespace inst {
bool seq_on(int vi, int note, int vel, const seq::PolyCfg& cfg) {
  return arp::seq_on(vi, note, vel, cfg) || play_on(vi, note, vel, cfg);
}
void seq_off(int vi, int note) {
  if (!arp::seq_off(vi, note)) play_off(vi, note);
}
bool play_on(int vi, int note, int vel, const seq::PolyCfg& cfg, bool lane) {
  int r = vi >= 0 && vi < kVoices ? on_voice[vi] : -1;
  if (r < 0 || r >= kTracks || note < 0 || note > 127) return false;
  if (midi::on(r)) return midi::play_on(r, note, vel, cfg, frame);
  Tk& t = tk[r];
  int m = ui::remote_track_machine(r);
  if (t.count <= 0 || m < 0 || m == 0x7F) return false;
  const Decl* d = builtin(m);
  if (!d) return false;
  if (m == kChopMachine) {               // MONO and POLY are its slices' own, and which slice a note is, LANE's
    const uint32_t ms = now_ms(), bit = 1u << (note & 31);
    uint32_t& held = t.slices[note >> 5];
    if (t.mono >= 0) release_track(r);   // (a trig's)
    if (held & bit) send(t.first, EXB_EV_RELEASE, note, 0);
    t.lanes = t.unison = 1, held |= bit, t.last_ms = ms ? ms : 1;
    if (lane) exb_lock(t.first, kLane, 16383, delay());
    send(t.first, EXB_EV_TRIG, note, vel < 1 ? 1 : vel);
    if (lane) exb_lock(t.first, kLane, EXB_UNLOCK, delay());   // the Rytm's own trigs reach it without Play
    return true;
  }
  const Resolved want = resolve(cfg, *d);
  int unison = want.unison, lanes = want.lanes;
  if (unison * lanes > t.count) {        // fewer granted: resolve's own cut, the stack before the notes
    if (unison > t.count) unison = t.count;
    lanes = t.count / unison;
  }
  chord_words_off(r, true), t.chd_at = frame;
  if (lanes != t.lanes || unison != t.unison) {                // (re)configured: a fresh set
    release_track(r);
    t.lanes = lanes, t.unison = unison, t.mono = -1;
    uint32_t steals = t.a.steals;
    reset(t.a, lanes);
    t.a.steals = steals;
  }
  int play = d->pitch == kPitchNone ? 60 : note;
  uint32_t ms = now_ms();
  t.last_ms = ms ? ms : 1;
  if (vel < 1) vel = 1;
  auto start = [&](int l) {
    for (int k = 0; k < unison; ++k) {
      float cents, pan;
      unison_offset(cfg, unison, k, &cents, &pan);
      // a pool's: poly.cpp seq_on has 0.5 on 6-OP FM, live_start and the note machines' live_on 0.6
      const int at[3] = {d->own_pool ? (m == kFm && lane ? 8192 : 9830) : 8192 + (int)roundf(cents * 81.92f),
                         8192 + (int)roundf(pan * 8192.0f), unison * lanes > 1 ? 16383 : 0};
      uint16_t v[3];
      for (int j = 0; j < 3; ++j) v[j] = (uint16_t)(at[j] > 16383 ? 16383 : at[j]);
      tell_note(r, l * unison + k, v);
    }
    note_to(t, l, EXB_EV_TRIG, play, vel);
  };
  if (lanes == 1) {                      // mono: a new note retriggers it (the old one choked)
    if (t.mono >= 0 && t.mono != note) ++t.a.steals;
    t.mono = note;
    start(0);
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
  int l = note_on(t.a, cfg, note, &stole);
  if (held[l]) note_to(t, l, EXB_EV_RELEASE, was[l], 0);
  start(l);
  return true;
}
bool resolve_for(int vi, const seq::PolyCfg& cfg, Resolved* r, int* machine) {
  for (int t = 0; t < kTracks; ++t) {
    if (vi < 0 || ui::remote_track_voice(t) != vi) continue;
    const Decl* d = builtin(ui::remote_track_machine(t));
    if (!d) return false;
    *r = resolve(cfg, *d), *machine = ui::remote_track_machine(t);
    if (d->own_pool && !cfg.voices) r->clamped = false;
    return true;
  }
  return false;
}
void play_off(int vi, int note) {
  int r = vi >= 0 && vi < kVoices ? on_voice[vi] : -1;
  if (r < 0) return;
  if (midi::on(r)) return midi::play_off(r, note, frame);
  Tk& t = tk[r];
  if (note < 0) return release_track(r);
  uint32_t ms = now_ms();
  if (uint32_t bit = 1u << (note & 31); note < 128 && t.slices[note >> 5] & bit) {
    t.slices[note >> 5] &= ~bit;
    send(t.first, EXB_EV_RELEASE, note, 0), t.last_ms = ms ? ms : 1;
    return;
  }
  if (t.lanes == 1) {
    if (t.mono == note) note_to(t, 0, EXB_EV_RELEASE, note, 0), t.mono = -1, t.last_ms = ms ? ms : 1;
    return;
  }
  int l = note_off(t.a, note);
  if (l < 0) return;
  note_to(t, l, EXB_EV_RELEASE, note, 0);
  t.off_ms[l] = ms, t.last_ms = ms ? ms : 1;
}
}  // namespace inst
}  // namespace core
