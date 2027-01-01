// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/seq.cpp - the sequencer: upstream core/seq/seq.cpp (sidecar-firmware ace19d7) on the runtime's clock,
// records and render instances. The planner, the switch prediction, conditions, locks and slides, the walk of the order
// commands, live recording and the page and trig edits are upstream's code, kept close to it so that later changes to it
// can be carried over. What differs:
//   - Time. Host frames are the box's stream frames, so there is no offset to learn (Follower's stays 0). The clock marks
//     (exb_clock: a sixteenth and the frame it falls on) take the place of the Rytm's 2C ticks: each track's own steps
//     are worked out from them (mark). `latency` is CLOCK's lead.
//   - frames() runs ahead of the stream (play_svc.cpp): an event is sent with the frames left until it is due, so a step
//     that comes late moves nothing.
//   - Patterns are records of the mod (store.cpp). Pattern copies, pastes, clears, saves and reloads are the runtime's own
//     on those records (port plan Q46): Play reads the pattern again when the mod says so. A track's are done here (on_edit):
//     the Rytm moves a track inside a pattern, whose item stays the same, so the runtime hears of nothing.
//   - The SEQ page, NOTE EDIT and the LEDs are in seq_page.h, included at the end; the page_ calls here tell it what it
//     has to know. The calibration clicks and the Rytm's dumps are not here (README.md).
#include "seq/seq.h"

#include <stdlib.h>
#include <string.h>

#include "hooks.h"
#include "inst.h"
#include "play.h"
#include "poly.h"
#include "seq/rng.h"
#include "seq/rytm_dump.h"
#include "settings_rec.h"
#include "ui/remote.h"

extern "C" long long llround(double);
#include "exb.h"

namespace core {
namespace seq {
namespace {

constexpr int kEvents = 1024;               // seqtop: P4 / M4's repeats (a step: up to kRtNotes notes)
constexpr int kRtNotes = kNotes * kRtMax;   // (an 8-note chord x 16: every repeat)
constexpr int kLookahead = 1536;            // frames planned beyond the next block (32 ms)
constexpr int kDefaultLatency = 386;        // EXB_LEAD_DEFAULT's frames, until the first exb_clock
// per pattern poly: the next pattern's mask goes to the Rytm this many frames (plus the latency) before the predicted
// switch - its first step plays with the new capture, the old pattern's last step with the old one
constexpr int kSwitchLead = kLookahead;
constexpr uint32_t kSaveMs = 200;           // an edit is saved this long after the last one: a record is a copy in memory

struct Ev {
  int64_t f;
  int64_t sf;   // its step's start (host frame, without the latency): what a switch cuts by
  uint16_t id;
  uint8_t on, vi, note, vel, track;   // on: 1 a note-on, 0 its off, 2 a step's locks (seq-ux: note = its lset slot)
  uint8_t pred;   // planned from the predicted next pattern (kept by the switch it predicted, else dropped)
  uint8_t step;   // seqtop: the step it belongs to (the mapped one; 0xFF a preview's) and its track's step count
  int32_t v;
};
// ---- the SEQ page's side of what happens here (seq_page.h)
void page_reset();
void page_project();
void page_switch();                         // another pattern is about to be the current one
void page_entered();                        // it is
void page_remask(uint16_t gone);            // tracks that are no seq tracks now
void page_seq_set(int r, bool on, bool took);
void page_seqmode(bool on, int tr);
bool page_note(int vi, bool on, int pitch, int vel);   // true: a held trig's step took it
void page_tick(uint32_t ms);
struct Open {   // a recorded note waiting for its note-off
  bool used;
  int8_t track;
  uint8_t pitch;
  int idx;
  double x;     // its start in steps (as played)
  double rx;    // its start as recorded (step + micro), in steps: the mono cut measures from here
};

Pattern pbuf[4];
store::Meta mbuf[4];
Pattern *cur = &pbuf[0], *nxt = &pbuf[1];         // playing and edited; the queued one, read ahead (index -1 none)
Pattern *ld = &pbuf[2], *sav = &pbuf[3];          // being read; a pattern left at a switch with edits not saved yet
store::Meta *mcur = &mbuf[0], *mnxt = &mbuf[1], *mld = &mbuf[2], *msav = &mbuf[3];
enum : uint8_t { kNoJob = 0, kJobCur, kJobNext };
uint8_t job = kNoJob;                             // what `ld` is read for
store::Pos job_at, sav_at, cur_at;
bool sav_pending = false, cur_saving = false;
bool hold = false;                                // the pattern to play is still being read: nothing is planned

Follower fol;
StepClock clk[kRytmTracks];
bool restart[kRytmTracks];
int64_t planned[kRytmTracks];   // the next step count to plan
int64_t play_abs[kRytmTracks];  // the last tick's step count
// P2: an SPD change mid-play continues from the step that was next (owner, 2026-11-15): planned[] keeps counting the
// track's own steps on the Rytm's grid (timing), and the step that plays at count a is the one of count a + voff[r]
// (vstep: map_step's count, the keyed RNG's, the loop behind A:B / 1ST). Set at a change (replan), 0 at PLAY and at a
// pattern switch (restart_all, on_stop). vq: the ratio planned[] counts in (num 0: none yet).
int64_t voff[kRytmTracks];
Ratio vq[kRytmTracks];
int64_t vstep(int r, int64_t a) {
  int64_t s = a + voff[r];
  return s < 0 ? 0 : s;
}
uint64_t hframes = 0;
int transport = kStop;
void set_transport(int t) {
  if (t == transport) return;
  transport = t;
  rytm_dump::set_playing(t == kPlay);
  if (t != kPlay) midi::stop();    // the MIDI machine: what the sequencers hold ends here, whatever 11s come
  if (t != kPlay) arp::stop();     // the arpeggiator: a trig's and the sequencer's notes end, keys run on free
}
double bpm = 0;
// The box's sixteenths: their own clock (what a switch and the pattern's position are counted on), the sixteenth the
// playing pattern's step 0 fell on, the last mark.
StepClock ref;
bool ref_restart = true;
// The tick since PLAY the playing pattern started on, or its tracks started again; the step of its own then; and the step
// count of each track, by the Rytm's steps
int64_t start_tick = 0;
int start_pos = 0;
int64_t start_step[kRytmTracks];
int64_t last16 = -1, last16_f = 0;
int64_t base16 = -1, base16_f = 0;                // the first mark at this tempo (mark)
// per pattern poly (2026-10-26): the seq tracks NOW - derived, never set: the current pattern's slots that are on (Track::on)
// whose Rytm track plays a Sidecar machine or has not been reported yet (remask)
uint16_t mask = 0;
int mask_sent = -1;
bool hello_due = true;          // 2E with a resync owed (the first step)
uint16_t mutes = 0, solos = 0;
uint16_t silenced_now() { return (uint16_t)(mutes | (solos ? ~solos & 0x1FFF : 0)); }
bool rec_live = false;
int pat_now = 0, item_now = -1, pat_queued = -1, item_queued = -1;
constexpr int kTicks = 24;   // a sixteenth: where a pattern starts is told in these, as a 2x step may be in the middle of one
int64_t queued_at = -1;   // the tick since PLAY the queued one starts on, once the Rytm has its change under way; -1 not said
int64_t again_at = -1;    // the tick since PLAY the playing one starts again on, after a jump's first step; -1 not
int queued_pos;           // and the step of its own it starts at (a jump that keeps the position)
bool named_asked = false;       // the mod was asked to name the pattern (kNameMe)
int latency = kDefaultLatency;
int quant = 0;

Ev ev[kEvents];
int nev = 0;
uint16_t ev_id = 0;
uint8_t sounding[kVoices][128];
Open opens[16];
uint32_t free_seed = 0x12345678u;   // E1: FREE patterns' seed, a new one at each PLAY (roll_seed)

bool full_said = false;
bool dirty = false, save_now = false;
uint32_t dirty_ms = 0;
bool tracks_dirty = false;
uint32_t tracks_ms = 0;
Stats st;

// ---- seq-ux (1036): the steps' parameter locks, applied at their step (seq.h Lock). A step with notes or locks on a
// track that has locks applies its set: its params locked, every other param the track locked before back to its base
// (the value the box holds); a step without either changes nothing (a lock holds until the track's next trig or lock
// trig, as the Rytm's own p-locks under a ringing note). STOP gives every base back.
uint64_t rlk[kRytmTracks];      // per Rytm track, the Rytm words (bit w) its last lock set locked (kLockRytm)
int8_t alk_owner[kVoices];      // arp locks: the track whose step locked voice v's arpeggiator, -1 none
int8_t ilk_owner[kVoices][8];   // fx-ins: the track whose step locked voice v's INSERT param j, -1 none
int8_t flk_owner[8];            // the send FX's (4 x slot + 0..3 for P3..P6): the same; the bases are the runtime's (exb_lock)
struct LockSet {
  uint8_t n;
  Lock l[kLocks];
  // seqtop X1: lock i slides (bit i) to to[i], reached at host frame end[i]
  uint16_t slide;
  uint16_t to[kLocks];
  int64_t end[kLocks];
  int64_t arp_end;   // its arp locks hold to this host frame (arp::lock)
};
// X1: a track's slides now (from the lock set applied last): param p from `from` at f0 to `to` at f1
struct Slide {
  uint8_t on;
  uint16_t from, to, last;
  int64_t f0, f1;
};
Slide slides[kRytmTracks][kLocks];
LockSet cur_set[kRytmTracks];   // the set each track applied last (the slides re-apply it with their values)
uint16_t slide_any = 0;         // the tracks with a slide running
constexpr int kLockSets = 64;
constexpr int kArpEarly = 96;   // frames (2 ms) an arp lock leads its step: the arp's grid may be another track's clock
LockSet lset[kLockSets];
int lset_w = 0;
// ---- the Rytm's page and trig edits (2D 0A): a clipboard and one undo each, as stock keeps them
Step clip_g[kStepsPerPage];     // a page (COPY PAGE)
bool clip_g_valid = false;
Step undo_g[kStepsPerPage];
Track clip_t, undo_t;           // a track (COPY TRACK, and what a paste or clear replaced)
bool clip_t_valid = false;
int undo_t_kind = 0, undo_t_track = -1, undo_t_pat = -1;
Track kept_t;                   // RELOAD TRACK's, as it is read
int undo_g_kind = 0, undo_g_track = -1, undo_g_pat = -1, undo_g_page = -1;
uint32_t undo_g_edits = 0;      // seq mode's own page paste / clear: undone by the same gesture with no edit between
Step clip_r[kStepsPerPage];     // trigs (COPY TRIGS): the held steps in order
int clip_r_n = 0;
Step undo_r[kStepsPerPage];
uint16_t undo_r_mask = 0;
int undo_r_kind = 0, undo_r_track = -1, undo_r_pat = -1, undo_r_page = -1;
uint32_t undo_r_edits = 0;
// 2D 04 SCALE: the Rytm tracks' lengths and speeds (-1 unknown), the pattern's (len, speed, mode, change length)
int sc_len[kRytmTracks], sc_spd[kRytmTracks];
int pat_len = -1, pat_spd = -1, pat_mode = -1, pat_chg = -1;
int pat_len_of() { return pat_mode == 0 && pat_len >= 2 ? pat_len : -1; }   // PATTERN scale's length (-1 none)
// The queued pattern's, with the 2D 02 of a change under way: its own 2D 04 only comes once it plays
struct Scale {
  int said, len, spd, mode, chg, tlen[kRytmTracks], tspd[kRytmTracks];
} next_sc;
bool of_next = false;   // the steps being planned are the queued pattern's (eff_len)
// the length the Rytm's track r wraps at
int rytm_len(int r, bool next) {
  if (next && next_sc.said) return next_sc.mode == 1 || next_sc.len < 2 ? next_sc.tlen[r] : next_sc.len;
  return pat_len_of() > 0 ? pat_len_of() : sc_len[r] >= 1 ? sc_len[r] : pat_len >= 2 ? pat_len : 16;
}
bool fill = false;
// the analog pin (rytm-mods 1033): the seq tracks (unless pin_seq is off) and pin_extra (the host's poly tracks)
uint32_t pat_changed_ms = 0;    // a pattern change (02 / 03): the SCALE reports that follow are the new pattern's
uint16_t pin_extra = 0;
bool pin_seq = true;
uint16_t arp_pins = 0;          // the arpeggiator's tracks: pinned as a seq track is (its notes are the host's)
int pin_sent = -1;              // the 2E's pin part last sent (pin_extra | !pin_seq << 12), -1 none
uint16_t silent_sent = 0xFFFF;  // the last 46 (0xFFFF: none since the hello)
uint32_t heard_ms[kRytmTracks]; // the last time something of the host's sounded on the track's voice
constexpr uint32_t kSilentMs = 400;
// switch prediction: a queued pattern's step 0 planned ahead, at the master length's end
bool predict = true;
int pred_to = -1;               // the pattern predicted to start, -1 none
int64_t pred_frame = 0;         // its Rytm frame
int64_t pred_abs[kRytmTracks];  // per track: the first step count at or after the switch (-1 none)
double pred_base[kRytmTracks];  // and where exactly it is
int pred_planned[kRytmTracks];  // the new pattern's steps planned so far, from pred_from
int64_t pred_tick;              // the switch's tick since PLAY
int pred_pos;                   // the new pattern's own step it starts at, 0 unless it keeps the position
bool started = false;           // the playing pattern has had a mark (since PLAY / a switch)

int voice_of(int r) { return ui::remote_track_voice(r); }
bool in_mask(int r) { return r >= 0 && r < kRytmTracks && (mask >> r & 1); }
// per pattern poly: Rytm track r plays a Sidecar machine, or its machine is not reported yet (until then its capture stays)
bool plays_sidecar(int r) { return ui::remote_track_machine(r) != 0x7F; }
uint16_t mask_of(const Pattern& p) {
  if (p.index < 0) return 0;
  uint16_t m = 0;
  for (const Track& t : p.t)
    if (t.rytm >= 0 && t.rytm < kRytmTracks && t.on && plays_sidecar(t.rytm)) m |= (uint16_t)(1u << t.rytm);
  return m;
}
bool slot_on(int r) {   // track r is a poly track in the current pattern (whatever it plays now)
  const Track* t = r >= 0 && r < kRytmTracks ? track_of(*cur, r) : nullptr;
  return t && t->on;
}
double tempo_period() { return bpm > 1 ? step_frames(bpm, 2) : 0; }
int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

int pat_len_of();
int eff_len(const Track* t, int r) {
  // rui1051 (the hardware report: a 2-page poly track shown as one page while stopped): on PATTERN scale (2D 04's mode
  // 0) every track plays the pattern's length, whatever its own length byte says - known from the 2D 04 before any
  // clock tick (playing, the ticks' length agreed)
  int pl = pat_len_of();
  int len = t && t->length ? t->length : of_next ? rytm_len(r, true) : pl > 0 ? pl : clk[r].rytm_len;
  return len < 1 ? 16 : len > kMaxSteps ? kMaxSteps : len;
}
// seq1112: the one place (inside this file: the SEQ page, the console and 2D 04 all land here) a track's length is written (the SEQ page's C / TLEN, seq=len:T:N, and the Rytm's 2D 04
// SCALE). A grow copies the pages it reveals the Rytm's way (pattern.cpp grow_pages); a shrink does nothing, so the
// steps past the new length stay in the pattern and on the card and come back when the length grows again.
// The compare is on the **effective** length (eff_len: AUTO resolved against the Rytm's own), because that is what
// the player and the pages show - leaving AUTO for the same number of steps is not a growth.
void set_length(Track& t, int r, int len) {
  int was = eff_len(&t, r);
  t.length = (uint16_t)(len < 0 ? 0 : len > kMaxSteps ? kMaxSteps : len);
  int now = eff_len(&t, r);
  if (now > was) grow_pages(t, was, now);
}
// seqtop P2: a track's own step clock, a ratio of the Rytm track's ("virtual" steps v: Sidecar step v starts at the Rytm
// track's step position v x den / num). planned[] counts these. FOLLOW (1:1): v = the Rytm's step count, as before.
Ratio rat_of(const Track* t) { return speed_ratio(t ? t->speed : 0); }
double vpos(Ratio q, int64_t v) { return q.num == q.den ? (double)v : (double)v * q.den / q.num; }
int64_t vfloor_i(Ratio q, int64_t a) { return a < 0 ? 0 : a * q.num / q.den; }            // the step at a
int64_t vceil_i(Ratio q, int64_t a) { return a < 0 ? 0 : (a * q.num + q.den - 1) / q.den; }   // the first at / after a
int64_t vceil_d(Ratio q, double x) {
  if (x <= 0) return 0;
  double y = x * q.num / q.den;
  int64_t v = (int64_t)y;
  return (double)v < y - 1e-9 ? v + 1 : v;
}

void send_cmd(uint8_t cmd, const uint8_t* b, int nb) {   // to the mod: <cmd> 01 <b>
  uint8_t m[32];
  int n = 0;
  m[n++] = cmd, m[n++] = 1;
  for (int i = 0; i < nb && n < 32; ++i) m[n++] = b[i] & 0x7F;
  tell(m, n);
}

// ---- E0: the poly config a track plays with: the pattern's own (its v4 block), else the Rytm track's default - the
// last config set on it in this project (tracks.txt "poly=T:..." lines), so a track keeps its voicing across patterns
// as an Analog Four keeps its POLY CONFIG in the kit. All zero: AUTO.
PolyCfg poly_def[kRytmTracks];
PolyCfg cfg_of(const Track* t, int r) {
  if (t && !poly_default(t->poly)) return t->poly;
  return r >= 0 && r < kRytmTracks ? poly_def[r] : PolyCfg{};
}

// ---- the events
void push(int64_t f, int64_t sf, uint16_t id, int on, int vi, int note, int vel, int track, bool pred,
                    int step = 0xFF, int64_t v_ = -1) {
  if (nev >= kEvents) {
    ++st.dropped_queue;
    return;
  }
  ev[nev++] = {f, sf, id, (uint8_t)on, (uint8_t)vi, (uint8_t)note, (uint8_t)vel, (uint8_t)track, (uint8_t)pred, (uint8_t)step,
               (int32_t)v_};
}
void note_on(int vi, int note, int vel, int r) {
  if (sounding[vi][note] < 255) ++sounding[vi][note];
  const Track* t = r >= 0 && r < kRytmTracks ? track_of(*cur, r) : nullptr;
  voice::track(vi, r);
  inst::seq_on(vi, note, vel, cfg_of(t, r));   // E0: through the track's poly config, to its render instances
  ++st.notes_on;
}
void note_off(int vi, int note) {
  if (!sounding[vi][note]) return;
  if (--sounding[vi][note]) {
    arp::plain_off(vi, note);   // (a short note beside a long one of its pitch: nothing without a lock of MODE OFF)
    return;
  }
  inst::seq_off(vi, note);
  ++st.notes_off;
}
// The note-ons waiting (of track r, -1 every track) from host frame `from` on (by_step: of the steps from there on):
// dropped with their note-offs. pred: 0 every one, 1 the predicted ones only, 2 all but the predicted.
void cancel_ons(int r, int64_t from, bool by_step = false, int pred = 0) {
  for (int i = 0; i < nev; ++i) {
    Ev& e = ev[i];
    if (!e.on || (r >= 0 && e.track != r) || (by_step ? e.sf : e.f) < from) continue;
    if ((pred == 1 && !e.pred) || (pred == 2 && e.pred)) continue;
    uint16_t id = e.id;
    for (int j = 0; j < nev; ++j)
      if (ev[j].id == id && !ev[j].on) ev[j] = ev[--nev];
    // (the on itself may have moved: find it again)
    for (int j = 0; j < nev; ++j)
      if (ev[j].id == id && ev[j].on) {
        ev[j] = ev[--nev];
        break;
      }
    ++st.cancelled;
    i = -1;   // the array changed: again from the start (few events)
  }
}
// Every note of track r (-1 all) ended now, the waiting ones dropped.
void release(int r) {
  for (int i = 0; i < nev;) {
    if (r < 0 || ev[i].track == r) ev[i] = ev[--nev];
    else ++i;
  }
  for (int t = 0; t < kRytmTracks; ++t) {
    if (r >= 0 && t != r) continue;
    int vi = voice_of(t);
    if (vi < 0) continue;
    bool any = false;
    for (int n = 0; n < 128; ++n) any |= sounding[vi][n] != 0;
    if (!any) continue;
    memset(sounding[vi], 0, sizeof sounding[vi]);
    inst::seq_off(vi, -1);
  }
}

// the pinned tracks
uint16_t pins_now() { return (uint16_t)((pin_seq ? mask : 0) | pin_extra | arp_pins); }
// Track r's locks from now (ls null: none, every base back).
void apply_locks(int r, const LockSet* ls) {
  if (r < 0 || r >= kRytmTracks) return;
  int vi = voice_of(r), n = ls ? ls->n : 0;
  {   // 0.5.0: the Rytm's own words (kLockRytm): the mod overrides them, `in` frames from now
    uint64_t want = 0;
    uint16_t rv[42];
    bool pin = pins_now() >> r & 1;
    for (int i = 0; i < n; ++i) {
      int w = ls->l[i].param - kLockRytm;
      if (!rytm_lock(ls->l[i].param) || (pin && rytm_env_word(w))) continue;   // (cut 1: the pin's envelope is the host's)
      want |= 1ull << w, rv[w] = ls->l[i].value;
    }
    if (want || rlk[r]) {
      int64_t in = (int64_t)hframes + latency - stream_now();
      in = in < 0 ? 0 : in > 0x3FFF ? 0x3FFF : in;
      for (int w = 1; w <= 41; ++w) {
        bool on = want >> w & 1;
        if (!on && !(rlk[r] >> w & 1)) continue;
        uint16_t val = on ? rv[w] : 0;
        uint8_t b[7] = {(uint8_t)r, (uint8_t)w, (uint8_t)on, (uint8_t)(val >> 7), (uint8_t)(val & 0x7F), (uint8_t)(in >> 7),
                        (uint8_t)(in & 0x7F)};
        send_cmd(kRytmLock, b, 7);
        ++st.locks_applied;
      }
      rlk[r] = want;
    }
  }
  {   // the machine's P1..P16
    uint16_t want = 0, val[16];
    for (int i = 0; i < n; ++i)
      if (ls->l[i].param < 16) want |= (uint16_t)(1u << ls->l[i].param), val[ls->l[i].param] = ls->l[i].value;
    if (want) ++st.locks_applied;
    voice::lock(r, want, val);
  }
  if (vi >= 0 && vi < kVoices) {   // arp locks: the step's only (core/arp/arp.h); a track that locks none does nothing here
    uint8_t awant = 0, av[kArpLocks] = {0};
    for (int i = 0; i < n && ls->arp_end > (int64_t)hframes; ++i)
      if (arp_lock(ls->l[i].param)) {
        int j = ls->l[i].param - kLockArp;
        awant |= (uint8_t)(1u << j), av[j] = (uint8_t)(ls->l[i].value >> 7);
      }
    if (awant) {
      alk_owner[vi] = (int8_t)r;
      arp::lock(vi, r, awant, av, ls->arp_end);
      ++st.locks_applied;
    } else if (alk_owner[vi] == r) {
      alk_owner[vi] = -1;
      arp::lock(vi, r, 0, av, 0);
    }
  }
  // fx-ins: the voice's INSERT params and the send FX's, each owned by the track that locked it last
  int16_t fv[8], iv[8];
  for (int j = 0; j < 8; ++j) fv[j] = iv[j] = -1;
  for (int i = 0; i < n; ++i) {
    int p = ls->l[i].param, x = ls->l[i].value >> 7;
    if (p >= kLockFx && p < kLockIns) fv[p - kLockFx] = (int16_t)x;
    else if (p >= kLockIns && p < kLockIns + 8) iv[p - kLockIns] = (int16_t)x;
  }
  for (int j = 0; j < 8; ++j) {
    if (vi >= 0 && vi < kVoices) {
      if (iv[j] >= 0) ilk_owner[vi][j] = (int8_t)r, voice::insert_lock(vi, j, iv[j]), ++st.locks_applied;
      else if (ilk_owner[vi][j] == r) ilk_owner[vi][j] = -1, voice::insert_lock(vi, j, -1);
    }
    if (fv[j] >= 0) flk_owner[j] = (int8_t)r, voice::fx_lock(j, fv[j]), ++st.locks_applied;
    else if (flk_owner[j] == r) flk_owner[j] = -1, voice::fx_lock(j, -1);
  }
}
void unlock_all() {
  for (int r = 0; r < kRytmTracks; ++r) apply_locks(r, nullptr);
  memset(slides, 0, sizeof slides), slide_any = 0;   // X1
}
// X1: a step's lock set applied (an event): its values now, its slides from here. A slide still running on a param the
// new set does not lock goes on (a trig between a slide and its target does not cut it; the target's own lock does).
void apply_set(int r, const LockSet* ls) {
  if (r < 0 || r >= kRytmTracks) {
    apply_locks(r, ls);
    return;
  }
  LockSet& m = cur_set[r];
  LockSet nw = {};
  if (ls) nw = *ls;
  for (int i = 0; slide_any >> r & 1 && i < m.n; ++i) {
    const Slide& sl = slides[r][i];
    bool locked = false;
    for (int k = 0; k < nw.n; ++k) locked |= nw.l[k].param == m.l[i].param;
    if (!sl.on || locked || nw.n >= kLocks || sl.f1 <= (int64_t)hframes) continue;
    nw.slide |= (uint16_t)(1u << nw.n), nw.to[nw.n] = sl.to, nw.end[nw.n] = sl.f1;
    nw.l[nw.n++] = {m.l[i].param, 0, sl.last};
  }
  memset(slides[r], 0, sizeof slides[r]);
  slide_any &= (uint16_t)~(1u << r);
  m = nw;
  apply_locks(r, &m);
  for (int i = 0; i < m.n; ++i)
    if ((m.slide >> i & 1) && m.end[i] > (int64_t)hframes) {
      slides[r][i] = {1, m.l[i].value, m.to[i], m.l[i].value, (int64_t)hframes, m.end[i]};
      slide_any |= (uint16_t)(1u << r);
    }
}
// X1: every 4 blocks, the running slides' values (the track's set again, through apply_locks: machine params, FX, INSERT)
void slide_tick() {
  if (!slide_any || (hframes / kBlock) & 3) return;
  for (int r = 0; r < kRytmTracks; ++r) {
    if (!(slide_any >> r & 1)) continue;
    LockSet& ls = cur_set[r];
    bool changed = false, running = false;
    for (int i = 0; i < ls.n; ++i) {
      Slide& sl = slides[r][i];
      if (!sl.on) continue;
      int64_t h = (int64_t)hframes;
      double x = sl.f1 > sl.f0 ? (double)(h - sl.f0) / (double)(sl.f1 - sl.f0) : 1.0;
      if (x >= 1) x = 1, sl.on = 0;
      else running = true;
      uint16_t val = (uint16_t)llround(sl.from + ((double)sl.to - sl.from) * (x < 0 ? 0 : x));
      if (val != sl.last) ls.l[i].value = val, sl.last = val, changed = true;
    }
    if (changed) apply_locks(r, &ls);
    if (!running) slide_any &= (uint16_t)~(1u << r);
  }
}

// ---- the patterns' records, read and written a piece a step (store.cpp)
void remask(bool rel = false);
void disarm_undo(int index) {   // the undos of pattern index (-1 all) forgotten
  if (index < 0 || undo_g_pat == index) undo_g_pat = -1, undo_g_kind = 0, undo_g_track = -1;
  if (index < 0 || undo_t_pat == index) undo_t_pat = -1, undo_t_kind = 0, undo_t_track = -1;
  if (index < 0 || undo_r_pat == index) undo_r_pat = -1, undo_r_kind = 0, undo_r_track = -1;
}
void mark_dirty() {
  dirty = true, dirty_ms = now_ms();
  ++st.edits;
}
bool reading() { return hold || job == kJobCur; }   // an edit now would be read over
void read_begin(uint8_t what, int index, int item) {
  store::begin(*ld, *mld, job_at, index, item);
  job = what;
}
void entered() {   // *cur is the pattern to play
  hold = false;
  for (Track& t : cur->t)
    for (Step& s : t.step)
      for (int k = 0; k < s.n; ++k) s.note[k].fresh = 0;
  ++st.loads;          // (the walk's and the order's caches)
  remask();            // per pattern poly: the seq tracks are this pattern's (its slots that are on)
  page_entered();
}
void swap_in(Pattern*& p, store::Meta*& m, Pattern*& q, store::Meta*& n) {
  Pattern* a = p;
  store::Meta* b = m;
  p = q, m = n, q = a, n = b;
}
// Every record of a pattern now. One that is not taken (no room: st.fails) ends it, or a step would never return
void save_all(const Pattern& p, store::Meta& m, store::Pos at) {
  for (store::Pos was; was = at, !store::save(p, m, at);)
    if (at.track == was.track && at.page == was.page) {
      log("play: pattern item %d not saved: no room for its records", m.item);
      return;
    }
}
void put_aside() {   // *cur's edits not saved yet: to *sav
  if ((!dirty && !cur_saving) || cur->index < 0) return;
  if (sav_pending) save_all(*sav, *msav, sav_at), sav_pending = false;   // (two switches inside kSaveMs: the older one now)
  memcpy(sav, cur, sizeof *sav), *msav = *mcur;
  sav_pending = msav->item >= 0;
  sav_at = {-1, 0};
  dirty = cur_saving = save_now = false;
}
// The pattern `index` (its records: item) becomes the current one: the one read ahead when it is that, else once it is
// read (jobs(): a few steps; until then nothing is planned).
void install(int index, int item) {
  if (!hold && cur->index == index && mcur->ready && mcur->item == item) return;
  for (Open& o : opens) o.used = false;   // (a held key's note belongs to the pattern it was recorded in)
  page_switch();
  put_aside();
  if (nxt->index == index && mnxt->ready && mnxt->item == item) {
    swap_in(cur, mcur, nxt, mnxt);
    nxt->index = -1;
    ++st.prefetched;
    entered();
    return;
  }
  hold = true;
  if (job && ld->index == index && mld->item == item) job = kJobCur;
  else read_begin(kJobCur, index, item);
}
// The current pattern's records changed under it (a paste, a reload, a project): read again, played on meanwhile.
void read_again(int item) {
  dirty = cur_saving = false;
  read_begin(kJobCur, pat_now, item);
}

// ---- rui1040: trig conditions (seq.h kCond*)
bool cond_last[kRytmTracks];   // each track's last condition result (PRE; NEI reads the track before's)
// draw: E1's keyed random bits for this step's probability (rng_key(.., kRngProb)): the same answer however often the
// step is planned (a replan, a predicted switch), the same on every PLAY with a fixed seed
bool cond_pass_i(const Step& s, int r, int64_t iter, uint32_t draw) {
  int c = cond_of(s), a = 0, b = 0;
  bool prob = s.prob && s.prob < 100;
  if (!c && !prob) return true;
  bool ok = true, sets = true;
  switch (c) {
    case kCondNone: break;
    case kCondFill: ok = fill; break;
    case kCondNotFill: ok = !fill; break;
    case kCondPre: ok = r >= 0 && r < kRytmTracks && cond_last[r], sets = false; break;
    case kCondNotPre: ok = !(r >= 0 && r < kRytmTracks && cond_last[r]), sets = false; break;
    case kCondNei: ok = r > 0 && r <= kRytmTracks && cond_last[r - 1], sets = false; break;
    case kCondNotNei: ok = !(r > 0 && r <= kRytmTracks && cond_last[r - 1]), sets = false; break;
    case kCond1st: ok = iter == 0; break;
    case kCondNot1st: ok = iter != 0; break;
    default:
      if (cond_ab(c, &a, &b)) ok = iter >= 0 && (int)(iter % b) == a - 1;
      break;
  }
  if (ok && prob) {
    ok = rng_chance(draw, s.prob);
    sets = true;
  }
  if (sets && r >= 0 && r < kRytmTracks) cond_last[r] = ok;
  return ok;
}
// seqtop V1: a lock's own condition at its step (FILL, 1ST, A:B on the step's loop, the probability from the keyed RNG)
bool lock_pass(const Lock& l, int r, const StepAt& at, uint32_t draw) {
  int c = l.cond, a = 0, b = 0;
  (void)r;
  if (!c) return true;
  if (c >= kConds) return rng_chance(draw, c - kConds + 1);
  switch (c) {
    case kCondFill: return fill;
    case kCondNotFill: return !fill;
    case kCond1st: return at.loop == 0;
    case kCondNot1st: return at.loop != 0;
    default: return cond_ab(c, &a, &b) && at.loop >= 0 && (int)(at.loop % b) == a - 1;
  }
}
int cond_knob_i(const Step& s) {
  int c = cond_of(s);
  if (c) return c;
  int p = s.prob ? s.prob : 100;
  return p >= 100 ? 0 : kConds + p - 1;
}
void cond_knob_set_i(Step& s, int v) {
  v = v < 0 ? 0 : v > kCondKnob - 1 ? kCondKnob - 1 : v;
  if (v < kConds) cond_set(s, v), s.prob = 100;
  else cond_set(s, kCondNone), s.prob = (uint8_t)(v - kConds + 1);
}
// ---- the planner
// E1: track t's seed in pattern p (its own, the pattern's fixed one, else FREE's of this PLAY)
uint32_t eff_seed(const Pattern& p, const Track& t) {
  return t.seed_own ? t.seed : p.seed_fixed ? p.seed : free_seed;
}
// seqtop R1b: SEED MOD. The offset is sampled once per QUANT unit (a step, a loop, a bar of 16 steps; ORDER always per
// loop) and kept in a small history keyed by (the play segment, the pattern, the unit), so a step planned twice - a
// replan, the prediction's plan kept by its switch - gets the offset it got the first time. A segment is one stretch of
// one pattern (restart_all); the predicted pattern's steps are planned in the next one.
struct SmodHist {
  bool used;
  uint32_t gen;
  int pat;
  int64_t key;
  int16_t off;
};
SmodHist smh[kRytmTracks][8];   // the STEP / BAR units
SmodHist sml[kRytmTracks][4];   // the loops' (review: in one ring with the steps, a loop's offset was pushed out by 8 steps
int smh_w[kRytmTracks], sml_w[kRytmTracks];   // and sampled again mid-loop)
int smod_last[kRytmTracks];   // the last offset (the hysteresis' reference, the display), -1 none
uint32_t seg_gen = 0;
void smod_reset() {
  memset(smh, 0, sizeof smh), memset(smh_w, 0, sizeof smh_w), memset(sml, 0, sizeof sml), memset(sml_w, 0, sizeof sml_w);
  for (int& x : smod_last) x = -1;
}
int smod_sample(const Track& t, int r) {   // the source now -> a whole offset 0..RANGE-1, with hysteresis
  int vi = voice_of(r), range = t.smod_range < 2 ? 2 : t.smod_range;
  if (vi < 0 || vi >= kVoices || t.smod_src < 1 || t.smod_src > 16) return 0;
  int now = voice::playing(r, t.smod_src - 1);   // (the box's value, a lock over it, as 0..16383)
  float raw = (float)(now < 0 ? 0 : now) / 128.0f / 128.0f * (float)range;
  int last = smod_last[r], off = (int)raw;
  if (last >= 0 && last < range && raw >= (float)last - 0.25f && raw < (float)last + 1.25f) off = last;
  off = clampi(off, 0, range - 1);
  smod_last[r] = off;
  return off;
}
// level: 0 notes, 1 chance, 2 order; sample false: only what was sampled (the playhead, the LEDs), else the last offset
int smod_off(const Pattern& p, const Track& t, int r, int64_t v_, int level, bool pred, bool sample) {
  if (!t.smod_src || level > (t.smod_aff >= kAffOrder ? 2 : t.smod_aff) || r < 0 || r >= kRytmTracks) return 0;
  int64_t cyc = dir_cycle(eff_len(&t, r), t.dir), key;
  bool lp = level == 2 || t.smod_quant == kSqLoop;
  if (lp) key = v_ / cyc * 4 + 1;
  else key = t.smod_quant == kSqStep ? v_ * 4 : v_ / 16 * 4 + 2;
  uint32_t g = seg_gen + (pred ? 1 : 0);
  SmodHist* ring = lp ? sml[r] : smh[r];
  int nr = lp ? 4 : 8;
  for (int i = 0; i < nr; ++i)
    if (ring[i].used && ring[i].gen == g && ring[i].pat == p.index && ring[i].key == key) return ring[i].off;
  if (!sample) return smod_last[r] > 0 ? smod_last[r] : 0;
  int off = smod_sample(t, r);
  int& w = lp ? sml_w[r] : smh_w[r];
  ring[w++ % nr] = {true, g, p.index, key, (int16_t)off};
  return off;
}
uint32_t seed_of(const Pattern& p, const Track& t, int r, int64_t v_, int level, bool pred, bool sample) {
  return eff_seed(p, t) + (uint32_t)smod_off(p, t, r, v_, level, pred, sample);
}
// ---- seqtop H1 / V3: the FX column's order commands, through the step map. The walk is a pure function of the track,
// the seed and the count: it starts again at each loop's start (step 1 of the track's direction) and walks the steps to
// the count, each step's JMP / JRN / LOP / SKP / DIR deciding the next, the direction's own rule otherwise (the same
// rules as step_for, so a track without order commands maps exactly as step_for). One cached walk per track and kind
// (playing / predicted) makes the planner's next count one step of work; any edit, load or new segment starts it again.
bool has_order_scan(const Track& t) {
  for (const Step& s : t.step)
    if (fx_order(s.fx[0].cmd) || fx_order(s.fx[1].cmd)) return true;
  return false;
}
// (review: a scan of 256 commands at every map_step, up to len times a step for a slide's target - cached per track,
// any edit or load scans again)
struct OrdCache {
  const Track* t;
  int pat;
  uint32_t edits, loads;
  bool v;
};
OrdCache ocache[2 * kTracks];
bool has_order(const Track& t, const Pattern& p) {
  int i = (int)(&t - p.t);
  if (i < 0 || i >= kTracks) return has_order_scan(t);
  OrdCache& c = ocache[(&p == cur ? 0 : kTracks) + i];
  if (c.t != &t || c.pat != p.index || c.edits != st.edits || c.loads != st.loads)
    c = {&t, p.index, st.edits, st.loads, has_order_scan(t)};
  return c.v;
}
constexpr int kLops = 4;   // LOP commands counting at once (review: one counter made two overlapping LOPs loop forever)
struct WState {
  int idx;
  uint8_t dir;
  int8_t up;
  int8_t lop_at[kLops];
  uint8_t lop_left[kLops];
};
struct WCache {
  bool valid;
  const Pattern* p;
  int pat, len, dir0;
  uint32_t edits, loads, gen, seed;
  int64_t v;
  WState s;
};
WCache wcache[kRytmTracks][3];   // the plan's, the predicted plan's, the slide search's (its own: it walks ahead)
int w_adv(int idx, int dir, int8_t* up, int len, uint32_t sd, int r, int pos, int64_t key, int k) {
  switch (dir) {
    case kDirRev: return (idx - 1 + len) % len;
    case kDirPend: {
      if (len < 2) return 0;
      int nx = idx + *up;
      if (nx >= len) *up = -1, nx = len - 2;
      if (nx < 0) *up = 1, nx = 1;
      return nx;
    }
    case kDirPing: {
      int nx = idx + *up;
      if (nx >= len) *up = -1, nx = len - 1;
      if (nx < 0) *up = 1, nx = 0;
      return nx;
    }
    case kDirRnd: return rng_below(rng_key(sd, r, pos, key, kRngDir, k), len);
    case kDirBrown: return ((idx + brown_delta(rng_key(sd, r, pos, key, kRngDir, k))) % len + len) % len;
    default: return (idx + 1) % len;
  }
}
StepAt walk_step(const Pattern& p, const Track& t, int r, int64_t v_, uint32_t sd, int slot) {
  int len = eff_len(&t, r), cyc = dir_cycle(len, t.dir);
  if (v_ < 0) v_ = 0;
  int64_t loop = v_ / cyc, v0 = loop * cyc, key = t.seed_same ? -1 : loop;
  WCache& c = wcache[r][slot];
  WState s;
  int64_t x;
  if (c.valid && c.p == &p && c.pat == p.index && c.len == len && c.dir0 == t.dir && c.edits == st.edits &&
      c.loads == st.loads && c.gen == seg_gen && c.seed == sd && c.v <= v_ && c.v >= v0) {
    s = c.s, x = c.v;
  } else {
    s = {t.dir == kDirRev ? len - 1 : t.dir == kDirRnd ? rng_below(rng_key(sd, r, 0, key, kRngDir), len) : 0, t.dir, 1,
         {-1, -1, -1, -1}, {0, 0, 0, 0}};
    x = v0;
  }
  for (; x < v_; ++x) {   // from the step at count x to x + 1
    const Step& st_ = t.step[s.idx];
    int next = -1, skip = 0;
    for (int col = 0; col < 2; ++col) {
      const Fx& f = st_.fx[col];
      const Fx& o = st_.fx[1 - col];
      if (!fx_order(f.cmd)) continue;
      // (the draws keyed by the position in the loop, not the step: a step visited twice in a loop draws again)
      int px = (int)(x % cyc);
      if (o.cmd == kFxChn && !rng_chance(rng_key(sd, r, px, key, kRngFx, 8 + col), o.val)) continue;
      switch (f.cmd) {
        case kFxDir: s.dir = f.val < kDirs ? f.val : 0, s.up = 1; break;
        case kFxJmp: next = f.val >= 1 && f.val <= len ? f.val - 1 : next; break;
        case kFxJrn: {
          int w = f.val;
          uint32_t d = rng_key(sd, r, px, key, kRngJump, col);
          next = !w || 2 * w + 1 >= len ? rng_below(d, len) : ((s.idx + rng_below(d, 2 * w + 1) - w) % len + len) % len;
          break;
        }
        case kFxSkp: skip = f.val; break;
        case kFxLop: {
          int n = (f.val & 15) + 1, times = (f.val >> 4) + 1, j = -1;
          for (int q = 0; q < kLops && j < 0; ++q) j = s.lop_at[q] == s.idx ? q : -1;
          for (int q = 0; q < kLops && j < 0; ++q)   // a LOP met anew: its own counter
            if (s.lop_at[q] < 0) j = q, s.lop_at[q] = (int8_t)s.idx, s.lop_left[q] = (uint8_t)times;
          if (j < 0) break;   // (more LOPs counting at once than kLops: this one plays through)
          if (s.lop_left[j]) {
            --s.lop_left[j];
            int back = (n - 1) * (s.dir == kDirRev ? -1 : (s.dir == kDirPend || s.dir == kDirPing) ? s.up : 1);
            next = ((s.idx - back) % len + len) % len;
          } else {
            s.lop_at[j] = -1;   // done: the next time it is met it loops again
          }
          break;
        }
        default: break;
      }
    }
    if (next >= 0) {
      s.idx = next;
      continue;
    }
    int pos = (int)((x + 1) % cyc);
    for (int k = 0; k <= skip; ++k) s.idx = w_adv(s.idx, s.dir, &s.up, len, sd, r, pos, key, k);
  }
  c = {true, &p, p.index, len, t.dir, st.edits, st.loads, seg_gen, sd, x, s};
  return {s.idx, loop};
}
// seqtop: the step that plays at the track's step count v (P1: its direction; H1: its jumps) and the loop it is in (E1's
// step map; FWD: v mod len, loop v / len, as before)
// slot: the walk cache to use (0 the plan's, 1 the predicted plan's, 2 the slide search's); BROWN walks too (its
// step_for walks from the loop's start every time: the cache makes the next count one step)
StepAt map_step(const Pattern& p, const Track* t, int r, int64_t v_, bool pred = false, bool sample = false,
                          int slot = -1) {
  int len = eff_len(t, r);
  if (!t) return step_for(len, v_);
  bool ord = has_order(*t, p);
  uint32_t sd = ord || t->dir == kDirRnd || t->dir == kDirBrown ? seed_of(p, *t, r, v_, 2, pred, sample) : 0;
  if ((ord || t->dir == kDirBrown) && r >= 0 && r < kRytmTracks)
    return walk_step(p, *t, r, v_, sd, slot >= 0 ? slot : pred ? 1 : 0);
  return step_for(len, v_, t->dir, sd, r, t->seed_same != 0);
}
// X1: the next step after count a (in play order, less than a loop on) that locks param: how many steps on, its value
// (review: one walk ahead per planned step, its steps listed once in ahead[], not a search per sliding lock)
uint8_t ahead[kMaxSteps];
int ahead_n = 0;
void slide_ahead(const Pattern& p, const Track& t, int r, int64_t a, bool pred) {
  int len = eff_len(&t, r);
  ahead_n = 0;
  for (int k = 1; k < len; ++k) ahead[ahead_n++] = (uint8_t)map_step(p, &t, r, a + k, pred, false, 2).index;
}
bool slide_target(const Track& t, int param, int64_t* j, uint16_t* to) {
  for (int k = 0; k < ahead_n; ++k) {
    int x = lock_of(t.step[ahead[k]], param);
    if (x >= 0) {
      *j = k + 1, *to = (uint16_t)x;
      return true;
    }
  }
  return false;
}
void plan_step(const Pattern& p, Track& t, int r, int64_t a, double fs, double per, bool pred) {
  StepAt at = map_step(p, &t, r, a, pred, true);
  int idx = at.index;
  int64_t lk = t.seed_same ? -1 : at.loop;
  Step* sp = &t.step[idx];
  // H1: the FX column. A column runs unless the other column's CHN fails (its chance, from the keyed RNG); FIL p: with
  // FILL held this step plays page p's step instead (that step's own commands then)
  auto fx_on = [&](const Step& x, int col) {
    const Fx& o = x.fx[1 - col];
    return o.cmd != kFxChn || rng_chance(rng_key(seed_of(p, t, r, a, 1, pred, true), r, idx, lk, kRngFx, 8 + col), o.val);
  };
  for (int col = 0; fill && col < 2; ++col)
    if (sp->fx[col].cmd == kFxFil && fx_on(*sp, col) && sp->fx[col].val >= 1) {
      int i2 = (sp->fx[col].val - 1) * kStepsPerPage + idx % kStepsPerPage;
      if (i2 < kMaxSteps) sp = &t.step[i2];
      break;
    }
  Step& s = *sp;
  bool notes = s.n && (s.flags & 1);
  if ((!notes && !s.nl) || (s.flags & 2) || (silenced_now() >> r & 1)) return;
  // rui1040: the trig condition (probability, FILL, PRE, NEI, 1ST, A:B); E1: the probability from the keyed RNG
  if (!cond_pass_i(s, r, at.loop, rng_key(seed_of(p, t, r, a, 1, pred, true), r, idx, lk, kRngProb))) return;
  // R1: the step's notes drawn in the pattern's scale (TRACK: every step; STEPS: the flagged ones)
  uint8_t rp[kNotes];
  bool rnd = notes && (t.rnd_mode == kRndTrack || (t.rnd_mode == kRndSteps && (s.xf & kXfRnd)));
  if (rnd) {
    uint8_t wr[kNotes];
    for (int k = 0; k < s.n; ++k) wr[k] = s.note[k].pitch;
    rnd_notes(s.n, seed_of(p, t, r, a, 0, pred, true), r, idx, lk, p.key, p.scale, t.rnd_low, t.rnd_oct, t.rnd_wght,
              t.rnd_wght == kWChord ? chord_pcs(s, p.key, p.scale) : 0, wr, rp);
  }
  int vi = voice_of(r);
  if (vi < 0) return;
  double fs0 = fs;   // the step's place on the grid (X1: a slide's target is counted from it)
  // swing: every second step late; P1 (Q3): under another direction the tick's, so the groove stays (the grid's count:
  // a, less SPD's offset)
  bool ord = has_order(t, p);   // (H1's jumps: the tick's too)
  const int64_t ga = pred ? a : a - voff[r];
  if (t.swing > 50 && ((t.dir || ord ? (int)(ga & 1) : idx) & 1)) fs += (t.swing / 50.0 - 1.0) * per;
  // H1's plan-time commands of the step (each column unless the other's CHN fails)
  int dly = 0, cut = -1, oct = 0, trs = 0, rnr = 0, rnv = 0, rtg = 0;
  for (int col = 0; col < 2; ++col) {
    const Fx& f = s.fx[col];
    if (!f.cmd || fx_order(f.cmd) || f.cmd == kFxChn || f.cmd == kFxFil || !fx_on(s, col)) continue;
    switch (f.cmd) {
      case kFxRtg: rtg = f.val; break;
      case kFxDly: dly += f.val; break;
      case kFxCut: cut = cut < 0 || f.val < cut ? f.val : cut; break;
      case kFxOct: oct += (int8_t)f.val; break;
      case kFxTrs: trs += (int8_t)f.val; break;
      case kFxRnd: rnr = f.val; break;
      case kFxRnv: rnv = f.val; break;
      default: break;
    }
  }
  fs += dly * per / kSub;   // DLY: the whole step later (its locks too)
  // seq-ux: the step's locks (or none: the bases back) before its first note, the set copied (a predicted pattern's
  // step fires before its pattern is the current one)
  if (s.nl || has_locks(t)) {
    int lo = 0;
    for (int k = 0; k < s.n && notes; ++k) lo = s.note[k].micro < lo ? s.note[k].micro : lo;
    int64_t lf = fol.to_host((int64_t)(fs + lo * per / kSub)) - latency;
    if (lf < (int64_t)hframes) lf = (int64_t)hframes;
    int slot = lset_w++ % kLockSets;
    LockSet& ls = lset[slot];
    ls.n = 0, ls.slide = 0, ls.arp_end = 0;
    if (s.slide) slide_ahead(p, t, r, a, pred);
    for (int k = 0; k < s.nl && k < kLocks; ++k) {   // V1: a lock whose own condition fails is left out (its base back)
      const Lock& l = s.lock[k];
      if (!lock_pass(l, r, at, rng_key(seed_of(p, t, r, a, 1, pred, true), r, idx, lk, kRngLock, l.param))) continue;
      int64_t j;
      uint16_t to;
      if (lock_slides(s, l.param) && slide_target(t, l.param, &j, &to)) {   // X1: to the param's next lock
        int64_t end = fol.to_host((int64_t)(fs0 + (double)j * per)) - latency;
        bool sw = !pred && pred_to >= 0 && pred_abs[r] >= 0 && fs0 + (double)j * per >= (double)pred_frame;   // (a switch first)
        if (!sw) ls.slide |= (uint16_t)(1u << ls.n), ls.to[ls.n] = to, ls.end[ls.n] = end;
      }
      ls.l[ls.n++] = l;
      // arp locks: the step's place on the grid, swing and DLY left out (the arp's grid has neither), just before it to just before the next, so
      // its point takes them whichever track's clock it runs on. The whole set goes then, its other locks too
      if (arp_lock(l.param) && !ls.arp_end) {
        int64_t g0 = fol.to_host((int64_t)fs0) - latency;
        ls.arp_end = fol.to_host((int64_t)(fs0 + per)) - latency - kArpEarly;
        lf = (lf < g0 ? lf : g0) - kArpEarly;
        if (lf < (int64_t)hframes) lf = (int64_t)hframes;
      }
    }
    push(lf, fol.to_host((int64_t)fs0), ++ev_id, 2, vi, slot, 0, r, pred);   // (sf: the grid's - a replan cuts by it)
  }
  if (!notes) return;
  // the notes that play: the step's own (R1's pitches), or P4 / M4's repeats of them
  RtNote rn[kRtNotes];
  int nr = 0;
  uint8_t pit[kNotes];
  for (int k = 0; k < s.n; ++k) pit[k] = rnd ? rp[k] : s.note[k].pitch;
  if (rt_on(s.rt) || rtg >= 2) {
    for (int k = 0; k < s.n; ++k) s.note[k].fresh = 0;
    const Step* rs = &s;
    Step tmp;
    if (!rt_on(s.rt)) {   // H1 RTG n: n repeats of the chord, AUTO
      tmp = s;
      tmp.rt = {(uint8_t)rtg, 0, kVcFlat, 0, kRtChord, 0, 0};
      rs = &tmp;
    }
    // rt_expand lays UPDN's way up and back out in kNotes x 4 places: over 17 notes do not fit (upstream's bug, a
    // written-over stack). At most kRtMax of them play, so none is on the way back: UP plays the same ones
    if (rs->rt.mode == kRtUpDn) {
      int notes_up = 0;
      for (int o = 0; o < clampi(rs->rt.oct, 1, 4); ++o)
        for (int k = 0; k < rs->n; ++k) notes_up += pit[k] + 12 * o <= 127;
      if (notes_up > kNotes * 2 + 1) {
        if (rs != &tmp) tmp = s, rs = &tmp;
        tmp.rt.mode = kRtUp;
      }
    }
    nr = rt_expand(*rs, pit, p.key, p.scale, p.qnt && p.scale, seed_of(p, t, r, a, 0, pred, true), r, idx, lk, rn, kRtNotes);
  } else {
    for (int k = 0; k < s.n; ++k) {
      Note& n = s.note[k];
      if (n.fresh) {   // just recorded (its pad already sounded): from the next pass
        n.fresh = 0;
        continue;
      }
      rn[nr++] = {n.micro, pit[k], n.vel, n.len};
    }
  }
  bool deg = p.qnt && p.scale;   // (H1's TRS / RND: scale degrees with the pattern's scale and QNT on)
  uint32_t nsd = rnr || rnv ? seed_of(p, t, r, a, 0, pred, true) : 0;
  for (int k = 0; k < nr; ++k) {
    RtNote n = rn[k];
    if (cut >= 0) {   // CUT: nothing sounds past n / 96 of the step
      if (n.off >= cut) continue;
      if (n.len > cut - n.off) n.len = (uint16_t)(cut - n.off < 1 ? 1 : cut - n.off);
    }
    int pitch = n.pitch + 12 * oct;
    if (trs) pitch = deg ? degree_move(pitch, p.key, p.scale, trs) : pitch + trs;
    if (rnr) {   // RND +-r (each note its own draw)
      int d = rng_below(rng_key(nsd, r, idx, lk, kRngFx, 100 + k), 2 * rnr + 1) - rnr;
      if (d) pitch = deg ? degree_move(pitch, p.key, p.scale, d) : pitch + d;   // (0: as written, never quantised)
    }
    pitch = clampi(pitch, 0, 127);
    if (rnv) n.vel = (uint8_t)clampi(n.vel + rng_below(rng_key(nsd, r, idx, lk, kRngFx, 200 + k), 2 * rnv + 1) - rnv, 1, 127);
    if (p.qnt == kQntPlay) pitch = quantise(pitch, p.key, p.scale);   // M1: QNT PLAY
    int64_t on = fol.to_host((int64_t)(fs + n.off * per / kSub)) - latency;
    int64_t off = on + (int64_t)(n.len * per / kSub);
    if (off < on + kBlock) off = on + kBlock;
    if (on < (int64_t)hframes) {
      int64_t late = (int64_t)hframes - on;
      ++st.late;
      if (late > (int64_t)st.late_frames_max) st.late_frames_max = (uint32_t)late;
      off += late;
      on = (int64_t)hframes;
    }
    uint16_t id = ++ev_id;
    int64_t sf = fol.to_host((int64_t)fs0);   // the step's place on the grid (review: DLY or swing moved it past the next
    push(on, sf, id, true, vi, pitch, n.vel, r, pred, idx, a);   // step's cut, and a replan lost it)
    push(off, sf, id, false, vi, pitch, 0, r, pred, idx, a);
  }
}

constexpr uint8_t kEighths[7] = {16, 12, 8, 6, 4, 2, 1};   // speed_mult x 8
constexpr int kStep = 8 * kTicks;   // a tick is kEighths / kStep of a track's step
int speed_now(int r) { return sc_spd[r] >= 0 && sc_spd[r] <= 6 ? sc_spd[r] : clk[r].speed >= 0 && clk[r].speed <= 6 ? clk[r].speed : 2; }
int64_t ceil_step(int64_t e) { return e <= 0 ? 0 : (e + kStep - 1) / kStep; }
// tick `at` since PLAY in track r's step count, in 1 / kStep
int64_t track_at(int r, int64_t at) { return (at - start_tick) * kEighths[speed_now(r)] + start_step[r] * kStep; }
int master_ticks() { return kStep / kEighths[pat_spd >= 0 && pat_spd <= 6 ? pat_spd : 2]; }
// With a length for each track (ADVANCED) the Rytm starts them all again at the end of the pattern's own length, whatever
// step they are on, also inside one. The tick of the next time, -1 never (INF, or all tracks end there anyway)
int64_t next_restart() {
  if (pat_mode != 1 || pat_len < 2) return -1;
  const int at = start_pos % pat_len;   // (a jump onto the last step misses that end)
  return start_tick + (int64_t)(pat_len - at + (at == pat_len - 1 ? pat_len : 0)) * master_ticks();
}
// The step count track r goes on at then: the first step of a round of the Rytm's track, so the loops keep counting
int64_t restart_step(int r, int64_t at) {
  const int64_t len = rytm_len(r, false), x = ceil_step(track_at(r, at));
  return (x + len - 1) / len * len;
}
Pattern& pred_pattern() { return pred_to == cur->index ? *cur : *nxt; }
bool pred_next() { return pred_to != cur->index && next_sc.said; }
int pred_speed(int r) { return pred_next() ? next_sc.tspd[r] : speed_now(r); }
// the predicted pattern's step it starts at on the Rytm's track, and the first of its own from there on
int pred_first(int r) { return pred_pos % rytm_len(r, pred_next()); }
int pred_from(int r) { return (int)vceil_i(rat_of(track_of(pred_pattern(), r, false)), pred_first(r)); }
// the switch in track r's step count: a slow track may be inside a step of its own
void pred_at(int r) {
  const int64_t e = track_at(r, pred_tick);
  pred_base[r] = (double)e / kStep, pred_abs[r] = ceil_step(e), pred_planned[r] = 0;
}
// ---- the switch prediction: with a pattern queued (2D 02's next, prefetched in nxt), the switch comes at the next
// multiple of the change length (per-track scale mode, CHG > 1) or of the master length, counted at the pattern's speed
// from its step 0 [code: rytm-mods 1033 sc_poll's note]. The new pattern's first steps are planned ahead like any
// other (pred), so its step 0 lands on the Rytm's block, not 2D 03's arrival later; 2D 03 at that frame keeps them,
// anything else drops them and plans the old pattern again from there.
// How far before a switch's frame a step of the old pattern still counts as the one on it. The frame is the box's grid's
// and the steps are their tracks', and the two part by some 100 frames in a bar when the tempo is a little off (it comes
// in tenths of a BPM, and patterns may each have their own): a sixteenth of a sixteenth, less than any track's step.
int64_t at_switch() { return ref.on && ref.period > 16 * kBlkFrames ? (int64_t)(ref.period / 16) : kBlkFrames; }
void drop_prediction(bool miss) {
  if (pred_to < 0) return;
  cancel_ons(-1, INT64_MIN, false, 1);
  for (int r = 0; r < kRytmTracks; ++r) {
    // (P2: planned[] counts the track's own steps; its plan stops before the predicted switch, at most there)
    int64_t v = pred_abs[r] >= 0 ? vceil_i(rat_of(track_of(*cur, r)), pred_abs[r]) : 0;
    if (pred_abs[r] >= 0 && planned[r] > v) planned[r] = v;
    pred_abs[r] = -1, pred_planned[r] = 0;
  }
  pred_to = -1;
  if (miss) ++st.predict_miss;
}
void update_prediction() {
  // (len 1: INF / not a length: no prediction). CHG counts within the length, whose end changes the pattern too
  const int len = pat_len >= 2 ? pat_len : 0, chg = pat_mode == 1 && pat_chg >= 2 ? pat_chg : 0;
  const int to = again_at >= 0 ? cur->index : pat_queued, pos = again_at >= 0 ? 0 : queued_pos;
  const int64_t at = again_at >= 0 ? again_at : queued_at;
  bool want = predict && transport == kPlay && to >= 0 && (again_at >= 0 || (to != cur->index && nxt->index == to)) &&
              (at >= 0 || len || chg) && started && ref.on && ref.period > 0;
  if (!want) {
    if (pred_to >= 0 && !(transport == kPlay && to == pred_to)) drop_prediction(true);
    return;
  }
  const int mt = master_ticks();
  double mper = ref.period * mt / kTicks;   // frames a master step
  double now = (double)fol.to_rytm(stream_now());   // (the box's now: hframes is ahead of it)
  const int64_t told = at >= 0 ? (int64_t)llround(ref.frame_of((double)at / kTicks)) : -1;
  if (told >= 0 && pred_to >= 0 && (llabs(told - pred_frame) > (int64_t)(mper / 2) || pos != pred_pos)) drop_prediction(true);   // another step than thought
  if (pred_to == to) {   // made: kept until its 03 (which comes after the frame), else given up 2 steps past it
    // per pattern poly: a track poly in the next pattern only gets its clock from the 2E's clock part (tick) after the
    // prediction was made: its switch step from then on (nothing of it was planned yet)
    uint16_t nm = mask_of(pred_pattern());
    for (int r = 0; r < kRytmTracks; ++r) {
      StepClock& k = clk[r];
      if (pred_abs[r] < 0 && (nm >> r & 1) && k.on && k.period > 0 && (double)pred_frame > k.last_frame)
        pred_at(r);
    }
    if (now < (double)pred_frame + 2 * mper) return;
    drop_prediction(true), again_at = -1;
    return;
  } else if (pred_to >= 0) {
    drop_prediction(true);
  }
  if (told < 0 && !len && !chg) return;
  double m = (ref.step_at(now) * kTicks - (double)start_tick) / mt + start_pos;
  if (m < 0) m = 0;
  auto after = [&](double from) {
    int64_t l = len ? ((int64_t)(from / len) + 1) * len : INT64_MAX, c = chg ? ((int64_t)(from / chg) + 1) * chg : INT64_MAX;
    return l < c ? l : c;
  };
  int64_t b = told >= 0 ? 0 : after(m);
  // queued close to the boundary: the Rytm refused one queued 1.6 steps before it, so the next one is taken (half a step
  // of room for the link). When it does change here, its 03 starts the pattern
  if (told < 0 && (double)b - m < 2.5) b = after((double)b);
  const int64_t tick = told >= 0 ? at : start_tick + (b - start_pos) * mt, again = next_restart();
  if (told < 0 && again >= 0 && tick > again) return;   // the tracks start again first: asked again after that
  int64_t f = told >= 0 ? told : (int64_t)llround(ref.frame_of((double)tick / kTicks));
  if (told >= 0 && now >= (double)f + 2 * mper) return;   // given up above: not made again
  pred_tick = tick, pred_to = to, pred_frame = f, pred_pos = told >= 0 ? pos : 0;
  ++st.predicted;
  uint16_t nm = mask_of(pred_pattern());   // per pattern poly: the next pattern's seq tracks too (their clock: tick's 2E)
  for (int r = 0; r < kRytmTracks; ++r) {
    StepClock& k = clk[r];
    pred_abs[r] = -1, pred_planned[r] = 0;
    if ((in_mask(r) || (nm >> r & 1)) && k.on && k.period > 0) pred_at(r);
    if (told < 0 || pred_abs[r] < 0) continue;   // told a step ahead: the old pattern may be planned past it
    const int64_t v = vceil_i(rat_of(track_of(*cur, r, false)), pred_abs[r]);
    if (planned[r] > v) planned[r] = v;
  }
  if (told >= 0) cancel_ons(-1, f - at_switch(), true, 2);
}

void replan(int r);
void plan() {
  if (transport != kPlay || !fol.valid || hold) return;
  int64_t horizon = (int64_t)hframes + kBlock + kLookahead;
  update_prediction();
  // per pattern poly: a track is planned from the current pattern while it is a seq track there, and from the
  // predicted one while it is one THERE (a slot that is off, or a released track, plays nothing of the Sidecar's)
  uint16_t nm = pred_to >= 0 && pred_pattern().index == pred_to ? mask_of(pred_pattern()) : 0;
  for (int r = 0; r < kRytmTracks; ++r) {
    bool here = in_mask(r), there = (nm >> r & 1) && pred_abs[r] >= 0;
    if (!here && !there) continue;
    StepClock& c = clk[r];
    if (!c.on || c.period <= 0 || restart[r]) continue;   // (a switch's mark is still to come: the clock is the old pattern's)
    Track* t = here ? track_of(*cur, r, false) : nullptr;
    Track* nt = there ? track_of(pred_pattern(), r, false) : nullptr;
    const int nsp = there ? pred_speed(r) : speed_now(r);
    const double turn = (double)kEighths[speed_now(r)] / kEighths[nsp];   // the clock's steps a step of the next pattern's
    Ratio q = rat_of(t), nq = rat_of(nt);   // P2: the track's own step clock (1:1 FOLLOW)
    double per = c.period * q.den / q.num, nper = c.period * turn * nq.den / nq.num;
    if (t && vq[r].num && (vq[r].num != q.num || vq[r].den != q.den)) replan(r);   // (a ratio changed: continue from there)
    if (t) vq[r] = q;
    // the Rytm's tracks start again (a change comes before that, or on it)
    const int64_t rt = pred_to >= 0 ? -1 : next_restart(), rs = rt >= 0 ? restart_step(r, rt) : 0, rv = vceil_i(q, rs);
    const double rx = rt >= 0 ? (double)track_at(r, rt) / kStep : 0;
    const double rx2 = rt >= 0 ? (double)rs + (double)pat_len * master_ticks() * kEighths[speed_now(r)] / kStep : 0;
    int64_t v0 = vceil_i(q, c.abs);
    if (planned[r] < v0) planned[r] = v0;   // behind the Rytm (a jump, a late start): from its step on
    for (int guard = 0; guard < 32; ++guard) {
      int64_t a = planned[r];
      double x = vpos(q, a);
      if (pred_to >= 0 && pred_abs[r] >= 0 && x >= (double)pred_abs[r] - 1e-9) {
        // the predicted pattern's steps from the switch on, at its own speed (the current pattern's plan stops here)
        int k = pred_from(r) + pred_planned[r];
        double fs = c.frame_of(pred_base[r] + (vpos(nq, k) - pred_first(r)) * turn);
        if (fol.to_host((int64_t)(fs - nper)) - latency > horizon) break;   // a note up to a step early
        of_next = pred_next();
        if (nt) plan_step(pred_pattern(), *nt, r, k, fs, nper, true);
        of_next = false;
        ++pred_planned[r];
        continue;
      }
      if (rt >= 0 && x >= rx - 1e-9) {
        if (a < rv) {
          planned[r] = rv;
          continue;
        }
        if (x >= rx2 - 1e-9) break;   // past the time after that
        x += rx - (double)rs;
      }
      double fs = c.frame_of(x);
      int64_t earliest = fol.to_host((int64_t)(fs - per)) - latency;   // a note up to a step early
      if (earliest > horizon) break;
      if (t) plan_step(*cur, *t, r, vstep(r, a), fs, per, false);   // (the step continued after an SPD change)
      planned[r] = a + 1;
    }
  }
}

int restart_skip[kRytmTracks];   // the new pattern's first step a confirmed prediction has not planned (the restart's tick)
void restart_all() {
  ++seg_gen;   // R1b: a new segment (the predicted pattern's steps were planned in it already)
  for (int r = 0; r < kRytmTracks; ++r)
    restart[r] = true, planned[r] = 0, play_abs[r] = 0, restart_skip[r] = 0, voff[r] = 0, vq[r] = Ratio{0, 1};
  started = false;
  memset(cond_last, 0, sizeof cond_last);   // rui1040: PRE / NEI start false at PLAY and at a switch
}

// E1: FREE's seed for this PLAY (a fixed seed ignores it): new at each PLAY from STOP, kept through a pause and the
// pattern switches, so a replan or a predicted switch inside one PLAY agrees with the first plan
bool seed_held = false;   // tests / the console (seq=seed:hold:N): the next PLAYs keep this FREE seed
void roll_seed() {
  smod_reset();   // R1b: a PLAY from STOP samples its offsets anew
  if (!seed_held) free_seed = (uint32_t)rng_mix((uint64_t)free_seed ^ (uint64_t)now_ms() << 20 ^ hframes);
}
void on_stop() {
  queued_at = again_at = -1;
  drop_prediction(false);
  release(-1);
  unlock_all();   // seq-ux: every locked param back to its base
  for (int r = 0; r < kRytmTracks; ++r)
    clk[r].reset(), restart[r] = true, planned[r] = 0, play_abs[r] = -1, voff[r] = 0, vq[r] = Ratio{0, 1};
  for (Open& o : opens) o.used = false;
  if (dirty) save_now = true;
}

// The Rytm's tracks started again up to tick `at`: the step counts go on from there. A pattern change on that tick is its own
void restarts(int64_t at) {
  for (int64_t t; (t = next_restart()) >= 0 && t <= at;) {
    if ((pred_to >= 0 && pred_tick == t) || queued_at == t) return;
    drop_prediction(false);
    for (int r = 0; r < kRytmTracks; ++r) {
      const int64_t e = track_at(r, t), to = restart_step(r, t);
      start_step[r] = to;   // (start_tick follows below: track_at is not asked again for this track)
      StepClock& c = clk[r];
      if (!c.on || restart[r] || to * kStep == e) continue;
      c.anchor = c.frame_of((double)e / kStep), c.anchor_abs = c.abs = to, c.last_step = (int)to;
      play_abs[r] = to;
      const int64_t v = vceil_i(rat_of(track_of(*cur, r)), to);
      if (planned[r] < v) planned[r] = v;
    }
    start_tick = t, start_pos = 0;
  }
}

// ---- the box's clock
// The tracks' step clocks from sixteenth s16 on frame f (upstream on_ticks): a track of speed m has its step a on the
// sixteenth a / m of the pattern; a mark between two of its steps says nothing to it.
void mark_tracks(int64_t s16, int64_t f16, double per) {
  for (int r = 0; r < kRytmTracks; ++r) {
    StepClock& c = clk[r];
    const int sp = speed_now(r);
    // a step may begin between two sixteenths, and in some patterns all do: the last one that began since the mark before.
    // After a start any mark will do, as the steps wait for it: the step it falls in, from where that began
    const int64_t e = track_at(r, s16 * kTicks), past = e % kStep;
    if (s16 * kTicks < start_tick || (!restart[r] && past >= kTicks * kEighths[sp])) continue;
    const int64_t f = f16 - (int64_t)llround((double)past * per / (kTicks * kEighths[sp]));
    ++st.ticks;
    int jumps = c.jumps;
    double pred = c.on && c.period > 0 ? c.frame_of((double)c.abs + 1) : (double)f;
    bool rs = restart[r];
    c.tick((int)(e / kStep), 1 << 30, sp, (double)f, per, rs);
    c.rytm_len = sc_len[r] >= 1 ? sc_len[r] : pat_len >= 2 ? pat_len : 16;
    restart[r] = false;
    st.err_last = (int32_t)((double)f - pred);
    if (!rs && c.on) {
      int32_t e = st.err_last < 0 ? -st.err_last : st.err_last;
      if (e > st.err_max && c.abs > 2) st.err_max = e;
    }
    if (c.jumps != jumps) {   // the clock moved: what was planned on the old one goes, from the step after this tick
      cancel_ons(r, (int64_t)hframes);
      planned[r] = vfloor_i(rat_of(track_of(*cur, r)), c.abs) + 1;
    }
    if (rs) {
      planned[r] = vceil_i(rat_of(track_of(*cur, r)), c.abs);
      if (planned[r] < restart_skip[r]) planned[r] = restart_skip[r];
      restart_skip[r] = 0;
    }
    started = true;
    play_abs[r] = c.abs;
  }
}
// The sixteenth of the box's grid nearest to now: a switch's report comes within a few ms of its step, either side
int64_t sixteenth_now() {
  if (!ref.on || ref.period <= 0) return last16 < 0 ? 0 : last16;
  double x = ref.step_at((double)stream_now());
  return x < 0 ? 0 : (int64_t)(x + 0.5);
}
// The pattern's own step `pos` falls on tick `at` since PLAY; the marks from there on that came already count again
void place(int64_t at, int pos) {
  start_tick = at, start_pos = pos;
  for (int r = 0; r < kRytmTracks; ++r) start_step[r] = pos % rytm_len(r, false);
  if (transport == kPlay && last16 * kTicks >= at) mark_tracks(last16, last16_f, ref.period);
}

// pos: the pattern's own step; s: the tick since PLAY it starts on, -1 the sixteenth nearest to now; again: the ticks after
// which it starts again, 0 not
void on_switch(int to, int item, int pos, int64_t s, int again) {
  if (s < 0) s = sixteenth_now() * kTicks;
  int64_t f = ref.on ? (int64_t)ref.frame_of((double)s / kTicks) : stream_now();
  ++st.switches;
  int64_t tol = ref.period > 0 ? (int64_t)(ref.period / 2) : 2400;
  bool hit = pred_to == to && pred_pos == pos && f - pred_frame <= tol && pred_frame - f <= tol;
  int skip[kRytmTracks];
  for (int r = 0; r < kRytmTracks; ++r) skip[r] = hit && pred_abs[r] >= 0 ? pred_from(r) + pred_planned[r] : 0;
  if (hit) {   // the predicted switch: its planned steps stay (no longer predicted), the old pattern's go
    cancel_ons(-1, f - at_switch(), true, 2);
    for (int i = 0; i < nev; ++i) ev[i].pred = 0;
    pred_to = -1;
    for (int r = 0; r < kRytmTracks; ++r) pred_abs[r] = -1, pred_planned[r] = 0;
    ++st.predict_ok;
  } else {
    drop_prediction(pred_to >= 0);
    cancel_ons(-1, f - at_switch(), true);   // the old pattern's steps from the switch point on
  }
  if (to != pat_now && to == pat_queued && next_sc.said) {
    pat_len = next_sc.len, pat_spd = next_sc.spd, pat_mode = next_sc.mode, pat_chg = next_sc.chg;
    memcpy(sc_len, next_sc.tlen, sizeof sc_len), memcpy(sc_spd, next_sc.tspd, sizeof sc_spd);
    for (int r = 0; r < kRytmTracks; ++r) clk[r].rytm_len = sc_len[r];
  }
  install(to, item);
  if (to != pat_now) pat_queued = -1, item_queued = -1, queued_at = -1;   // (else it starts again: what waits still does)
  pat_now = to, item_now = item, pat_changed_ms = now_ms();
  rytm_dump::pattern_changed(to);
  restart_all();
  for (int r = 0; r < kRytmTracks; ++r) restart_skip[r] = skip[r];
  midi::switched();
  place(s, pos);
  again_at = again ? s + again : -1;
}

// Track r (-1 every one) planned again from its first step that has not started yet: that step's events and every later
// one's go (by their step), the steps before keep theirs (seqtop: before, a replan between a step's start and its tick's
// arrival - the tick comes up to a round trip late - planned that started step again, a second, late note). The
// predicted next pattern's steps stay (an edit changes the current pattern only).
// P2: a ratio changed since the last plan (SPD, either edit path: the knob, seq=spd): the first step on the new grid plays
// the step that would have played next (voff), so the playhead continues instead of jumping to abs x the new ratio.
void replan(int r) {
  for (int t = 0; t < kRytmTracks; ++t) {
    if (r >= 0 && t != r) continue;
    StepClock& c = clk[t];
    Ratio q = rat_of(track_of(*cur, t)), qo = vq[t];
    bool moved = qo.num && (qo.num != q.num || qo.den != q.den);
    if (!c.on || c.period <= 0 || !fol.valid) {
      cancel_ons(t, (int64_t)hframes);
      if (c.on) {   // (paused, the clock off: a change waits for continue, plan()'s replan then works from its anchor)
        int64_t v = vfloor_i(q, c.abs) + 1;
        if (moved) voff[t] += vfloor_i(qo, c.abs) + 1 - v, vq[t] = q;
        planned[t] = v;
      }
      continue;
    }
    int64_t v = vceil_d(q, c.step_at((double)fol.to_rytm((int64_t)hframes + latency)));   // its micro-0 note not started
    int64_t v1 = vfloor_i(q, c.abs) + 1;
    if (v < v1) v = v1;
    if (moved) {   // the old grid's next step: the first one not planned yet or cut below (its start at / after v's)
      int64_t o = planned[t], o0 = vceil_i(qo, c.abs), oc = vceil_d(qo, vpos(q, v));
      if (o < o0) o = o0;
      if (o > oc) o = oc;
      voff[t] += o - v;
    }
    vq[t] = q;
    cancel_ons(t, fol.to_host((int64_t)c.frame_of(vpos(q, v))) - 1, true, 2);
    planned[t] = v;
  }
}
// The one allocator of a track's slot in the current pattern (fix1051b / fix1053, per pattern poly 2026-10-26): its
// own, a free one, else one that holds no steps and is OFF (a slot that is on is that track's poly track, empty or not;
// a slot holding steps is never taken, on or off). A pattern holds kTracks slots; nullptr: none to be had (four slots
// that hold steps or are on).
Track* slot_for(int r) {
  if (r < 0 || r >= kRytmTracks) return nullptr;
  if (Track* t = track_of(*cur, r, true)) return t;
  for (Track& x : cur->t) {
    if (x.rytm == r || x.on || used_steps(x)) continue;
    log("seq: pattern %c%02d: track %d takes track %d's slot (no steps, not a poly track here)",
        'A' + cur->index / 16 % 8, cur->index % 16 + 1, r + 1, x.rytm + 1);
    track_init(x, r);
    return &x;
  }
  return nullptr;
}
Track* seq_track(int r, bool create) {
  Track* t = track_of(*cur, r, false);
  if (t || !create || !in_mask(r)) return t;
  if ((t = slot_for(r))) return t;
  log("seq: pattern %c%02d: no track slot for track %d (%d sequenced tracks a pattern, all with steps)",
      'A' + cur->index / 16 % 8, cur->index % 16 + 1, r + 1, kTracks);
  return nullptr;
}
void remask(bool rel) {
  uint16_t m = mask_of(*cur), gone = (uint16_t)(mask & ~m);
  if (m == mask) return;
  for (int r = 0; r < kRytmTracks; ++r) {
    if (!(gone >> r & 1)) continue;
    if (rel) release(r);
    apply_locks(r, nullptr);
    memset(slides[r], 0, sizeof slides[r]), slide_any &= (uint16_t)~(1u << r), cur_set[r].n = 0;
  }
  mask = m;
  page_remask(gone);
}
// 2D 0A EDIT. The page, trig and track edits change the steps here. A pattern's are the runtime's, on the records (Q46):
// before a copy or a save what is not saved yet goes out at once, after the others the pattern is read again. SAVE TRACK
// and RELOAD TRACK go to and from the item the Rytm keeps the pattern's saved state under, which the mod says as arg: 0
// while that is this pattern's own (nothing was edited since a pattern change or a save), so there is nothing to move.
// a: <op> <pattern> <track> <ok> <src> <arg x3> <page, the one the Rytm shows>
void copy_track(Track& d, const Track& s) {   // steps, length, defaults, swing; d keeps its Rytm track
  int8_t r = d.rytm;
  d = s;
  d.rytm = r;
}
void on_track_kept(int op, int r, int item) {
  if (r < 0 || !item || item == item_now || mcur->locked) return;
  if (op == kTSave) {
    if (!store::put_track(track_of(*cur, r), item, r)) log("play: track %d not saved for RELOAD TRACK", r + 1);
    return;
  }
  if (!store::get_track(kept_t, item, r)) return log("play: track %d not reloaded: its saved steps do not read", r + 1);
  Track* t = kept_t.on || used_steps(kept_t) ? slot_for(r) : track_of(*cur, r, false);
  ++st.reloads;
  if (!t) return;
  copy_track(*t, kept_t);
  if (undo_t_track == r) undo_t_track = -1, undo_t_kind = 0;
  replan(r);
  mark_dirty();
}
void on_edit(const uint8_t* a, int n) {
  int op = a[0], r = a[2] < kRytmTracks ? a[2] : -1, ok = a[3], src = a[4], pg = n > 8 && a[8] < kMaxPages ? a[8] : 0;
  uint32_t arg = (uint32_t)a[5] | (uint32_t)a[6] << 7 | (uint32_t)a[7] << 14;
  ++st.edits_rytm;
  if (reading() || a[1] != pat_now) return;
  switch (op) {
    case kPCopy: case kPSave:
      if (dirty || cur_saving) save_now = true;
      return;
    case kPPaste: case kPClear: case kPUndo: case kPReload:
      if (op == kPReload) ++st.reloads;
      if (ok || op == kPReload) disarm_undo(cur->index), read_again(item_now);
      return;
    case kTSave: case kTReload:
      on_track_kept(op, r, (int)arg);
      return;
    case kTCopy: {
      if (!ok || r < 0) return;
      const Track* t = track_of(*cur, r);
      if (t) clip_t = *t;
      else track_init(clip_t, r);
      clip_t_valid = true;
      return;
    }
    case kTPaste:
    case kTClear: {
      if (!ok || r < 0 || (op == kTPaste && !clip_t_valid)) return;
      Track* t = op == kTPaste && used_steps(clip_t) ? slot_for(r) : track_of(*cur, r, false);
      if (!t) return;   // nothing here and nothing to paste
      undo_t = *t, undo_t_kind = op == kTPaste ? 2 : 1, undo_t_track = r, undo_t_pat = cur->index;
      if (op == kTPaste) copy_track(*t, clip_t);
      else clear_steps(*t, 0, kMaxSteps);
      replan(r);
      mark_dirty();
      return;
    }
    case kTUndo: {
      if (!ok || r < 0 || undo_t_track != r || undo_t_pat != cur->index || (int)arg != undo_t_kind) return;
      Track* t = slot_for(r);
      if (t) copy_track(*t, undo_t);
      undo_t_track = -1, undo_t_kind = 0;
      ++st.undos;
      replan(r);
      mark_dirty();
      return;
    }
    case kGCopy: {
      if (!ok || r < 0) return;
      const Track* t = track_of(*cur, r);
      for (int i = 0; i < kStepsPerPage; ++i)
        if (t) clip_g[i] = t->step[pg * kStepsPerPage + i];
        else memset(&clip_g[i], 0, sizeof clip_g[i]);
      clip_g_valid = true;
      return;
    }
    case kGPaste:
    case kGClear: {
      if (!ok || r < 0 || (op == kGPaste && !clip_g_valid)) return;
      int kind = op == kGPaste ? 2 : 1;
      Track* t = slot_for(r);
      if (!t) return;
      // seq mode's own gesture: a second paste / clear with no edit since undoes the first (as stock's UNDO PASTE)
      if (src == 1 && undo_g_kind == kind && undo_g_track == r && undo_g_pat == cur->index && undo_g_page == pg &&
          undo_g_edits == st.edits) {
        for (int i = 0; i < kStepsPerPage; ++i) t->step[pg * kStepsPerPage + i] = undo_g[i];
        undo_g_kind = 0;
        ++st.undos;
      } else {
        for (int i = 0; i < kStepsPerPage; ++i) undo_g[i] = t->step[pg * kStepsPerPage + i];
        undo_g_kind = kind, undo_g_track = r, undo_g_pat = cur->index, undo_g_page = pg;
        for (int i = 0; i < kStepsPerPage; ++i)
          if (op == kGPaste) t->step[pg * kStepsPerPage + i] = clip_g[i];
          else memset(&t->step[pg * kStepsPerPage + i], 0, sizeof(Step));
      }
      replan(r);
      mark_dirty();
      undo_g_edits = st.edits;
      return;
    }
    case kGUndo: {
      if (!ok || r < 0 || undo_g_track != r || undo_g_pat != cur->index || (int)arg != undo_g_kind) return;
      Track* t = slot_for(r);
      if (!t) return;
      for (int i = 0; i < kStepsPerPage; ++i) t->step[undo_g_page * kStepsPerPage + i] = undo_g[i];
      undo_g_kind = 0;
      ++st.undos;
      replan(r);
      mark_dirty();
      return;
    }
    case kRCopy:
    case kRPaste:
    case kRClear: {
      uint16_t m = (uint16_t)(arg & 0xFFFF);
      if (!ok || r < 0 || !m) return;   // a stock trig op (src 0) has no mask: not the host's (its trig keys were stock's)
      Track* t = track_of(*cur, r, op != kRCopy);
      if (op == kRCopy) {
        clip_r_n = 0;
        for (int k = 0; k < kStepsPerPage; ++k)
          if (m >> k & 1) {
            if (t) clip_r[clip_r_n] = t->step[pg * kStepsPerPage + k];
            else memset(&clip_r[clip_r_n], 0, sizeof(Step));
            ++clip_r_n;
          }
        return;
      }
      if (!t || (op == kRPaste && !clip_r_n)) return;
      int kind = op == kRPaste ? 2 : 1;
      if (undo_r_kind == kind && undo_r_track == r && undo_r_pat == cur->index && undo_r_page == pg && undo_r_mask == m &&
          undo_r_edits == st.edits) {   // the same gesture again: undone
        int j = 0;
        for (int k = 0; k < kStepsPerPage; ++k)
          if (m >> k & 1) t->step[pg * kStepsPerPage + k] = undo_r[j++];
        undo_r_kind = 0;
        ++st.undos;
      } else {
        int j = 0;
        for (int k = 0; k < kStepsPerPage; ++k)
          if (m >> k & 1) undo_r[j++] = t->step[pg * kStepsPerPage + k];
        undo_r_kind = kind, undo_r_track = r, undo_r_pat = cur->index, undo_r_page = pg, undo_r_mask = m;
        j = 0;
        for (int k = 0; k < kStepsPerPage; ++k) {
          if (!(m >> k & 1)) continue;
          Step& d = t->step[pg * kStepsPerPage + k];
          if (op == kRPaste) d = clip_r[j++ % clip_r_n];
          else memset(&d, 0, sizeof d);
        }
      }
      replan(r);
      mark_dirty();
      undo_r_edits = st.edits;
      return;
    }
    default:
      return;
  }
}

// 2D 04: the Rytm's SCALE. A seq track with its own length follows a change the user made on the Rytm (the first
// report, a resync's, only sets what is known); AUTO follows anyway. The pattern's: the switch prediction's lengths.
void on_scale(const uint8_t* a, int n) {
  ++st.scales;
  int len = a[1] | a[2] << 7, sp = a[3], mode = a[4];
  if (a[0] == kNone) {
    if (n < 7) return;
    pat_len = len, pat_spd = sp, pat_mode = mode, pat_chg = a[5] | a[6] << 7;
    return;
  }
  int r = a[0];
  if (r >= kRytmTracks) return;
  int old = sc_len[r];
  sc_len[r] = len, sc_spd[r] = sp;
  if (len >= 1) clk[r].rytm_len = len;
  if (old < 0 || old == len || now_ms() - pat_changed_ms < 300) return;   // known now, or another pattern's
  Track* t = track_of(*cur, r, false);
  if (t && t->length && in_mask(r) && !reading()) {
    set_length(*t, r, len);   // seq1112: longer -> the new pages copied, as on the Rytm's own track
    mark_dirty();
  }
}
int item_of(const uint8_t* b) {   // hi7 lo7; 3FFF: not named
  int v = b[0] << 7 | b[1];
  return v == kNoItem ? -1 : v;
}

// the pin's silence (46): a pinned track whose voice has nothing of the host's sounding, nothing planned, for kSilentMs
// gets its VCA closed; anything planned opens it at once (planning runs 32 ms ahead of the note, the 46 needs a hop)
void silence_tick(uint32_t ms) {
  uint16_t pm = pins_now(), sil = 0;
  if (!pm) return;
  for (int r = 0; r < kRytmTracks; ++r) {
    if (!(pm >> r & 1)) continue;
    int vi = voice_of(r);
    bool busy = vi >= 0 && (voice::busy(vi, ms) || arp::busy(vi));
    for (int i = 0; i < nev && !busy; ++i) busy = ev[i].track == r;
    if (busy) heard_ms[r] = ms;
    else if (ms - heard_ms[r] >= kSilentMs) sil |= (uint16_t)(1u << r);
  }
  if (sil == silent_sent) return;
  uint8_t b[2] = {(uint8_t)(sil & 0x7F), (uint8_t)(sil >> 7 & 0x1F)};
  send_cmd(kSilentCmd, b, 2);
  silent_sent = sil;
  ++st.silents;
}

// The project's settings (upstream's tracks.txt): the tracks' default poly configs, the record quantise, the pins
constexpr int kKeySettings = settings_rec::kKey, kSettingsBytes = settings_rec::kBytes;
static_assert(kRytmTracks == settings_rec::kTracks && kMaxVoicesCfg == settings_rec::kMost[0] && kAllocs - 1 == settings_rec::kMost[1] &&
              kMaxUnison == settings_rec::kMost[2] && kPolyGroups == settings_rec::kMost[5] && kMaxPadOct == settings_rec::kMost[6]);
void load_settings() {
  uint8_t b[kSettingsBytes];
  quant = 0, pin_extra = 0, pin_seq = true, tracks_dirty = false;
  memset(poly_def, 0, sizeof poly_def);
  if (exb_rec_get(0, kKeySettings, b, sizeof b) != kSettingsBytes || b[0] != 1) return;
  quant = b[1] & 1, pin_seq = b[2] != 0, pin_extra = (uint16_t)((b[3] | b[4] << 8) & 0xFFF);
  for (int r = 0; r < kRytmTracks; ++r) {
    const uint8_t* q = b + 5 + 8 * r;
    PolyCfg& c = poly_def[r];
    c.voices = (uint8_t)clampi(q[0], 0, kMaxVoicesCfg), c.alloc = (uint8_t)(q[1] < kAllocs ? q[1] : 0);
    c.unison = (uint8_t)clampi(q[2], 0, kMaxUnison), c.detune = q[3] & 127, c.spread = q[4] & 127;
    c.group = (uint8_t)clampi(q[5], 0, kPolyGroups), c.oct = (int8_t)clampi((int8_t)q[6], -kMaxPadOct, kMaxPadOct);
    c.chord = q[7] & 1;
  }
}
bool save_settings() {
  uint8_t b[kSettingsBytes] = {1, (uint8_t)quant, (uint8_t)pin_seq, (uint8_t)(pin_extra & 0xFF), (uint8_t)(pin_extra >> 8)};
  for (int r = 0; r < kRytmTracks; ++r) {
    const PolyCfg& c = poly_def[r];
    const uint8_t q[8] = {c.voices, c.alloc, c.unison, c.detune, c.spread, c.group, (uint8_t)c.oct, c.chord};
    memcpy(b + 5 + 8 * r, q, 8);
  }
  return exb_rec_put(0, kKeySettings, b, sizeof b) == 0;
}
void settings_touch() { tracks_dirty = true, tracks_ms = now_ms(); }

void set_seq(int r, bool on) {
  if (r < 0 || r >= kRytmTracks || on == slot_on(r)) return;
  Track* t = on ? slot_for(r) : track_of(*cur, r, false);
  if (!t) page_seq_set(r, on, false);
  if (!t) return log("play: track %d is no seq track: the pattern's %d slots all hold steps or poly tracks", r + 1, kTracks);
  t->on = on ? 1 : 0;
  mark_dirty();
  remask(true);
  page_seq_set(r, on, true);
}
Note new_note(const Track& t, int pitch, int vel) {
  return {(uint8_t)(pitch & 0x7F), (uint8_t)(vel < 1 ? 1 : vel > 127 ? 127 : vel), t.dlen ? t.dlen : (uint16_t)(kSub * 3 / 4), 0, 0};
}
}  // namespace

// ---- what the service calls (play.h), and upstream's own calls the arpeggiator makes (seq.h)
void reset() {
  memset(mbuf, 0, sizeof mbuf);
  for (int i = 0; i < 4; ++i) {                 // (emptied as each is read into: store::begin)
    pbuf[i].index = -1, mbuf[i].item = -1;
    for (Track& t : pbuf[i].t) t.rytm = -1;
  }
  mcur->ready = true;
  job = kNoJob, sav_pending = cur_saving = hold = false;
  clip_g_valid = clip_t_valid = false, clip_r_n = 0;
  disarm_undo(-1);
  for (int r = 0; r < kRytmTracks; ++r) {
    sc_len[r] = sc_spd[r] = -1, heard_ms[r] = 0, pred_abs[r] = -1, pred_planned[r] = 0, restart_skip[r] = 0;
    clk[r].reset(), restart[r] = true, planned[r] = 0, play_abs[r] = -1, voff[r] = 0, vq[r] = Ratio{0, 1};
  }
  next_sc.said = false;
  pat_len = pat_spd = pat_mode = pat_chg = -1, fill = false;
  pin_extra = 0, pin_seq = true, pin_sent = -1, silent_sent = 0xFFFF, arp_pins = 0;
  predict = true, pred_to = -1, started = false;
  fol.reset(), fol.valid = true;
  transport = kStop, hframes = 0, bpm = 0, mask = 0, mask_sent = -1, hello_due = true, mutes = solos = 0;
  ref.reset(), ref_restart = true, start_tick = 0, start_pos = 0, memset(start_step, 0, sizeof start_step), last16 = base16 = -1;
  rec_live = false;
  pat_now = 0, item_now = -1, pat_queued = -1, item_queued = -1, queued_at = again_at = -1, named_asked = false;
  latency = kDefaultLatency, quant = 0, seed_held = false;
  smod_reset(), seg_gen = 0;
  nev = 0, ev_id = 0;
  memset(sounding, 0, sizeof sounding), memset(opens, 0, sizeof opens);
  dirty = save_now = tracks_dirty = full_said = false;
  lset_w = 0, memset(rlk, 0, sizeof rlk), memset(alk_owner, -1, sizeof alk_owner);
  memset(ilk_owner, -1, sizeof ilk_owner), memset(flk_owner, -1, sizeof flk_owner);
  memset(slides, 0, sizeof slides), slide_any = 0;
  memset(poly_def, 0, sizeof poly_def);
  memset(&st, 0, sizeof st);
  page_reset();
}

uint64_t frames() { return hframes; }
double tempo() { return bpm; }
int transport_now() { return transport; }
int pattern_now() { return cur->index; }
uint16_t silenced() { return silenced_now(); }
void set_arp_tracks(uint16_t pins, bool) { arp_pins = (uint16_t)(pins & 0xFFF); }
bool owns_track(int t) { return in_mask(t); }
bool owns_voice(int vi) {
  for (int r = 0; r < kRytmTracks; ++r)
    if ((mask >> r & 1) && voice_of(r) == vi) return true;
  return false;
}
PolyCfg poly_of(int r) { return cfg_of(track_of(*cur, r), r); }
int pad_oct(int vi) {
  for (int r = 0; r < kRytmTracks; ++r)
    if ((mask >> r & 1) && voice_of(r) == vi) return cfg_of(track_of(*cur, r), r).oct;
  return 0;
}
bool beat_map(double* origin, double* per16, int* lat) {
  *lat = latency;
  if (transport != kPlay) return false;
  for (int r = 0; r < kRytmTracks; ++r) {
    const StepClock& c = clk[r];
    if (!c.on || c.period <= 0) continue;
    *per16 = c.period * speed_mult(c.speed);
    *origin = (double)fol.to_host((int64_t)(c.anchor - (double)c.anchor_abs * c.period)) - latency;
    return true;
  }
  return false;
}
const Stats& stats() { return st; }

void set_latency_now(int f) { latency = clampi(f, 0, 4800); }
void set_bpm(double b) {
  if (b > 0 && b != bpm) bpm = b, base16 = -1;
}
bool behind() { return (int64_t)hframes < stream_next() + kAhead; }
int64_t switch_frame() { return transport == kPlay && pred_to >= 0 ? fol.to_host(pred_frame) - latency - kBlock : -1; }
void rewind() {
  int64_t next = stream_next(), h = next - next % kBlock;
  if ((int64_t)hframes > h && (nev || slide_any || arp::stats().running)) return;
  hframes = (uint64_t)h;
}
void transport_to(int s, bool fresh) {
  if (s == kStop) {
    if (transport != kStop) on_stop();
    set_transport(kStop);
  } else if (s == kPause) {
    if (transport == kPlay) {
      release(-1);
      for (StepClock& c : clk) c.on = false;   // continue re-anchors on its first mark
      ref_restart = true;
    }
    set_transport(kPause);
  } else {
    if (transport != kStop && fresh) on_stop(), set_transport(kStop);   // (a start over a play whose stop was not seen)
    if (transport == kStop) {
      restart_all(), roll_seed();
      ref.reset(), ref_restart = true, start_tick = 0, start_pos = 0, memset(start_step, 0, sizeof start_step), last16 = base16 = -1;
    }
    set_transport(kPlay);
  }
}
void mark(int64_t s16, int64_t f) {
  if (transport != kPlay) return;
  // The tempo comes in tenths of a BPM; a stretch of marks at it says more exactly how long a sixteenth is
  double per = tempo_period();
  if (base16 < 0 || s16 < base16) base16 = s16, base16_f = f;
  if (per > 0 && s16 - base16 >= 16) {
    double m = (double)(f - base16_f) / (double)(s16 - base16);
    if (m > per * 0.998 && m < per * 1.002) per = m;
  }
  ref.tick((int)s16, 1 << 30, 2, (double)f, per, ref_restart);
  ref_restart = false;
  last16 = s16, last16_f = f;
  restarts(s16 * kTicks);
  mark_tracks(s16, f, per);
  plan();   // a step 0 after PLAY: at once (late), not a block later
}

void state(const uint8_t* a, int n) {
  ++st.states;
  switch (n ? a[0] : 0) {
    case kPattern: {   // 02 <now> <next> <now's item hi lo> <next's item hi lo> [<the sixteenth since PLAY it starts at, three bytes>
                       // <ticks past that> <the pattern's own step then, hi lo> <its tracks' speeds, two a byte> <their lengths>
                       // <its length lo hi> <speed> <mode> <change length lo hi>]
      if (n < 7 || a[1] > 127) break;
      int item = item_of(a + 3), qitem = item_of(a + 5), q = a[2] > 127 || a[2] == kNone ? -1 : a[2];
      if (a[1] != pat_now && transport == kPlay && a[1] == pat_queued) {
        // the queued pattern became the active one a step before its switch: its 03 follows, which does the change
      } else if (a[1] != pat_now || (hold ? item_now : mcur->item) != item) {   // a change without a switch (stopped, a direct jump): now
        if (transport == kPlay && a[1] != pat_now) {
          drop_prediction(false), cancel_ons(-1, (int64_t)hframes), release(-1), restart_all();
          pat_now = a[1];
          place(sixteenth_now() * kTicks, 0);
        }
        pat_now = a[1], item_now = item;
        pat_changed_ms = now_ms();
        if (mcur->item < 0 && cur->index == pat_now && item >= 0 && dirty) mcur->item = item;   // named: what is there is its
        else install(pat_now, item);
      }
      if (!(transport == kPlay && a[1] == pat_queued && a[1] != pat_now)) {
        pat_queued = q, item_queued = qitem;
        queued_at = n >= 13 && q >= 0 ? (a[7] << 14 | a[8] << 7 | a[9]) * kTicks + a[10] : -1;
        queued_pos = n >= 13 ? a[11] << 7 | a[12] : 0;
        const Scale was = next_sc;
        next_sc.said = n >= 37 && q >= 0;
        if (next_sc.said) {
          auto speed = [](int v) { return v > 6 ? 2 : v; };
          for (int r = 0; r < kRytmTracks; ++r)
            next_sc.tspd[r] = speed(a[13 + r / 2] >> (r & 1 ? 3 : 0) & 7), next_sc.tlen[r] = a[19 + r] ? a[19 + r] : 16;
          next_sc.len = a[31] | a[32] << 7, next_sc.spd = speed(a[33]), next_sc.mode = a[34], next_sc.chg = a[35] | a[36] << 7;
        }
        if (pred_to == pat_queued && (was.said != next_sc.said || (was.said && memcmp(&was, &next_sc, sizeof was))))
          drop_prediction(false);   // planned by another scale
      }
      named_asked = false;
      rytm_dump::pattern_changed(pat_now);
      return;
    }
    case kSwitch:   // 03 <to> <to's item hi lo> <the pattern's own step it starts at, hi lo> [<the sixteenth since PLAY that is,
                    // three bytes> <it starts again after so many ticks / 4> <ticks past the sixteenth>]
      if (n < 6 || a[1] > 127) break;
      on_switch(a[1], item_of(a + 2), a[4] << 7 | a[5],
                n >= 9 ? (a[6] << 14 | a[7] << 7 | a[8]) * kTicks + (n >= 11 ? a[10] : 0) : -1, n >= 10 ? a[9] * 4 : 0);
      return;
    case kScale:
      if (n < 6) break;
      on_scale(a + 1, n - 1);
      return;
    case kEdit:
      if (n < 9) break;
      on_edit(a + 1, n - 1);
      remask(true);
      return;
    case kDirty:   // the box's pattern was written: FILL's guard
      rytm_dump::dirty();
      return;
    case kFill:
      if (n < 2) break;
      fill = a[1] != 0;
      return;
    case kMutes:
    case kSolo: {   // (fix1049: SOLO as MUTE: the tracks it silences)
      if (n < 3) break;
      uint16_t m = (uint16_t)(a[1] | (a[2] & 0x3F) << 7), was = silenced_now();
      if (a[0] == kMutes) mutes = m;
      else solos = m, ++st.solos;
      uint16_t now_muted = (uint16_t)(silenced_now() & ~was);
      for (int r = 0; r < kRytmTracks; ++r)
        if (now_muted >> r & 1) release(r);
      return;
    }
    case kRec:
      if (n < 2) break;
      rec_live = a[1] != 0;
      if (!rec_live)
        for (Open& o : opens) o.used = false;   // (punch-out: a key still held is not rewritten at a later punch-in)
      return;
    case kSeqMode:   // 08 <on> <track>
      if (n < 3) break;
      page_seqmode(a[1] != 0, a[2] < kRytmTracks ? a[2] : -1);
      return;
    default:
      return;
  }
  ++st.ticks_bad;
}

// exb_live's pattern: only for one that has no name yet (after a project's load). Otherwise the mod's 02 and 03 name it:
// LIVE has the pattern on the screen, which for a while after a switch is the one before
void live_item(int item) {
  if (item_now >= 0 || item < 0 || (pat_queued >= 0 && item == item_queued)) return;
  item_now = item;
  if (hold) return install(pat_now, item);
  if (dirty) mcur->item = item, save_now = true;   // edits made before it had a name: its first records
  else install(pat_now, item);
}
void project() {
  struct exb_live lv;
  item_now = exb_live(&lv) == 0 && lv.pattern != kNoItem ? lv.pattern : -1;
  dirty = cur_saving = sav_pending = false;   // the old project's: its records are gone
  nxt->index = -1, mnxt->ready = false;
  if (job == kJobNext) job = kNoJob;
  disarm_undo(-1), clip_g_valid = clip_t_valid = false, clip_r_n = 0;
  page_project();
  release(-1);
  load_settings();
  hold = true;                                // (nothing of the old project's plays on)
  read_begin(kJobCur, pat_now, item_now);
}

bool waiting() { return hold; }
// A project bundle is to have what is edited: true once nothing is left to save. A pattern the mod will not name has no
// records to save it to
bool save_all_now() {
  if (dirty) save_now = true;
  if (tracks_dirty) tracks_ms = now_ms() - kSaveMs;
  return !hold && !sav_pending && !cur_saving && !tracks_dirty && !(dirty && (mcur->item >= 0 || !named_asked));
}
bool jobs() {
  // A record that is not in yet, or not taken, leaves its place as it was: nothing more to do this step
  auto moved = [](const store::Pos& was, const store::Pos& now) { return was.track != now.track || was.page != now.page; };
  if (sav_pending) {
    store::Pos was = sav_at;
    sav_pending = !store::save(*sav, *msav, sav_at);
    if (!sav_pending || moved(was, sav_at)) return true;
    if (job && mld->item == msav->item) {   // wanted back, and its records will not take it: what they have is what there is
      log("play: pattern item %d not saved: no room for its records", msav->item);
      sav_pending = false;
    }
  }
  if (job) {
    store::Pos was = job_at;
    if (!store::load(*ld, *mld, job_at)) return moved(was, job_at);
    uint8_t what = job;
    job = kNoJob;
    if (what == kJobNext) {
      swap_in(nxt, mnxt, ld, mld);
    } else if (ld->index == pat_now) {
      swap_in(cur, mcur, ld, mld);
      bool was_hold = hold;
      entered();
      if (!was_hold) replan(-1);
    }
    return true;
  }
  if (hold) {   // (the pattern it was read for has gone meanwhile)
    read_begin(kJobCur, pat_now, item_now);
    return true;
  }
  if (pat_queued >= 0 && pat_queued != cur->index && !(nxt->index == pat_queued && mnxt->item == item_queued)) {
    nxt->index = -1;
    read_begin(kJobNext, pat_queued, item_queued);
    return true;
  }
  uint32_t ms = now_ms();
  if (cur_saving) {
    store::Pos was = cur_at;
    if (!store::save(*cur, *mcur, cur_at)) {
      if (moved(was, cur_at)) return true;
      if (!full_said) log("play: pattern item %d not saved yet: no room for its records", mcur->item);
      full_said = true;                       // (tried again each step: room may come)
      return false;
    }
    full_said = false;
    cur_saving = false, ++st.saves;
  }
  if (dirty && (save_now || ms - dirty_ms >= kSaveMs)) {
    if (mcur->item >= 0) {
      dirty = save_now = false, cur_saving = true, cur_at = {-1, 0};
      return true;
    }
    save_now = false;
    if (!named_asked) {   // no records without a name: the mod names the pattern (LIVE, or 02 again), then it is saved
      uint8_t b = (uint8_t)cur->index;
      send_cmd(kNameMe, &b, 1);
      named_asked = true;
    }
  }
  if (tracks_dirty && ms - tracks_ms >= kSaveMs) {
    if (save_settings()) tracks_dirty = false;
    else tracks_ms = ms;
  }
  return false;
}
void hello(int) { hello_due = true, mask_sent = pin_sent = -1, page_hello(); }
uint16_t pins() { return pins_now(); }
bool watch() { return pins_now() && silent_sent != pins_now(); }
bool work() {
  return transport == kPlay || nev || slide_any || job || hold || sav_pending || cur_saving || tracks_dirty ||
         (dirty && (mcur->item >= 0 || !named_asked)) || arp::stats().running;
}

void pre_block() {
  int64_t h = (int64_t)hframes;
  voice::at(h);
  if (nev) {
    int64_t due = h + kBlock / 2;   // a block's events at its start: within half a block either way
    // note-offs first (a retrigger of the same pitch then starts after its own end), then a step's locks (seq-ux),
    // then note-ons (they start with their step's locks)
    static const uint8_t kPass[3] = {0, 2, 1};
    for (int pass = 0; pass < 3; ++pass)
      for (int i = 0; i < nev;) {
        Ev& e = ev[i];
        if (e.f < due && e.on == kPass[pass]) {
          if (e.on == 2) apply_set(e.track, &lset[e.note % kLockSets]);
          else if (e.on) note_on(e.vi, e.note, e.vel, e.track);
          else note_off(e.vi, e.note);
          ev[i] = ev[--nev];
        } else {
          ++i;
        }
      }
  }
  slide_tick();   // seqtop X1
  plan();
  arp::block(h);   // (after the events: a chord's off and the next one's on in one block is no gap)
  hframes += kBlock;
}

void tick(uint32_t ms) {
  remask(true);   // per pattern poly: a 33 (a track's machine) since
  arp::tick(ms);
  // per pattern poly, the switch: the Rytm must hear the next pattern's capture before it plays that pattern's first step
  // (or the step plays with the old one). kSwitchLead + the latency before the predicted switch its mask goes out. A miss
  // drops the prediction: the current mask again.
  uint16_t wm = mask;
  if (transport == kPlay && pat_queued >= 0 && pat_queued != cur->index && nxt->index == pat_queued &&
      pred_to == pat_queued && (double)pred_frame - (double)stream_now() <= (double)(kSwitchLead + latency))
    wm = mask_of(*nxt);
  uint16_t pin_x = (uint16_t)(pin_extra | arp_pins);
  int pin_now = pin_x | (pin_seq ? 0 : 1 << 12);
  if (hello_due || mask_sent != wm || pin_sent != pin_now) {   // (3, 4: upstream's clock-only tracks, none here)
    uint8_t b[7] = {(uint8_t)(wm & 0x7F), (uint8_t)(wm >> 7 & 0x1F), (uint8_t)((hello_due ? 2 : 0) | (pin_seq ? 0 : 4)), 0, 0,
                    (uint8_t)(pin_x & 0x7F), (uint8_t)(pin_x >> 7 & 0x1F)};
    send_cmd(kMaskCmd, b, pin_now ? 7 : 3);
    if (wm != mask) ++st.mask_early;
    mask_sent = wm, hello_due = false, pin_sent = pin_now;
    silent_sent = 0xFFFF;   // the pin's silence again after every 2E
    ++st.masks;
  }
  silence_tick(ms);
  page_tick(ms);
}

// A note heard on voice vi, played on `track`: a held trig's step takes it, else recorded while the Rytm records live
bool rytm_live_rec() { return rec_live && transport == kPlay; }
void note(int vi, bool on, int pitch, int vel, int track) {
  if (page_note(vi, on, clampi(pitch, 0, 127), vel)) return;
  if (!rec_live || transport != kPlay || vi < 0 || reading()) return;
  pitch = clampi(pitch, 0, 127);
  int r = in_mask(track) && voice_of(track) == vi ? track : -1;
  for (int t = 0; t < kRytmTracks && r < 0; ++t)
    if (in_mask(t) && voice_of(t) == vi) r = t;
  if (r < 0 || !clk[r].on || clk[r].period <= 0) return;
  Track* t = slot_for(r);
  if (!t) return;
  Ratio q = rat_of(t);   // P2: recorded in the track's own steps
  double x = clk[r].step_at((double)fol.to_rytm(stream_now())) * q.num / q.den;
  if (on) {
    int64_t sa = (int64_t)(x + 0.5 + 1e6) - 1000000;   // the nearest step (floor of x + 0.5)
    int micro = quant ? 0 : clampi((int)((x - (double)sa) * kSub + (x >= (double)sa ? 0.5 : -0.5)), -kSub / 2, kSub / 2);
    if (sa < 0) sa = 0;
    int idx = map_step(*cur, t, r, vstep(r, sa)).index;   // (the step heard there: SPD's offset)
    // CHORD REC OFF (the default): live recording is a mono line. The note still held ends here (its recorded length
    // is cut at this note's start) and its release later records nothing; a note that landed on this very step is
    // replaced, so one pass of live rec never puts two notes on a step. Playing is not touched (poly's own notes).
    if (!cfg_of(t, r).chord)
      for (Open& o : opens) {
        if (!o.used || o.track != r) continue;
        o.used = false;
        Step& s = t->step[o.idx];
        if (o.idx == idx && o.pitch != pitch) {
          remove_pitch(s, o.pitch);
          continue;
        }
        // (from its recorded start to this note's recorded start: no overlap, no gap, whatever the quantise)
        int l = clampi((int)(((double)sa + (double)micro / kSub - o.rx) * kSub + 0.5), 1, 16 * kSub);
        for (int k = 0; k < s.n; ++k)
          if (s.note[k].pitch == o.pitch) s.note[k].len = (uint16_t)l;
      }
    Note n = new_note(*t, pitch, vel);
    n.micro = (int8_t)micro;
    n.fresh = sa >= planned[r] ? 1 : 0;   // its step is not planned yet: not again on top of the pad's own sound
    add_note(t->step[idx], n);
    for (Open& o : opens)
      if (!o.used) {
        o = {true, (int8_t)r, (uint8_t)pitch, idx, x, (double)sa + (double)micro / kSub};
        break;
      }
    ++st.recorded;
    mark_dirty();
  } else {
    for (Open& o : opens) {
      if (!o.used || o.track != r || o.pitch != pitch) continue;
      o.used = false;
      Step& s = t->step[o.idx];
      int l = clampi((int)((x - o.x) * kSub + 0.5), 1, 16 * kSub);
      for (int k = 0; k < s.n; ++k)
        if (s.note[k].pitch == pitch) s.note[k].len = (uint16_t)l;
      mark_dirty();
    }
  }
}

bool edit(const char* p, char* out, int cap) {
  if (cap) out[0] = 0;
  if (strncmp(p, "seq=", 4)) return arp::command(p, out, cap);
  if (reading()) return sniprintf(out, cap, "seq: the pattern is still being read"), true;
  {   // seqtop: the model's own lines (core/seq/xcmd.cpp)
    int xt = -2;
    int rc = command_x(*cur, p, &xt, out, cap);
    if (rc) {
      if (rc > 0) {
        replan(xt);   // (-1: every track)
        mark_dirty();
        if (!strncmp(p, "seq=smod:", 9) && xt >= 0)   // (the offsets sampled under the old setting go too)
          smod_last[xt] = -1, memset(smh[xt], 0, sizeof smh[xt]), memset(sml[xt], 0, sizeof sml[xt]);
      }
      return true;
    }
  }
  if (!strncmp(p, "seq=track:", 10)) {   // seq=track:T:on|off (T 1..12)
    int r = atoi(p + 10) - 1;
    const char* q = strchr(p + 10, ':');
    if (r < 0 || r >= kRytmTracks || !q) return sniprintf(out, cap, "seq=track:T:on|off (T 1..12)"), true;
    bool on = !strcmp(q + 1, "on");
    set_seq(r, on);
    return sniprintf(out, cap, "seq: track %d %s, mask 0x%03x", r + 1, on ? "sequenced" : "stock", mask), true;
  }
  if (!strncmp(p, "seq=pin:", 8)) {   // seq=pin:T:on|off: more pinned tracks (a poly track the Rytm sequences)
    int r = atoi(p + 8) - 1;
    const char* q = strchr(p + 8, ':');
    if (r < 0 || r >= kRytmTracks || !q) return sniprintf(out, cap, "seq=pin:T:on|off (T 1..12)"), true;
    pin_extra = (uint16_t)(!strcmp(q + 1, "on") ? pin_extra | 1u << r : pin_extra & ~(1u << r));
    settings_touch();
    return sniprintf(out, cap, "seq: pinned 0x%03x (seq tracks %s)", pins_now(), pin_seq ? "pinned" : "not pinned"), true;
  }
  if (!strncmp(p, "seq=pinseq:", 11)) {   // the seq tracks' pin (on by default)
    pin_seq = strcmp(p + 11, "off") != 0;
    settings_touch();
    return sniprintf(out, cap, "seq: seq tracks %s, pinned 0x%03x", pin_seq ? "pinned" : "not pinned", pins_now()), true;
  }
  if (!strncmp(p, "seq=swing:", 10)) {   // seq=swing:T:N (50..80; 50 straight)
    int r = atoi(p + 10) - 1;
    const char* q = strchr(p + 10, ':');
    Track* t = q ? slot_for(r) : nullptr;
    if (!t) return sniprintf(out, cap, "seq=swing:T:50..80"), true;
    int v = clampi(atoi(q + 1), 50, 80);
    t->swing = (uint8_t)(v > 50 ? v : 0);
    replan(r);
    mark_dirty();
    return sniprintf(out, cap, "seq: track %d swing %d%%", r + 1, v), true;
  }
  if (!strncmp(p, "seq=step:", 9)) {   // seq=step:T:S:PITCH[:VEL]: a note on step S (1..) of track T (tests, the console)
    int r = atoi(p + 9) - 1;
    const char* q = strchr(p + 9, ':');
    const char* q2 = q ? strchr(q + 1, ':') : nullptr;
    int si = q ? atoi(q + 1) - 1 : -1;
    Track* t = q2 && si >= 0 && si < kMaxSteps ? slot_for(r) : nullptr;
    if (!t) return sniprintf(out, cap, "seq=step:T:S:PITCH[:VEL]"), true;
    const char* q3 = strchr(q2 + 1, ':');
    add_note(t->step[si], new_note(*t, atoi(q2 + 1), q3 ? atoi(q3 + 1) : t->dvel));
    replan(r);
    mark_dirty();
    return sniprintf(out, cap, "seq: track %d step %d: %d notes", r + 1, si + 1, t->step[si].n), true;
  }
  if (!strncmp(p, "seq=cond:", 9)) {   // rui1040: seq=cond:T:S:C - step S (1..) of track T, the COND knob's C (0 none,
    int r = atoi(p + 9) - 1;            // 1..8 FILL !FILL PRE !PRE NEI !NEI 1ST !1ST, 9..43 1:2 .. 8:8, 44..142 1..99 %)
    const char* q = strchr(p + 9, ':');
    const char* q2 = q ? strchr(q + 1, ':') : nullptr;
    int si = q ? atoi(q + 1) - 1 : -1;
    Track* t = q2 && si >= 0 && si < kMaxSteps ? slot_for(r) : nullptr;
    if (!t) return sniprintf(out, cap, "seq=cond:T:S:C (C 0..%d)", kCondKnob - 1), true;
    cond_knob_set_i(t->step[si], atoi(q2 + 1));
    replan(r);
    mark_dirty();
    char b[12];
    return sniprintf(out, cap, "seq: track %d step %d: %s", r + 1, si + 1, cond_text(t->step[si], b, sizeof b)), true;
  }
  if (!strncmp(p, "seq=len:", 8)) {   // seq=len:T:N: track T's own length (0 AUTO: the Rytm track's)
    int r = atoi(p + 8) - 1;
    const char* q = strchr(p + 8, ':');
    Track* t = q ? slot_for(r) : nullptr;
    if (!t) return sniprintf(out, cap, "seq=len:T:0..%d", kMaxSteps), true;
    set_length(*t, r, atoi(q + 1));
    replan(r);
    mark_dirty();
    return sniprintf(out, cap, "seq: track %d length %d", r + 1, t->length), true;
  }
  if (!strncmp(p, "seq=predict:", 12)) {
    predict = strcmp(p + 12, "off") != 0;
    if (!predict) drop_prediction(false);
    return sniprintf(out, cap, "seq: switch prediction %s", predict ? "on" : "off"), true;
  }
  if (!strncmp(p, "seq=quant:", 10)) {
    quant = atoi(p + 10) ? 1 : 0;
    settings_touch();
    return sniprintf(out, cap, "seq: record quantise %s", quant ? "1/16" : "OFF (micro kept)"), true;
  }
  if (!strncmp(p, "seq=lock:", 9)) {   // seq=lock:T:S:P:V - step S (1..) of track T locks param P (1..16 P1..P16,
                                        // 17..20 FX1 P2..P5, 21..24 FX2's, 25..28 INSERT A P1..P4,
                                        // 29..32 INSERT B's, 33..37 the arp's MODE SPD RNG GATE SWNG, 0.5.0 65 + w the Rytm's own
                                        // word w: kLockRytm) to V (0..127; the arp's their knob's index); V -1: that lock removed
    int a[4] = {0, 0, 0, 0}, k = 0;
    const char* q = p + 9;
    for (; k < 4 && *q; ++k) {
      a[k] = atoi(q);
      q = strchr(q, ':');
      if (!q) { ++k; break; }
      ++q;
    }
    int r = a[0] - 1, si = a[1] - 1, prm = a[2] - 1;
    Track* t = k == 4 && si >= 0 && si < kMaxSteps && lock_param_ok(prm) ? slot_for(r) : nullptr;
    if (!t) return sniprintf(out, cap, "seq=lock:T:S:P:V (P 1..16 the machine's, 17..24 FX1 / FX2 P2..P5, 25..32 INSERT A / B P1..P4, 33..37 ARP MODE SPD RNG GATE SWNG, 65 + w the Rytm's word w (66..72 LFO, 90..106 FILTER AMP); V 0..127, -1 off)"), true;
    Step& st_ = t->step[si];
    bool ok = a[3] < 0 ? clear_lock(st_, prm) : set_lock(st_, prm, clampi(a[3], 0, 127) << 7);
    replan(r);
    mark_dirty();
    return sniprintf(out, cap, "seq: track %d step %d: %d locks%s", r + 1, si + 1, st_.nl, ok ? "" : " (unchanged)"), true;
  }
  if (!strncmp(p, "seq=clear:", 10)) {
    Track* t = track_of(*cur, atoi(p + 10) - 1, false);
    if (t)
      for (Step& s : t->step) s.n = 0, s.nl = 0;
    mark_dirty();
    return sniprintf(out, cap, "seq: track cleared"), true;
  }
  if (!strncmp(p, "seq=seed:", 9)) {   // E1: seq=seed:free | seq=seed:N (0..9999, fixed) - the pattern's seed;
                                        // seq=seed:hold:N - FREE's seed held at N over PLAYs (tests, A/B listening)
    const char* q = p + 9;
    if (!strncmp(q, "hold:", 5)) {
      free_seed = (uint32_t)atoi(q + 5), seed_held = true;
      return sniprintf(out, cap, "seq: FREE seed held at %lu", (unsigned long)free_seed), true;
    }
    if (!strcmp(q, "free")) cur->seed_fixed = 0, cur->seed = 0, seed_held = false;   // (no seed block: v2 / v3 again)
    else if (*q >= '0' && *q <= '9') cur->seed_fixed = 1, cur->seed = (uint16_t)clampi(atoi(q), 0, 9999);
    else return sniprintf(out, cap, "seq=seed:free|0..9999|hold:N"), true;
    replan(-1);
    mark_dirty();
    if (cur->seed_fixed) return sniprintf(out, cap, "seq: pattern seed %d (fixed)", cur->seed), true;
    return sniprintf(out, cap, "seq: pattern seed FREE"), true;
  }
  if (!strncmp(p, "seq=tseed:", 10)) {   // E1: seq=tseed:T:follow | seq=tseed:T:N (its own) | seq=tseed:T:same:0|1
    int r = atoi(p + 10) - 1;
    const char* q = strchr(p + 10, ':');
    Track* t = q && r >= 0 && r < kRytmTracks ? slot_for(r) : nullptr;
    if (!t) return sniprintf(out, cap, "seq=tseed:T:follow|0..9999|same:0|1"), true;
    ++q;
    if (!strcmp(q, "follow")) t->seed_own = 0, t->seed = 0;
    else if (!strncmp(q, "same:", 5)) t->seed_same = atoi(q + 5) ? 1 : 0;
    else if (*q >= '0' && *q <= '9') t->seed_own = 1, t->seed = (uint16_t)clampi(atoi(q), 0, 9999);
    else return sniprintf(out, cap, "seq=tseed:T:follow|0..9999|same:0|1"), true;
    replan(r);
    mark_dirty();
    return sniprintf(out, cap, "seq: track %d seed %s%d%s", r + 1, t->seed_own ? "" : "follows the pattern's, ",
                     t->seed_own ? t->seed : cur->seed, t->seed_same ? " (same every loop)" : ""), true;
  }
  if (!strncmp(p, "seq=poly:", 9)) {   // E0: seq=poly:T (show) | seq=poly:T:auto | seq=poly:T:voices=N,alloc=reassign|
                                        // rotate|reset,unison=N,detune=N,spread=N,group=N (any of them: inst_alloc.h parse_cfg)
    int r = atoi(p + 9) - 1;
    const char* q = strchr(p + 9, ':');
    if (r < 0 || r >= kRytmTracks)
      return sniprintf(out, cap, "seq=poly:T[:auto|voices=0..8,alloc=reassign|rotate|reset,unison=1..8,detune=0..127,spread=0..127,group=0..4,oct=-3..3,chord=0..1]"), true;
    Track* t = q ? slot_for(r) : track_of(*cur, r, false);
    PolyCfg c = cfg_of(t, r);
    if (q) {
      char err[80];
      if (!inst::parse_cfg(q + 1, &c, err, sizeof err)) return sniprintf(out, cap, "seq=poly: %s", err), true;
      if (!t) return sniprintf(out, cap, "seq: no free seq track slot for track %d", r + 1), true;
      t->poly = c, poly_def[r] = c;
      settings_touch();
      mark_dirty();
    }
    int n = sniprintf(out, cap, "seq: track %d poly ", r + 1);
    if (n < cap) inst::describe(c, nullptr, -1, out + n, cap - n);
    return true;
  }
  return sniprintf(out, cap, "seq: not a line this build knows"), true;
}

}  // namespace seq
}  // namespace core

#include "seq_page.h"   // the SEQ page and NOTE EDIT, on the state above
