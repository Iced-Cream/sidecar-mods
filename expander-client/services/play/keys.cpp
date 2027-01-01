// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/keys.cpp - MIDI keyboards on the Pi and the computer's notes, after upstream core/keys.cpp
// (sidecar-firmware ace19d7). They come as EXB_EV_MIDI by the note routes of KEYS and COMPUTER NOTES, which are
// expander-core's (box/ar2/xr.h, `keys`) and aim at Play for the tracks it can do something with. So the settings, which
// device plays and the unplugging of one are the core's and the runtime's: a key held as its route or its device goes
// gets its note-off from the runtime.
//
// The track is the selected one, or with KEYS at CHANNEL the channel's. Kept from upstream:
//   - A machine that plays chords, a track Play sequences and one whose arpeggiator is on take the notes here, each with
//     its own end. Any other track is the Rytm's to play: the notes go to it on its auto channel (or the track's own) and
//     come back as its trig, which it records. So does everything that is no note, from a keyboard: the knobs are the
//     Rytm's. (The computer's reaches the Rytm without Play.)
//   - The sustain pedal holds the note-offs back, for both.
//   - While the Rytm records live on a track it sequences, a gesture's first note goes to it too, for the trig it records;
//     that trig makes no second note here (take_trig), and the gesture's chord is written back into its step (28).
// Not kept: learning the selected track from a trig (the mod says which it is), and PAD OCT, which upstream has for the
// pads alone as well. AUTO CHANNEL is the Rytm's default, 14: there is no setting for it yet.
#include <string.h>

#include "arp/arp.h"
#include "page.h"
#include "play.h"
#include "poly.h"
#include "ui/remote.h"
#include "voices.h"

#include "exb.h"

namespace core {
namespace kbd {
namespace {
constexpr int kSrcs = 5, kHeld = 32;
constexpr int kComputer = 0x7F;          // an EXB_EV_MIDI's device: the computer
constexpr int kAutoCh = 13;              // the Rytm's auto channel, 14, from 0
constexpr uint32_t kEchoMs = 30;         // a note sent to the Rytm -> its trig for it

struct Key {
  bool used, here, sus;                  // here: Play sounds it; sus: let go with the pedal down
  uint8_t src, ch, note;
  int8_t track, fwd;                     // fwd: the channel it went to the Rytm on, -1 not
};
struct Src {                             // a device that has played
  int dev;                               // -1 none
  bool sustain, open, rec;               // open: a gesture, its notes kGestureMs apart at most; rec: the Rytm has its first
  int8_t track;                          // the gesture's
  uint8_t n, notes[poly::kMaxNotes];
  uint32_t last;
};
Key held[kHeld];
Src srcs[kSrcs];
bool by_channel;
uint32_t echo_ms[seq::kRytmTracks];      // a note went to the Rytm for its recording then, or its off; 0 none
uint16_t eaten;                          // the tracks whose trig was: its end is, too

int kc(const Key& k) { return poly::kKeysCh0 + k.src * 16 + k.ch; }
void forward(int status, int d1, int d2) {
  const uint8_t m[3] = {(uint8_t)status, (uint8_t)d1, (uint8_t)d2};
  const int kind = status & 0xF0;
  exb_box_midi(m, kind == 0xC0 || kind == 0xD0 ? 2 : 3);
}
bool rytm_records(int r) { return seq::rytm_live_rec() && !seq::owns_track(r); }
bool plays_here(int r) {
  const int vi = ui::remote_track_voice(r);
  if (vi < 0) return false;
  if (rytm_records(r) && !midi::on(r) && !arp::on(vi) && !live::together(r)) return false;   // the core plays the trig that comes back
  return (midi::on(r) || live::chords(r) || ui::remote_track_machine(r) == kChopMachine || seq::owns_track(r) || arp::on(vi));
}
bool has_words(int r) {                  // its sound has room for a chord (CHD INV SPR VOI)
  const int m = ui::remote_track_machine(r);
  return !midi::on(r) && (m == kFm || m == kMultiMachine || m == kGranMachine);
}
void release(Key& k) {
  k.used = false;
  if (k.here) {
    bool other = false;                  // the same note of another source or channel sounds on
    for (const Key& x : held) other |= x.used && x.here && x.track == k.track && x.note == k.note;
    live::key_off(k.track, k.note, kc(k), other);
  }
  if (k.fwd >= 0) {
    forward(0x80 | k.fwd, k.note, 0);
    if (k.here) echo_ms[k.track] = now_ms() | 1;
  }
}
void close(Src& s) {
  s.open = false;
  if (s.n >= 2) live::key_chord(s.track, s.notes, s.n, s.rec && has_words(s.track));
  s.n = 0, s.rec = false;
}
Src& source(int dev) {
  Src* free = nullptr;
  for (Src& s : srcs) {
    if (s.dev == dev) return s;
    if (!free || (free->dev >= 0 && (s.dev < 0 || (int32_t)(s.last - free->last) < 0))) free = &s;
  }
  if (free->open) close(*free);          // a sixth device: the one that has played least lately gives way
  for (Key& k : held)
    if (k.used && k.src == free - srcs) release(k);
  memset(free, 0, sizeof *free), free->dev = dev;
  return *free;
}
void note_on(Src& s, int ch, int note, int vel) {
  const uint32_t ms = now_ms();
  const int src = (int)(&s - srcs), r = by_channel ? ch : page::selected_track();
  Key* k = nullptr;
  for (Key& x : held)
    if (x.used && x.src == src && x.ch == ch && x.note == note) release(x);   // the same key again, a sustained one too
  for (Key& x : held)
    if (!x.used && !k) k = &x;
  if (!k) release(*(k = held));
  const int fwd = by_channel ? ch : kAutoCh;
  *k = {true, r >= 0 && r < seq::kRytmTracks && plays_here(r), false, (uint8_t)src, (uint8_t)ch, (uint8_t)note, (int8_t)r, -1};
  if (r >= 0 && r < seq::kRytmTracks) page::key_played(r, k->here);
  if (!k->here) {
    k->fwd = (int8_t)fwd;
    return forward(0x90 | fwd, note, vel);
  }
  if (!s.open || s.track != r || ms - s.last > poly::kGestureMs) {
    if (s.open) close(s);
    s.open = true, s.track = (int8_t)r, s.n = 0;
    s.rec = rytm_records(r);
    if (s.rec) k->fwd = (int8_t)fwd, echo_ms[r] = ms | 1, forward(0x90 | fwd, note, vel);
  }
  s.last = ms;
  if (s.n < poly::kMaxNotes) s.notes[s.n++] = (uint8_t)note;
  live::key_on(r, note, vel, kc(*k));
  uint8_t now[16];
  int n = 0;
  for (const Key& x : held)
    if (x.used && x.here && !x.sus && x.src == src && x.track == r && n < 16) now[n++] = x.note;
  live::key_chord(r, now, n, false);
}
}  // namespace

void reset() {
  memset(held, 0, sizeof held), memset(srcs, 0, sizeof srcs), memset(echo_ms, 0, sizeof echo_ms);
  for (Src& s : srcs) s.dev = -1;
  by_channel = false, eaten = 0;
}
void stop() {                            // the box's stream came back: what played is gone, and the Rytm's ends too
  for (Key& k : held)
    if (k.used && k.fwd >= 0) forward(0x80 | k.fwd, k.note, 0);
  for (Src& s : srcs) s.open = s.rec = s.sustain = false, s.n = 0;
  memset(held, 0, sizeof held), eaten = 0;
}
void mode(bool channel) {
  if (channel != by_channel) live::key_tracks_clear();
  by_channel = channel;
}
void midi(int dev, int status, int d1, int d2) {
  const int kind = status & 0xF0, ch = status & 15;
  if (status < 0x80 || status >= 0xF0) return;
  Src& s = source(dev);
  const int src = (int)(&s - srcs);
  if (kind == 0x90 && d2) return note_on(s, ch, d1, d2);
  if (kind == 0x80 || kind == 0x90) {
    for (Key& k : held)
      if (k.used && !k.sus && k.src == src && k.ch == ch && k.note == d1) s.sustain ? (void)(k.sus = true) : release(k);
    return;
  }
  if (kind == 0xB0 && d1 == 64) {
    const bool down = d2 >= 64;
    for (Key& k : held)
      if (s.sustain && !down && k.used && k.sus && k.src == src) release(k);
    s.sustain = down;
    return;
  }
  if (kind == 0xB0 && (d1 == 120 || d1 == 123))
    for (Key& k : held)
      if (k.used && k.src == src && k.ch == ch) release(k);
  if (dev != kComputer) forward(kind | (by_channel ? ch : kAutoCh), d1, d2);
}
bool take_trig(int r) {
  const uint32_t ms = now_ms();
  if (r < 0 || r >= seq::kRytmTracks) return false;
  bool ours = echo_ms[r] && ms - echo_ms[r] <= kEchoMs;
  for (const Key& k : held) ours |= k.used && k.here && k.fwd >= 0 && k.track == r;   // (a mono retrigger at a release)
  if (ours) eaten |= (uint16_t)(1u << r);
  return ours;
}
bool take_trig_off(int r) {
  if (r < 0 || r >= seq::kRytmTracks || !(eaten >> r & 1)) return false;
  eaten &= (uint16_t)~(1u << r);
  return true;
}
void tick(uint32_t ms) {
  for (Src& s : srcs)
    if (s.open && ms - s.last > poly::kGestureMs) close(s);
}
bool open() {
  for (const Src& s : srcs)
    if (s.open) return true;
  return false;
}
}  // namespace kbd
}  // namespace core
