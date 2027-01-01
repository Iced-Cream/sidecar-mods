// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/live.cpp - the pads' and keys' notes and the box's own trigs, for the tracks whose notes go through Play
// (a sequenced track, one with its arpeggiator on, a chord played by hand). After upstream core/poly.cpp's midi(),
// close_window() and pad_play() (sidecar-firmware ace19d7), with one large part gone: the mod says which track a note
// is for, so no MIDI channel has to be matched to a voice by its timing.
//
// Kept from upstream: the Rytm's chromatic pads are mono, and send a displaced pad's note-off right after the next
// note-on. An off within kStealMs of such an on is that, not a finger lifted: the note stays, and goes with its gesture.
// Notes started within kGestureMs of each other are one chord, written back to the Rytm for the step it recorded (28).
#include "hooks.h"
#include "inst.h"
#include "page.h"
#include "play.h"
#include "poly.h"
#include "ui/remote.h"
#include "voices.h"
#include <string.h>

namespace core {
namespace live {
namespace {
constexpr int kTracks = seq::kRytmTracks;
constexpr uint8_t kSilent = 0xFF;
struct Pads {
  uint32_t held[4], kept[4];                // notes sounding; of these, the ones whose off was the Rytm's steal
  uint32_t on_ms[128];
  uint8_t plays[128];                       // the pitch note n started (PAD OCT over it), kSilent none
  int16_t cur, prev;                        // the last note-on, the one it displaced; -1 none
  uint32_t prev_ms, last_ms, g0;            // g0: the gesture's first note-on
  uint32_t t0;                              // the chord window's start
  uint8_t since, n;                         // note-ons since the track was last silent; notes[] in the window
  uint8_t notes[poly::kMaxNotes];
  bool open;
};
Pads pads[kTracks];
struct Shown {                              // upstream's poly::View: the chord the pads play, else the last trig's root
  int root;
  poly::Chord c;
  bool live;
} shown[kTracks];
uint32_t notes_ms[kTracks];                 // a note of the track's went through here last, 0 none yet

bool bit(const uint32_t* b, int n) { return b[n >> 5] >> (n & 31) & 1; }
bool silent(const Pads& c) { return !(c.held[0] | c.held[1] | c.held[2] | c.held[3]); }
int voice_of(int r) { return ui::remote_track_voice(r); }

// track r's voice plays this note, for the pad or key `key` of the source `ch`
void sound(int r, int pitch, int vel, int ch, int key);
void hush(int r, int pitch, int ch, int key, bool keep);
// 6-OP FM and the note machines play a hand's notes together; another machine is mono under the pads unless its track
// was given voices
seq::PolyCfg live_cfg(int r) {
  seq::PolyCfg c = seq::poly_of(r);
  if (!chords(r) && seq::poly_default(c)) c.voices = 1;
  return c;
}
void sound(int r, int pitch, int vel, int ch, int key) {
  const int vi = voice_of(r);
  voice::at(stream_next());
  voice::track(vi, r);
  if (!arp::live_on(vi, pitch, vel, ch, key)) {
    if (midi::on(r)) midi::live_on(r, pitch, vel, stream_next());
    else inst::play_on(vi, pitch, vel, live_cfg(r), false);
  }
  seq::note(vi, true, pitch, vel, r);
}
void hush(int r, int pitch, int ch, int key, bool keep) {   // keep: another key still holds that pitch
  const int vi = voice_of(r);
  if (vi < 0) return;
  voice::at(stream_next());
  if (!arp::live_off(vi, ch, key) && !keep) {
    if (midi::on(r)) midi::live_off(r, pitch, stream_next());
    else inst::play_off(vi, pitch);
  }
  seq::note(vi, false, pitch, 0, r);
}
void start(int r, int n, int vel) {
  const int pitch = n + 12 * seq::pad_oct(voice_of(r));
  Pads& c = pads[r];
  c.plays[n] = kSilent;
  if (pitch < 0 || pitch > 127) return;
  c.plays[n] = (uint8_t)pitch;
  sound(r, pitch, vel, r, n);
}
void release(int r, int n) {
  Pads& c = pads[r];
  uint32_t m = ~(1u << (n & 31));
  c.held[n >> 5] &= m, c.kept[n >> 5] &= m;
  if (c.cur == n) c.cur = -1;
  const int pitch = c.plays[n];
  if (pitch == kSilent || voice_of(r) < 0) return;
  c.plays[n] = kSilent;
  hush(r, pitch, r, n, false);
}
poly::Detected detect(int r, const uint32_t set[4], int* n) {   // the notes as the track plays them; n: how many
  const int shift = 12 * seq::pad_oct(voice_of(r));
  uint8_t ns[16];
  *n = 0;
  for (int k = 0; k < 128 && *n < 16; ++k)
    if (bit(set, k) && k + shift >= 0 && k + shift < 128) ns[(*n)++] = (uint8_t)(k + shift);
  const poly::Detected d = poly::detect(ns, *n);
  if (*n) shown[r] = {d.root, d.c, true};
  return d;
}
void write_back(int r, int root, poly::Detected d) {   // the chord, for the step the Rytm recorded
  uint8_t back[poly::kMaxNotes], msg[16];
  if (d.c.chd) d.c.voi = poly::expand(d.root, d.c, back);
  to_rytm(msg, poly::sysex_chord_write(msg, r, root, d.c));
}
void close_window(int r) {
  Pads& c = pads[r];
  c.open = false;
  const bool any = c.n > 0;                 // (else a lone note that has ended: what it showed stays)
  uint32_t set[4] = {c.held[0], c.held[1], c.held[2], c.held[3]};   // a pad that came late is the chord's while held
  for (int i = 0; i < c.n; ++i) set[c.notes[i] >> 5] |= 1u << (c.notes[i] & 31);
  c.n = 0;
  int m = ui::remote_track_machine(r), shift = 12 * seq::pad_oct(voice_of(r)), k;
  if (!any) return;
  poly::Detected d = detect(r, set, &k);
  if (m != kFm && m != kMultiMachine && m != kGranMachine) return;   // no chord words in its sound
  if (k < 2) return;
  int root = d.root;
  if (shift) root = root - shift < 36 ? 36 : root - shift > 84 ? 84 : root - shift;   // the Rytm's own octave
  write_back(r, root, d);
}

// How many instances each track plays at once (the notes, each UNISON times), for the mod's requests: a track whose notes are Play's has its poly
// config's, and the last one selected whose machine takes a hand's chords has those, as have the ones MIDI keys play by
// channel. Every other plays one: its notes
// are the Rytm's own trigs. (Upstream has its engines standing by; here an instance is asked for.)
uint8_t said[seq::kRytmTracks];
bool said_all;
int hand = -1;
uint16_t by_keys;                           // the tracks keys have played
int notes_at_once(int r, seq::PolyCfg c) {
  int m = ui::remote_track_machine(r);
  const inst::Decl* d = m < 0 || m == 0x7F || midi::on(r) ? nullptr : inst::builtin(m);
  if (m == kChopMachine) return 1;       // it plays its slices together itself
  return d ? inst::resolve(c, *d).instances : 1;
}
void say_voices() {
  int sel = page::selected_track();
  if (sel >= 0 && sel < kTracks && notes_at_once(sel, live_cfg(sel)) > 1) hand = sel;
  uint8_t m[2 + kTracks] = {kTrackVoices, 1};
  const uint16_t mine = seq::pins();
  for (int r = 0; r < kTracks; ++r) {
    int n = mine >> r & 1 ? notes_at_once(r, seq::poly_of(r)) : 1, h = r == hand || by_keys >> r & 1 ? notes_at_once(r, live_cfg(r)) : 1;
    m[2 + r] = (uint8_t)(n > h ? n : h);
  }
  if (said_all && !memcmp(said, m + 2, sizeof said)) return;
  tell(m, sizeof m);
  memcpy(said, m + 2, sizeof said), said_all = true;
}
}  // namespace

bool chords(int r) {
  const int m = ui::remote_track_machine(r);
  return m == kFm || m == kMultiMachine || m == kWaveMachine || m == kGranMachine;
}
bool together(int r) { return notes_at_once(r, live_cfg(r)) > 1; }
void key_on(int r, int note, int vel, int ch) {
  by_keys |= (uint16_t)(1u << r), notes_ms[r] = now_ms() | 1;
  sound(r, note, vel, ch, note);
}
void key_off(int r, int note, int ch, bool keep) { hush(r, note, ch, note, keep); }
void key_chord(int r, const uint8_t* notes, int n, bool write) {
  if (n < 1) return;
  const poly::Detected d = poly::detect(notes, n);
  shown[r] = {d.root, d.c, true};
  if (write) write_back(r, d.root, d);
}
void key_tracks_clear() { by_keys = 0; }

void hello() { said_all = false; }
void reset() {
  hand = -1, by_keys = 0, said_all = true;
  for (Shown& s : shown) s = {60, {0, 0, 0, 0}, false};
  memset(notes_ms, 0, sizeof notes_ms);
  memset(said, 1, sizeof said);
  memset(pads, 0, sizeof pads);
  for (Pads& c : pads) c.cur = c.prev = -1, memset(c.plays, kSilent, sizeof c.plays);
}

void written(const uint8_t* b, int) {    // <track> <step, 7F none> <status>: upstream's reply() in poly.cpp
  static const char* const kStatus[] = {"ok", "no recent step", "lock slots full", "not recording, or no chord on its machine"};
  if (b[2] > 3) return;
  if (b[1] == 0x7F) return log("chord write-back track %d: %s", b[0] + 1, kStatus[b[2]]);
  log("chord write-back track %d step %d: %s", b[0] + 1, b[1] + 1, kStatus[b[2]]);
}

void note(int r, bool on, int n, int vel) {
  if (r < 0 || r >= kTracks || n < 0 || n > 127 || voice_of(r) < 0) return;
  Pads& c = pads[r];
  uint32_t ms = now_ms();
  if (on) {
    if (silent(c) || ms - c.last_ms > poly::kGestureMs) c.g0 = ms, c.since = 0;
    c.prev = -1;
    if (c.cur >= 0 && c.cur != n && ms - c.on_ms[c.cur] <= poly::kGestureMs) c.prev = c.cur, c.prev_ms = ms;
    if (bit(c.held, n)) release(r, n);   // a pad of the chord again
    c.cur = (int16_t)n, c.on_ms[n] = c.last_ms = ms;
    if (c.since < 255) ++c.since;
    c.held[n >> 5] |= 1u << (n & 31);
    if (!c.open) c.open = true, c.t0 = ms, c.n = 0;
    if (c.n < poly::kMaxNotes) c.notes[c.n++] = (uint8_t)n;
    int k;
    detect(r, c.held, &k), notes_ms[r] = ms | 1;
    start(r, n, vel);
    return;
  }
  if (n == c.prev && ms - c.prev_ms <= poly::kStealMs && bit(c.held, n)) {
    c.kept[n >> 5] |= 1u << (n & 31), c.prev = -1;
    return;
  }
  if (n == c.prev) c.prev = -1;
  bool of_gesture = (int32_t)(c.on_ms[n] - c.g0) >= 0;
  if (bit(c.held, n)) release(r, n);
  for (int k = 0; k < 128; ++k)
    if (bit(c.kept, k) && (of_gesture || (int32_t)(c.on_ms[k] - c.g0) < 0)) release(r, k);
  if (silent(c)) {
    if (c.since == 1 && c.open) c.n = 0;   // a lone note: a melody's, not a chord's
    c.since = 0;
  }
}

void trig(int r, int n, int vel) {
  int vi = r >= 0 && r < kTracks ? voice_of(r) : -1;
  n += vi < 0 ? 0 : 12 * seq::pad_oct(vi);
  if (vi < 0 || n < 0 || n > 127) return;
  voice::at(stream_next());
  float p[16];
  for (int k = 0; k < 16; ++k) {
    int x = voice::playing(r, k);
    p[k] = x < 0 ? 0 : (float)x / 128.0f;
  }
  voice::track(vi, r);
  notes_ms[r] = now_ms() | 1;
  if (!arp::trig(vi, n, vel, p)) voice::trig(r, n, vel);
}
void struck(int r, int n) {
  if (r >= 0 && r < kTracks) shown[r].root = n, shown[r].live = false;
}
int view(int r, uint8_t* m) {
  const Shown& s = shown[r];
  const uint32_t gone = notes_ms[r] ? now_ms() - notes_ms[r] : ~0u;
  m[0] = (uint8_t)(seq::owns_track(r) | s.live << 1), m[1] = (uint8_t)s.root;
  m[2] = (uint8_t)s.c.chd, m[3] = (uint8_t)s.c.inv, m[4] = (uint8_t)s.c.spr, m[5] = (uint8_t)s.c.voi;
  m[6] = (uint8_t)store::st.loads, m[7] = 0;
  memcpy(m + 8, &gone, 4);
  return 12;
}

void trig_off(int r) {
  int vi = r >= 0 && r < kTracks ? voice_of(r) : -1;
  if (vi < 0) return;
  voice::at(stream_next());
  if (!arp::trig_off(vi)) voice::trig_off(r);
}

void tick(uint32_t ms) {
  say_voices();
  const uint16_t mine = seq::pins();
  for (int r = 0; r < kTracks; ++r)      // the Rytm's own trigs reach these without Play: a recorded chord's has its CHD
    if (!(mine >> r & 1)) voice::own_trigs(r);
  for (int r = 0; r < kTracks; ++r)
    if (pads[r].open && (ms - pads[r].last_ms > poly::kGestureMs || ms - pads[r].t0 > 2000)) close_window(r);
}
bool open() {
  for (const Pads& c : pads)
    if (c.open) return true;
  return false;
}
}  // namespace live
}  // namespace core
