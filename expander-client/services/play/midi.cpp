// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/midi.cpp - the MIDI machine (docs/MIDI-MACHINE.md of sidecar-firmware): upstream's core/midim, unchanged,
// behind the sequencer, the arpeggiator, the pads and the box's trigs. After upstream's paths to it: core/nmach.h,
// core/voices.cpp's voice_report() and core/inst.cpp's own-pool path (sidecar-firmware ace19d7).
//
// Upstream sends a note's message as it plans the block the note is in. Play plans up to 2 ms further ahead and
// exb_midi_out has no time in it, so what has a frame waits here until that frame is the next to be rendered.
#include "exb.h"
#include "inst.h"
#include "midim/midim.h"
#include "play.h"
#include "poly.h"
#include "ui/remote.h"

extern "C" void* memset(void*, int, size_t);
extern "C" void* memmove(void*, const void*, size_t);

namespace core {
namespace midi {
namespace {
constexpr int kTracks = seq::kRytmTracks;
constexpr int kWait = 256;               // what waits for its frame; one more sends the first early
constexpr int kEveryDevice = 0x7E, kComputer = 0x7F;   // exb_midi_out's
constexpr int kPadCh = 32;               // a live note's source: 32 + the track (poly.h's own channels are below)
constexpr uint32_t kBusyMs = 1200;       // steps go on this long after the last message: a refused note-off is tried for 1 s
constexpr uint32_t kAgainMs = 1000;      // note-offs the mod did not take: not sooner again
enum Kind : uint8_t { kKit, kComing, kWords, kLock, kTrig, kTrigOff, kOn, kOff };
struct Op {
  uint16_t mask;
  uint8_t kind, r, note, vel, ch;        // kOff's note 0xFF: every one of ch
  uint16_t val[16];                      // kLock's
};
struct Track {
  bool midi, stale;                      // stale: the voice has not had these words yet
  uint8_t vi;
  uint16_t word[16];                     // the box's
  uint16_t mask, val[16];                // the locks that have come due
  uint16_t next[16];                     // the coming pattern's words
  uint8_t nx;                            // kNot, kHere: they wait to know when; kPut: for their frame
};
enum : uint8_t { kNot, kHere, kPut };
uint8_t kit_nx;                          // the coming pattern's kit_switched, as Track::nx
struct Voice {                           // the sequencer's notes held, oldest first (inst.cpp's VP)
  uint8_t held[32];
  int n;
  int track;                             // whose words the voice has, -1 none
};
struct Slot {                            // the order apart from the locks' values: putting one in moves little
  int64_t f;
  uint8_t op;
};
Op ops[kWait];
uint8_t spare[kWait];                    // the free ones of ops, the first kWait - (nw - w0)
Slot wait[2 * kWait];                    // wait[w0 .. nw), by frame
int w0, nw;
Track tk[kTracks];
Voice vo[kVoices];
uint32_t busy_ms, again_ms;
bool busy_, again;

void stir() { busy_ = true, busy_ms = now_ms(); }
bool out(int dest, const uint8_t* m, int n) {
  return exb_midi_out(dest == midim::kUsbC ? kComputer : kEveryDevice, m[0], n > 1 ? m[1] : 0, n > 2 ? m[2] : 0) == 0;
}
void report(int r, int note, int vel) {
  Track& t = tk[r];
  t.stale = false;
  float p[16];
  for (int k = 0; k < 16; ++k) p[k] = (float)(t.mask >> k & 1 ? t.val[k] : t.word[k]) / 128.0f;
  vo[t.vi].track = r;
  midim::report(t.vi, note, vel, p);
  stir();
}
bool take_coming(int r) {                // false: newer words came
  Track& t = tk[r];
  if (t.nx != kPut) return false;
  for (int k = 0; k < 16; ++k) t.word[k] = t.next[k];
  t.nx = kNot;
  return t.stale = true;
}
void run(const Op& o) {
  const Track& t = tk[o.r];
  switch (o.kind) {
    case kKit:
      if (kit_nx == kPut) kit_nx = kNot, midim::kit_switched();
      break;
    case kComing:
      if (!take_coming(o.r)) return;
    [[fallthrough]];
    case kWords: {                       // (of two tracks on a voice, the one that plays has its words there)
      int now = voice::on(t.vi);
      if (t.stale && (now < 0 || now == o.r)) voice::track(t.vi, o.r), report(o.r, -1, 0);
      return;
    }
    case kLock:
      tk[o.r].mask = o.mask;
      for (int k = 0; k < 16; ++k) tk[o.r].val[k] = o.val[k];
      return report(o.r, -1, 0);
    case kTrig:
      return report(o.r, o.note, o.vel);
    case kTrigOff:
      midim::note_off(t.vi);
      break;
    case kOn:
      if (t.stale || vo[t.vi].track != o.r) report(o.r, -1, 0);
      midim::live_on(t.vi, o.note, o.vel, o.ch, o.note);
      break;
    case kOff:
      midim::live_off(t.vi, o.ch, o.note == 0xFF ? -1 : o.note);
      break;
  }
  stir();
}
Op take(int i) {                         // wait[i] leaves
  int k = wait[i].op;
  if (i == w0) ++w0;
  else memmove(wait + i, wait + i + 1, (size_t)(--nw - i) * sizeof *wait);
  spare[kWait - 1 - (nw - w0)] = (uint8_t)k;
  if (w0 == nw) w0 = nw = 0;
  return ops[k];
}
Op* put(int kind, int r, int note, int vel, int ch, int64_t f) {   // by frame, the later put after its equals
  if (nw - w0 >= kWait) run(take(w0));
  if (nw >= 2 * kWait) memmove(wait, wait + w0, (size_t)(nw - w0) * sizeof *wait), nw -= w0, w0 = 0;
  int k = spare[kWait - 1 - (nw - w0)], i = nw++;
  for (; i > w0 && wait[i - 1].f > f; --i) wait[i] = wait[i - 1];
  wait[i] = {f, (uint8_t)k};
  ops[k] = {0, (uint8_t)kind, (uint8_t)r, (uint8_t)note, (uint8_t)vel, (uint8_t)ch, {}};
  return &ops[k];
}
// Everything that waits, now, without the notes a stop takes back
void flush() {
  while (nw > w0) {
    Op o = take(w0);
    if (o.kind != kTrig && (o.kind != kOn || o.ch != poly::kSeqCh)) run(o);
  }
}
void forget_held() {
  for (Voice& v : vo) v.n = 0;
}
// What waits for track r alone, now, without its new notes and words: the track or its voice is leaving
void settle(int r) {
  for (int i = w0; i < nw;) {
    if (ops[wait[i].op].r != r) {
      ++i;
      continue;
    }
    bool head = i == w0;
    Op o = take(i);
    if (head) i = w0;
    if (o.kind != kTrig && o.kind != kOn && o.kind != kWords && o.kind != kComing) run(o);
    if (o.kind == kComing) take_coming(r);
  }
}
void drop_held(Voice& v, int i) {
  memmove(v.held + i, v.held + i + 1, (size_t)(v.n - i - 1));
  --v.n;
}
}  // namespace

void reset() {
  memset(tk, 0, sizeof tk), memset(vo, 0, sizeof vo);
  for (Voice& v : vo) v.track = -1;
  w0 = nw = 0, busy_ = again = false, kit_nx = kNot;
  for (int k = 0; k < kWait; ++k) spare[k] = (uint8_t)k;
  midim::reset(), midim::set_out(out), midim::link_state(true);
}
bool on(int r) { return r >= 0 && r < kTracks && tk[r].midi; }
void machine(int r, bool midi, int vi) {
  Track& t = tk[r];
  if (t.midi) settle(r), midim::live_off(t.vi, kPadCh + r, -1), stir();
  t.midi = midi, t.vi = (uint8_t)(vi & 7), t.mask = 0;
}
int word(int r, int k) { return tk[r].word[k & 15]; }
void words(int r, const uint8_t* p) {
  Track& t = tk[r];
  for (int k = 0; k < 16; ++k) t.word[k] = (uint16_t)((p[2 * k] & 0x7F) << 7 | (p[2 * k + 1] & 0x7F));
  t.stale = true, t.nx = kNot;
}
// The box has the coming pattern's kit up to a step before it sounds: its words wait for the switch, which is a frame when
// seq has predicted it, else the box's word that it has come
void coming(int r, const uint8_t* p) {
  Track& t = tk[r];
  for (int k = 0; k < 16; ++k) t.next[k] = (uint16_t)((p[2 * k] & 0x7F) << 7 | (p[2 * k + 1] & 0x7F));
  if (t.nx == kNot) t.nx = kHere;
  stir();
}
void coming_kit() { kit_nx = kit_nx == kPut ? kPut : kHere, stir(); }
static void place_coming(int64_t f) {
  if (kit_nx == kHere) kit_nx = kPut, put(kKit, 0, 0, 0, 0, f);
  for (int r = 0; r < kTracks; ++r)
    if (tk[r].nx == kHere) tk[r].nx = kPut, put(kComing, r, 0, 0, 0, f);
}
// The box plays it. A pattern queued as the last step began was predicted a whole pattern late: not until then
void switched() {
  constexpr int64_t kNear = 480;         // frames the predicted place may still be ahead
  int64_t now = stream_next();
  for (int i = w0; i < nw;) {
    int kind = ops[wait[i].op].kind;
    if ((kind != kKit && kind != kComing) || wait[i].f <= now + kNear) {
      ++i;
      continue;
    }
    bool head = i == w0;
    Op o = take(i);
    if (head) i = w0;
    uint8_t& nx = kind == kKit ? kit_nx : tk[o.r].nx;
    if (nx == kPut) nx = kHere;
  }
  place_coming(now);
}
void said(int r, int64_t f) { put(kWords, r, 0, 0, 0, f); }
void lock(int r, uint16_t mask, const uint16_t* val, int64_t f) {
  Op* o = put(kLock, r, 0, 0, 0, f);
  o->mask = mask;
  for (int k = 0; k < 16; ++k) o->val[k] = val[k];
}
void trig(int r, int note, int vel, int64_t f) { put(kTrig, r, note, vel, 0, f); }
void trig_off(int r, int64_t f) { put(kTrigOff, r, 0, 0, 0, f); }
bool play_on(int r, int note, int vel, const seq::PolyCfg& cfg, int64_t f) {
  if (note < 0 || note > 127) return false;
  Voice& v = vo[tk[r].vi];
  for (int i = 0; i < v.n; ++i)
    if (v.held[i] == note) {             // again: to the end of the order
      drop_held(v, i);
      break;
    }
  int cap = cfg.voices ? inst::resolve(cfg, *inst::builtin(kMidiMachine)).lanes : (int)sizeof v.held;
  while (v.n && (v.n >= cap || v.n >= (int)sizeof v.held)) {
    put(kOff, r, v.held[0], 0, poly::kSeqCh, f);
    drop_held(v, 0);
  }
  put(kOn, r, note, vel, poly::kSeqCh, f);
  v.held[v.n++] = (uint8_t)note;
  return true;
}
void play_off(int r, int note, int64_t f) {
  Voice& v = vo[tk[r].vi];
  for (int i = v.n - 1; i >= 0; --i)
    if (note < 0 || v.held[i] == note) drop_held(v, i);
  put(kOff, r, note < 0 ? 0xFF : note, 0, poly::kSeqCh, f);
}
void live_on(int r, int note, int vel, int64_t f) { put(kOn, r, note, vel, kPadCh + r, f); }
void live_off(int r, int note, int64_t f) { put(kOff, r, note, 0, kPadCh + r, f); }
void leave(int vi) {
  for (int r = 0; r < kTracks; ++r)
    if (tk[r].midi && tk[r].vi == vi) settle(r);
  midim::leave(vi);
  vo[vi].n = 0, vo[vi].track = -1;
  stir();
}
void stop() {
  switched(), flush(), forget_held();
  midim::stop();
  stir();
}
void kit_switched() {
  midim::kit_switched();
  stir();
}
void link_lost(bool lost) {
  flush(), forget_held();
  kit_nx = kNot;
  for (Track& t : tk) t.nx = kNot;
  midim::link_lost();
  if (lost) midim::resync();
  stir();
}
void refused() { again = true, again_ms = now_ms(); }
void tick(uint32_t ms) {
  if (int64_t f = seq::switch_frame(); f >= 0) place_coming(f);
  while (nw > w0 && wait[w0].f <= stream_next()) run(take(w0));
  if (again && ms - again_ms >= kAgainMs) again = false, midim::resync(), stir();
  midim::tick(ms);
  if (busy_ && ms - busy_ms > kBusyMs) busy_ = false;
}
bool sounding(int vi) {
  for (int i = w0; i < nw; ++i)
    if (tk[ops[wait[i].op].r].vi == vi) return true;
  return midim::voice_notes(vi) > 0;
}
bool work() { return nw > w0 || busy_ || again; }
bool command(const char* line, char* out, int cap) { return midim::command(line, out, cap); }
}  // namespace midi
}  // namespace core
