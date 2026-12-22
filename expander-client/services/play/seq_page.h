// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/seq_page.h - the SEQ page's and NOTE EDIT's half of upstream core/seq/seq.cpp (sidecar-firmware ace19d7):
// the keys, the encoders, the questions, NOTE EDIT, the LEDs and what the page shows. It works on the sequencer's own
// state, so seq.cpp includes it once, at its end; the page itself is drawn elsewhere, from a copy (page.h). Kept close to
// upstream, as seq.cpp is. What differs:
//   - Upstream asks the console for PRINT RND and the Pi's touch editor for its undo history; both are here.
//   - A pattern still being read takes no edits.
//   - LATENCY is shown and not turned: it is CLOCK's lead.
#include "fx/insert.h"
#include "fx/send_fx.h"
#include "page.h"
#include "ui/page.h"

namespace core {
namespace ui {
namespace {
struct ListKnob {
  uint32_t turn_ms = 0, step_ms = 0;   // the last report, the last step
  int acc = 0;                         // the counts since the last step, signed as the turn
};
ListKnob list_knobs[9];   // A..H, DATA
}  // namespace

int list_turn(int e, int delta, int n) {
  if (!delta) return delta;
  const int dir = delta > 0 ? 1 : -1;
  if (e < 0 || e > 8) return dir;
  ListKnob& k = list_knobs[e];
  const uint32_t ms = now_ms();
  const bool rest = ms - k.turn_ms >= kListRestMs;
  k.turn_ms = ms;
  if (rest || (k.acc > 0) != (delta > 0)) k.acc = 0;
  k.acc += delta;
  const bool at_once = rest && !(n > 0 && n <= kListSmall);   // (a small list: a touch after a rest is no step)
  if (!at_once && ((k.acc < 0 ? -k.acc : k.acc) < kListCounts || ms - k.step_ms < kListGapMs)) return 0;
  k.acc = 0, k.step_ms = ms;
  return dir;
}

int list_turn_long(int e, int delta) {
  return list_turn(e, delta) * ((delta < 0 ? -delta : delta) >= kListFastCounts ? kListFast : 1);
}

}  // namespace ui

namespace seq {
namespace {
struct Ui {
  int track = 0;
  int page = 0;
  bool follow = true;
  uint16_t held = 0;
  uint32_t held_ms[16];
  bool held_used[16], held_first[16];
  bool page_held = false, page_used = false;
  int sel = 0;
  int touched = -1;
  uint8_t chord[kNotes], chord_vel[kNotes];
  int chord_n = 0;
  uint32_t chord_ms = 0;
  uint8_t leds[16];
  // seq-ux (1036): the prompt the SEQ page shows (YES / NO), the lock page while trigs are held (hold trig + SRC ..),
  // the page opened by the Rytm's TRK + TRIG (rui1037; rui1036's FUNC + LFO; NO there closes it again)
  int prompt = 0, prompt_track = -1, prompt_sel = 0, prompt_n = 0, prompt_locks = 0;
  int prompt_pat = -1;   // fix1028 review: the pattern the track's menu / OFF / RESTORE was asked in
  uint32_t off_hint_ms = 0;   // R2: B turned down on a poly track (footer hint for a while)
  int lockpg = -1;
  bool view_opened = false;
  bool preview_yes = false;   // rui1037: YES's press played the held steps: its release is ours too
  // rui1050: the TRIG view's pages (seq.h kTv* without a held trig, kSv* with one; TRIG cycles them), FUNC held (the
  // SEQ page catches it), the lock page's encoder pushes (a long one: that knob's COND; FUNC + one: its SLIDE), a
  // transient footer
  int tv = 0, sv = 0;
  bool func = false;
  uint8_t push_down = 0, push_done = 0;
  uint32_t push_ms[8];
  int cond_e = -1;
  char msg[28];
  uint32_t msg_ms = 0;
  bool leds_sent = false;
  uint8_t pleds[4];
  bool pleds_sent = false, pleds_stock = true;
  uint32_t leds_ms = 0;
  // U1 NOTE EDIT (below ui_key): on, the highlighted note (step idx, pitch; -1 none), the track and pattern it is of, the
  // selection (a pitch bitmap a step) and its count, a counter that moves on every change (the touchscreen)
  bool ne = false;
  int ne_idx = -1, ne_pitch = -1, ne_track = -1, ne_pattern = -1, ne_nsel = 0;
  uint32_t ne_gen = 0;
  uint32_t ne_sel[kMaxSteps][4];
  uint32_t ne_edits = 0;               // review round 1: st.edits when the selection was last pruned
  int ne_undo_e = -1;                  // the gesture of the last undo level (a knob, -2 a fill, -3 a delete), its time,
  uint32_t ne_undo_ms = 0;             // track, pattern and the highlight after it (round 2: one level a gesture)
  int ne_undo_r = -1, ne_undo_p = -1, ne_undo_key = -1;
  uint32_t ne_del_ms = 0;              // FUNC + NO asked (more than one note): its time | 1, how many
  int ne_del_n = 0;
  uint32_t msg_dur = 2500;             // the transient footer's time
} ui;
// NOTE EDIT's undo: the track before the gesture running and after the last one
Track ne_pre, ne_after;
bool ne_after_on = false;
int ne_after_r = -1, ne_after_p = -1;

constexpr uint32_t kTapMs = 450, kChordGapMs = 60;
constexpr uint8_t kTrigLedsCmd = 0x34;
// The trig and PAGE keys' LEDs, in the Rytm's palette: a step with locks magenta (a colour stock never lights the trig
// keys in), a lock trig (locks, no notes) dim magenta, NOTE EDIT's selection green
constexpr uint8_t kLedOff = 0, kLedBeyond = 2, kLedNote = 47, kLedChord = 79, kLedPlay = 111, kLedHeld = 63,
                  kLedPageDim = 43, kLedPageOn = 47, kLedLock = 95, kLedLockOnly = 85, kLedNeSel = 27;
// ---- the Rytm's seq mode (GRID REC on a poly track). Its report is taken once it has stood kSeqOpenMs, so that a blip
// (another track, or off, and back) changes nothing
bool seqmode = false;
int seqmode_track = -1;
bool we_opened = false;         // the page was asked for by seq mode
constexpr uint32_t kSeqOpenMs = 150;
int seqopen_track = -2;         // what the Rytm reported, not applied yet: a track, -1 off, -2 none
uint32_t seqopen_ms = 0;
int npages_of(int len) { return (len + kStepsPerPage - 1) / kStepsPerPage; }
int ui_track() { return seqmode && seqmode_track >= 0 ? seqmode_track : ui.track; }
bool seq_shown() { return ui::remote_seq(); }
void ne_leave();
void ne_cover_outside();
void start_empty(int r);
void say(const char* m, uint32_t dur = 2500);   // a footer for dur ms

// ---- the undo history: upstream's pi/ui/seq_touch.cpp's, kept to what the Rytm's keys reach (no redo)
constexpr int kUndo = 24;       // levels, shared by the tracks
struct Level {
  int track, pattern;           // -1 free
  uint32_t age;
  Track t;
};
Level levels[kUndo];
uint32_t level_age = 0;
void undo_clear() {
  for (Level& l : levels) l.track = -1;
}
void undo_save(int r, int pattern, const Track& t) {
  Level* to = &levels[0];       // a free one, else the oldest
  for (Level& l : levels)
    if (to->track >= 0 && (l.track < 0 || l.age < to->age)) to = &l;
  to->track = r, to->pattern = pattern, to->age = ++level_age;
  memcpy(&to->t, &t, sizeof t);
}
bool undo_take(int r, int pattern, Track& t) {
  Level* from = nullptr;
  for (Level& l : levels)
    if (l.track == r && l.pattern == pattern && (!from || l.age > from->age)) from = &l;
  if (!from) return false;
  memcpy(&t, &from->t, sizeof t);
  from->track = -1;
  return true;
}

// fix1028 review: the poly track's menu, its OFF and RESTORE questions are about a track of one pattern - another
// pattern (a switch, a load) or the track no poly track now (the console, POLY CONFIG, a Rytm machine) drops them, so
// their YES / NO never acts on another pattern's track
void prompt_drop_stale() {
  if (ui.prompt != kPromptMenu && ui.prompt != kPromptOff && ui.prompt != kPromptRestore) return;
  if (cur && ui.prompt_pat == cur->index && in_mask(ui.prompt_track)) return;
  ui.prompt = 0;
}
Track* ui_track_data(bool create) { return create ? slot_for(ui_track()) : track_of(*cur, ui_track(), false); }
void fill_default(Track& t, Step& s, bool last_chord = true) {
  s.n = 0, s.flags = 1, s.prob = 100, s.strum = 0, s.chd = 0, s.inv = 0;
  if (last_chord && ui.chord_n)
    for (int i = 0; i < ui.chord_n; ++i) add_note(s, new_note(t, ui.chord[i], ui.chord_vel[i]));
  else
    add_note(s, new_note(t, t.dnote, t.dvel));
}
void toggle(int k) {
  Track* t = ui_track_data(true);
  if (!t) return;
  int idx = ui.page * kStepsPerPage + k;
  if (idx >= kMaxSteps) return;
  Step& s = t->step[idx];
  if (s.n || s.nl) memset(&s, 0, sizeof s);   // a trig off takes its locks (seq-ux) and every seqtop extra with it
  else fill_default(*t, s);
  mark_dirty();
}
// d: the report's counts, l: the same report's list step (ui::list_turn, once a report), for the lists: CHD, INV, SEL
void edit_step(Track& t, Step& s, int e, int d, bool func, int l = 0) {
  // an empty step's first turn: the track's default note (dbg: a chord made by turning starts from C3 / dnote, not from
  // whatever was played last; a tap still takes the last chord played, the pads under a held trig their own notes)
  if (!s.n && e != 7) fill_default(t, s, false);
  int lo = 0, hi = s.n;   // the notes edited: every one (SEL 0) or the selected
  if (ui.sel > 0 && ui.sel <= s.n) lo = ui.sel - 1, hi = ui.sel;
  switch (e) {
    case 0:   // M1: QNT EDIT / PLAY - by scale degree (FUNC: by semitone); else by semitone (FUNC: by octave)
      for (int k = lo; k < hi; ++k)
        s.note[k].pitch = (uint8_t)(cur->qnt && cur->scale && !func ? degree_move(s.note[k].pitch, cur->key, cur->scale, d)
                                                                    : clampi(s.note[k].pitch + d * (func && !(cur->qnt && cur->scale) ? 12 : 1), 0, 127));
      if (hi - lo == 1) t.dnote = s.note[lo].pitch;
      break;
    case 1:
      for (int k = lo; k < hi; ++k) s.note[k].vel = (uint8_t)clampi(s.note[k].vel + d * (func ? 8 : 1), 1, 127);
      break;
    case 2:
      for (int k = lo; k < hi; ++k)
        s.note[k].len = (uint16_t)clampi(s.note[k].len + d * (func ? kSub : kSub / 16), 1, 16 * kSub);
      t.dlen = s.note[lo].len;
      break;
    case 3:
      for (int k = lo; k < hi; ++k) s.note[k].micro = (int8_t)clampi(s.note[k].micro + d * (func ? 12 : 2), -kSub, kSub);
      break;
    case 4:
    case 5: {
      int low = 127;
      for (int k = 0; k < s.n; ++k) low = s.note[k].pitch < low ? s.note[k].pitch : low;
      uint8_t x[kNotes];   // the root under the lowest note: the inversion's lowest interval below it
      int key = cur->key, scale = cur->qnt ? cur->scale : 0;   // M1: QNT on - diatonic chords in the pattern's scale
      int root = low - (poly::expand(60, {s.chd, s.inv, 0, 0}, x) ? x[0] - 60 : 0);
      if (scale) {   // the scale root whose chord starts on the lowest note (else the lowest note itself)
        root = quantise(low, key, scale);
        for (int k = 0; k < 12; ++k) {
          int c = degree_move(quantise(low, key, scale), key, scale, -k);
          if (diatonic_chord(c, s.chd, s.inv, key, scale, x) && x[0] == low) {
            root = c;
            break;
          }
        }
      }
      int chd = s.chd, inv = s.inv;
      if (!l) break;
      if (e == 4) chd = clampi(chd + l, 0, poly::kChords - 1);
      else inv = clampi(inv + l, 0, poly::kInvs - 1);
      set_chord_in(s, root, chd, inv, s.note[0].vel, s.note[0].len, s.strum, key, scale);
      ui.sel = 0;
      break;
    }
    case 6:
      apply_strum(s, clampi(s.strum + d * (func ? 8 : 2), -kSub / 2, kSub / 2));
      break;
    case 7:
      ui.sel = clampi(ui.sel + l, 0, s.n);
      break;
  }
}

// ---- seq-ux (1036): the prompts, the lock pages
// Can Rytm track r be a seq track: 1 its machine is a Sidecar machine (E0: every one - the note machines' pools, the
// instance pool's PLAITS / DAISYSP / JUNO / user machines, DSP SAMPLE mono; unknown before the Rytm's 33
// too), 0 an analog machine. (2 and 3, JUNO and the other mono machines before E0, are no longer answered.)
int can_seq(int r) {
  int vb = ui::remote_track_machine(r);
  if (vb < 0) return 1;
  return vb == 0x7F ? 0 : 1;
}
// The lock page's encoder e: the param it locks (-1 none). SRC A..H = P1..P8, SMPL = P9..P16, FX A..D = FX1 P2..P5,
// E..H = FX2's; FLTR A..E = the arp's MODE SPD RNG GATE SWNG (the Rytm's own filter is not locked here); TRIG, AMP and LFO lock
// nothing on the host (the Rytm's analog side, its own LFO).
int lock_param_of(int pg, int e) {
  if (e < 0 || e > 7) return -1;
  // 0.5.0 (rytm-param-mod 5.4): the Rytm's own words as its pages have them (kLockRytm + w): FLTR's F G H FRQ RES ENV
  // (A..E the arp's), AMP ATK HLD DEC OVR DEL REV PAN VOL, LFO SPD MUL FAD (DST) WAV SPH MOD DEP; a pinned track's
  // envelope words none (the host's envelope plays them)
  static const int8_t kFltrW[3] = {30, 31, 25}, kAmpW[8] = {33, 34, 35, 36, 40, 41, 38, 37}, kLfoW[8] = {5, 1, 6, -1, 2, 7, 3, 8};
  int rw = pg == kLpFltr && e >= kArpLocks ? kFltrW[e - kArpLocks] : pg == kLpAmp ? kAmpW[e] : pg == kLpLfo ? kLfoW[e] : -1;
  if (rw > 0) return (pins_now() >> ui_track() & 1) && rytm_env_word(rw) ? -1 : kLockRytm + rw;
  if (pg == kLpFltr) return e < kArpLocks ? kLockArp + e : -1;
  if ((pg == kLpSrc || pg == kLpSmpl) && ui::remote_track_smpl(ui_track())) {   // 0.5.0: SAMPLER's page 1, page 2 empty
    static const int8_t kDt[8] = {10, 12, 13, 11, 8, 9, 14, 15};   // SMP STRT END PLAY / TUNE FINE LOOP LEV (page_wave.cpp kDspsPageDt)
    return pg == kLpSrc ? kDt[e] : -1;
  }
  return pg == kLpSrc ? e : pg == kLpSmpl ? 8 + e : pg == kLpFx && e / 4 < fx::kSlots ? kLockFx + e : pg == kLpIns ? kLockIns + e
                                                                                                             : -1;
}
// The value a held step's lock of param starts from: the Rytm's (the SRC view's 2A, else the voice's own) / the FX
// knob's, 14 bits
int base_value(int r, int param) {
  if (param < 16) return ui::remote_track_param(r, param) << 7;
  if (rytm_lock(param)) return 64 << 7;   // the Rytm's own word: its value is the Rytm's, not known here (the middle)
  if (arp_lock(param)) {   // the track's sound's
    arp::Cfg c = arp::get(r);
    const uint8_t f[kArpLocks] = {c.mode, c.speed, c.range, c.gate, c.swing};
    return f[param - kLockArp] << 7;
  }
  if (param >= kLockIns && param < kLockIns + 8) {   // fx-ins: the insert's knob (core/fx/insert.h)
    int vi = voice_of(r);
    return vi >= 0 && vi < kVoices ? ins::param(vi, (param - kLockIns) / 4, (param - kLockIns) % 4) << 7 : 0;
  }
  int j = param - kLockFx, sl = j / 4, k = 2 + j % 4;
  if (sl >= fx::kSlots) return 0;
  return fx::control.knob[sl][k] << 7;
}
void lock_turn(int e, int d, bool func) {
  int r = ui_track(), prm = lock_param_of(ui.lockpg, e);
  if (prm < 0) return;
  Track* t = ui_track_data(true);
  if (!t) return;
  for (int k = 0; k < 16; ++k) {
    if (!(ui.held >> k & 1)) continue;
    Step& s = t->step[ui.page * kStepsPerPage + k];
    int cur_v = lock_of(s, prm);
    if (cur_v < 0) cur_v = base_value(r, prm);
    int nv = clampi((cur_v >> 7) + d * (func ? 8 : 1), 0, lock_top(prm)) << 7;
    if (set_lock(s, prm, nv)) ++st.locks_set;
    ui.held_used[k] = true;
  }
  mark_dirty();
}
void lock_clear(int prm) {   // the held steps' lock of prm (-1 every one)
  Track* t = ui_track_data(false);
  if (!t) return;
  for (int k = 0; k < 16; ++k) {
    if (!(ui.held >> k & 1)) continue;
    Step& s = t->step[ui.page * kStepsPerPage + k];
    if (prm < 0) s.nl = 0, s.slide = 0;
    else clear_lock(s, prm);
    ui.held_used[k] = true;
  }
  mark_dirty();
}
void close_view() {   // back to the Rytm's screen (the page TRK + TRIG opened)
  ui.view_opened = false, ui.prompt = 0, ui.lockpg = -1;
  if (ui::remote_open() && !seqmode) ui::remote_request(false);
}
void menu_dir(int d);   // rui1050 (below)
void menu_print();
void prompt_answer(bool yes) {
  prompt_drop_stale();   // fix1028 review (install / remask drop it too: belt and braces)
  int r = ui.prompt_track, kind = ui.prompt;
  ui.prompt = 0;
  if (!kind) return;
  if (kind == kPromptMenu) {   // UX review S2: the track's menu
    if (!yes) return;
    if (ui.prompt_sel == kMenuOff) ui.prompt = kPromptOff, ui.prompt_pat = cur->index;   // TURN OFF: asked (its steps stay on the card)
    else if (ui.prompt_sel == kMenuLen || ui.prompt_sel == kMenuQnt) ui.touched = ui.prompt_sel;   // LENGTH (C) / QUANTISE (D): shown
    else if (ui.prompt_sel == kMenuDir) menu_dir(1), ui.prompt = kPromptMenu;   // rui1050: PLAY MODE, the menu stays
    else if (ui.prompt_sel == kMenuPrint) menu_print();                        // rui1050: PRINT RND
    return;
  }
  if (yes && kind == kPromptMake) {
    // fix1028 (the user's "Ask on make"): its slot's kept notes (an earlier TURN OFF) - asked about once it is on
    // (review: the notes within its length - what plays - and the steps that hold locks only)
    const Track* k = track_of(*cur, r, false);
    int kept = 0, locks = 0, len = k ? eff_len(k, r) : 0;
    for (int i = 0; k && i < len && i < kMaxSteps; ++i) kept += k->step[i].n, locks += !k->step[i].n && k->step[i].nl;
    set_seq(r, true);
    if ((kept || locks) && in_mask(r))
      ui.prompt = kPromptRestore, ui.prompt_track = r, ui.prompt_n = kept, ui.prompt_locks = locks, ui.prompt_pat = cur->index;
  } else if (kind == kPromptRestore) {
    if (!yes) start_empty(r);
  } else if (yes && kind == kPromptOff) set_seq(r, false);
  else if (!yes && (kind == kPromptMake || kind == kPromptExplain) && ui.view_opened) close_view();
}
// rui1037, the step preview (trigs held + YES): the held steps' notes - the whole chord, each note's velocity, length
// and micro offset (a broken chord as written, from now) - on the track's voice through the planner's events (pre_block
// starts them at the next block and ends each after its length, so no note hangs whatever becomes of YES's release;
// release() / STOP drop them as any planned note). The first held step with locks applies them before its notes (as
// plan_step: a track with locks and a step without any gets its bases back); stopped, the bases come back after the
// last note. Nothing advances, nothing is recorded or edited; the transport stopped or playing (a step the sequencer
// plays on top just sounds twice, the voices count their notes). The step's length is the track's step at its tempo
// (the clock's period while it runs; else the reported tempo, else 120 BPM, at the track's speed).
void preview() {
  int r = ui_track(), vi = voice_of(r);
  Track* t = ui_track_data(false);
  if (!t || vi < 0 || vi >= kVoices) return;
  double per = clk[r].period > 0 ? clk[r].period : step_frames(bpm > 1 ? bpm : 120.0, clk[r].speed);
  Ratio q = rat_of(t);   // P2: the track's own step
  per = per * q.den / q.num;
  int64_t now = (int64_t)hframes, end = now;
  bool any_locks = has_locks(*t), locked = false;
  for (int k = 0; k < 16; ++k) {
    if (!(ui.held >> k & 1)) continue;
    ui.held_used[k] = true;   // no tap toggle at the trig's release
    int idx = ui.page * kStepsPerPage + k;
    if (idx >= kMaxSteps) continue;
    const Step& s = t->step[idx];
    bool notes = s.n && (s.flags & 1);
    if (!locked && (s.nl || (any_locks && notes))) {
      int slot = lset_w++ % kLockSets;
      LockSet& ls = lset[slot];
      ls.n = s.nl > kLocks ? kLocks : s.nl, ls.slide = 0, ls.arp_end = now + (int64_t)per;
      memcpy(ls.l, s.lock, sizeof(Lock) * ls.n);
      push(now, now, ++ev_id, 2, vi, slot, 0, r, false);
      locked = true;
    }
    if (!notes) continue;
    int lo = 0;
    for (int i = 0; i < s.n; ++i) lo = s.note[i].micro < lo ? s.note[i].micro : lo;
    for (int i = 0; i < s.n; ++i) {
      const Note& n = s.note[i];
      int64_t on = now + (int64_t)((n.micro - lo) * per / kSub);
      int64_t off = on + (int64_t)(n.len * per / kSub);
      if (off < on + kBlock) off = on + kBlock;
      uint16_t id = ++ev_id;
      push(on, now, id, 1, vi, n.pitch, n.vel, r, false);
      push(off, now, id, 0, vi, n.pitch, 0, r, false);
      end = off > end ? off : end;
    }
  }
  if (locked && transport != kPlay) {   // stopped: the locked params back to their bases after the last note
    int slot = lset_w++ % kLockSets;
    lset[slot].n = 0, lset[slot].slide = 0, lset[slot].arp_end = 0;
    push(end, end, ++ev_id, 2, vi, slot, 0, r, false);
  }
  ++st.previews;
}

void settings_enc(int e, int d, bool func, int l) {
  int r = ui_track();
  switch (e) {
    case 0:
      if (!seqmode && l) ui.track = clampi(ui.track + l, 0, kRytmTracks - 1), ui.page = 0;
      break;
    case 1: {   // seq-ux: on through the make prompt's checks; UX review R2: off only through the track's menu (FUNC + DOWN, updown1029; DOWN ux1027; YES before) - a
      if (!l) break;
      bool on = l > 0;   // turn down shows how, it never asks by itself
      if (on && !in_mask(r)) ui.prompt = can_seq(r) == 1 ? kPromptMake : kPromptExplain, ui.prompt_track = r;
      else if (!on && in_mask(r)) ui.off_hint_ms = now_ms() | 1;
      break;
    }
    case 2: {
      Track* t = l ? slot_for(r) : nullptr;
      if (!t) break;
      int len = t->length;   // 0 AUTO, then 16 32 .. 128 (FUNC: by one step)
      if (func) len = clampi(len + l, 0, kMaxSteps);
      else if (l > 0) len = clampi((len / 16 + 1) * 16, 0, kMaxSteps);
      else len = len % 16 ? len / 16 * 16 : clampi(len - 16, 0, kMaxSteps);
      set_length(*t, r, len);
      ui.page = clampi(ui.page, 0, npages_of(eff_len(t, r)) - 1);
      mark_dirty();
      break;
    }
    case 3:
      if (l) quant = clampi(quant + l, 0, 1), settings_touch();
      break;
    case 4:
      if (l) ui.follow = l > 0;
      break;
    case 5:
      break;   // LATENCY is CLOCK's lead, the runtime's (decided 2026-12-21): shown, not turned
    default:
      break;
  }
}

// ---- rui1050: the Rytm side of seqtop (docs/SEQUENCER.md "rui1050"): the TRIG view's pages, the lock pages' COND /
// SLIDE, the poly track menu's PLAY MODE / PRINT RND. Every edit is the model's own field (as the console's seq=spd /
// dir / key / rnd / smod / rtrg / fx / lcond / slide set it), replanned and saved as there.
void say(const char* m, uint32_t dur) {
  sniprintf(ui.msg, sizeof ui.msg, "%s", m);
  ui.msg_ms = now_ms() | 1, ui.msg_dur = dur;
}
// R1b's SEED MOD source on the track's machine: a param the machine leaves free (rui1050, rytm-mods 0021 / 0026: named
// SEED on the Rytm where it could be - DAISYSP's SMPL B (P11, was FB), DSP SAMPLE's SRC F (P6, was FB; its SMPL page is
// full); 6-OP FM's and JUNO's SMPL C (P12) keep stock's BR label (0021's page code has no room). PLAITS, MULTISAMPLE, WAVETABLE, GRANULAR and the user machines have none: -1.
int seed_slot(int r) {
  int vb = ui::remote_track_machine(r);
  if (vb < 0 || vb == 0x7F) return -1;
  switch (vb & 0x78) {
    case kDaisy: return 11;
    case kDspSample: return ui::remote_track_smpl(r) ? -1 : 6;   // (SAMPLER: none, its P1..P8 are no knobs)
    case kFm: case kJuno: return 12;
    default: return -1;
  }
}
void smod_forget(int r) {   // R1b: the offsets sampled under the old setting go (as seq=smod)
  if (r < 0 || r >= kRytmTracks) return;
  smod_last[r] = -1, memset(smh[r], 0, sizeof smh[r]), memset(sml[r], 0, sizeof sml[r]);
}
// The track pages without a held trig (TRIG cycles DEFAULTS -> SCALE -> RANDOM): DEFAULTS' E DIR, F SPD (FUNC: the free
// ratios too), G TLEN (the track's length, as the notes view's C); SCALE's A KEY, B SCL, C QNT (the pattern's); RANDOM's
// A SEED (fully down FREE; FUNC +-100), B RNG (R1's octaves), C WGHT, D MODE, E SRNG (SEED MOD's range; fully down OFF,
// up from OFF its source: the machine's SEED slot), F SQNT, G SAFF. A..D of DEFAULTS are rui1040's (the new steps').
void track_page_enc(int e, int d, bool func, int l) {
  int r = ui_track();
  Track* t = ui_track_data(true);
  if (!t) return;
  if (ui.tv == kTvDefaults) {
    switch (e) {
      case 0: t->dnote = (uint8_t)clampi(t->dnote + d * (func ? 12 : 1), 0, 127); break;
      case 1: t->dvel = (uint8_t)clampi(t->dvel + d * (func ? 8 : 1), 1, 127); break;
      case 2: t->dlen = (uint16_t)clampi(t->dlen + d * (func ? kSub : kSub / 16), 1, 16 * kSub); break;
      case 3: t->swing = (uint8_t)clampi((t->swing > 50 ? t->swing : 50) + d, 50, 80); break;
      case 4: if (l) t->dir = (uint8_t)clampi(t->dir + l, 0, kDirs - 1), replan(r); break;
      case 5: if (l) t->speed = (uint8_t)speed_step(t->speed, l, func), replan(r); break;
      case 6: settings_enc(2, d, func, l); return;   // (marks it dirty)
      default: return;
    }
  } else if (ui.tv == kTvScale) {
    if (!l) return;
    if (e == 0) cur->key = (uint8_t)clampi(cur->key + l, 0, 11);
    else if (e == 1) cur->scale = (uint8_t)clampi(cur->scale + l, 0, kScales - 1);
    else if (e == 2) cur->qnt = (uint8_t)clampi(cur->qnt + l, 0, kQnts - 1);
    else return;
    replan(-1);
  } else if (ui.tv == kTvRandom) {
    switch (e) {
      case 0: {   // the pattern's seed: FREE below 0
        int v = cur->seed_fixed ? cur->seed : -1;
        v = v < 0 && d > 0 ? d - 1 : clampi(v + d * (func ? 100 : 1), -1, 9999);   // (up from FREE: 0 first, FUNC too)
        if (v < 0) cur->seed_fixed = 0, cur->seed = 0;   // (no seed block: v2 / v3 again, as seq=seed:free)
        else cur->seed_fixed = 1, cur->seed = (uint16_t)v;
        replan(-1);
        break;
      }
      case 1: t->rnd_oct = (uint8_t)clampi((t->rnd_oct ? t->rnd_oct : kRndOctDef) + l, 1, 4); break;
      case 2: t->rnd_wght = (uint8_t)clampi(t->rnd_wght + l, 0, kWeights - 1); break;
      case 3: t->rnd_mode = (uint8_t)clampi(t->rnd_mode + l, 0, kRndModes - 1); break;
      case 4:
        if (!t->smod_src) {
          if (d <= 0) return;
          int sl = seed_slot(r);
          if (sl < 1) { say("NO SEED SLOT ON IT"); return; }
          t->smod_src = (uint8_t)sl;
          if (t->smod_range < 2) t->smod_range = kSmodRangeDef;
        } else {
          int sl = seed_slot(r);
          if (sl >= 1 && t->smod_src != sl) t->smod_src = (uint8_t)sl;   // (the machine changed since: its own slot)
          int rg = t->smod_range + d * (func ? 8 : 1);
          if (rg < 2) t->smod_src = 0;
          else t->smod_range = (uint8_t)clampi(rg, 2, 64);
        }
        smod_forget(r);
        break;
      case 5: t->smod_quant = (uint8_t)clampi(t->smod_quant + l, 0, kSqs - 1), smod_forget(r); break;
      case 6: t->smod_aff = (uint8_t)clampi(t->smod_aff + l, 0, kAffs - 1), smod_forget(r); break;
      default: return;
    }
    replan(r);
  }
  mark_dirty();
}
// The NOTE knob under held trigs (the notes view's A and the TRIG page's): a value RND below the lowest note (pitch 0)
// flags the step random (R1: STEPS mode then, when the track's was OFF); turning up from RND writes the notes again
void note_turn(Track& t, Step& s, int d, bool func) {
  if (s.xf & kXfRnd) {
    if (d > 0) s.xf &= (uint8_t)~kXfRnd;
    return;
  }
  uint8_t was[kNotes];
  int n0 = s.n;
  for (int k = 0; k < s.n; ++k) was[k] = s.note[k].pitch;
  edit_step(t, s, 0, d, func);
  bool moved = s.n != n0;
  for (int k = 0; k < s.n && !moved; ++k) moved = s.note[k].pitch != was[k];
  if (d < 0 && n0 && !moved) {   // already at the bottom (C-1, or the scale's lowest degree): RND
    s.xf |= kXfRnd;
    if (!t.rnd_mode) t.rnd_mode = kRndSteps;
  }
}
// RTRG (P4 / M4): A RATE, B CNT (OFF, 2..16), C VCRV, D PCRV (-24..24), E MODE, F OCT, G GATE (1..100 %)
void rtrg_turn(Track& t, Step& s, int e, int d, bool func, int l) {
  Rtrg& x = s.rt;
  switch (e) {
    case 0: x.rate = (uint8_t)clampi(x.rate + l, 0, kRtRates - 1); break;
    case 1: {
      int c = x.cnt < 2 ? 0 : x.cnt;
      c = clampi(c + l * (func ? 4 : 1), 0, kRtMax);
      if (c == 1) c = l > 0 ? 2 : 0;
      x.cnt = (uint8_t)c;
      break;
    }
    case 2: x.vcrv = (uint8_t)clampi(x.vcrv + l, 0, kVcs - 1); break;
    case 3: x.pcrv = (int8_t)clampi(x.pcrv + d * (func ? 12 : 1), -24, 24); break;
    case 4: x.mode = (uint8_t)clampi(x.mode + l, 0, kRtModes - 1); break;
    case 5: x.oct = (uint8_t)clampi((x.oct ? x.oct : 1) + l, 1, 4); break;
    case 6: {
      int g = clampi((x.gate ? x.gate : 100) + d * (func ? 10 : 1), 1, 100);
      x.gate = (uint8_t)(g == 100 ? 0 : g);
      break;
    }
    default: return;
  }
  if (!s.n && rt_on(x)) fill_default(t, s, false);
}
// FX (H1 / V3): A CMD1, B VAL1, C CMD2, D VAL2. A new command starts on a value of its own; LOP's VAL turns N (FUNC: X)
int fx_default(int c) {
  static const int8_t kDef[kFxCmds] = {0, 2, 24, 48, 50, 2, 20, 1, 7, 1, 0, 0, 1, 1, 1};
  return c >= 0 && c < kFxCmds ? kDef[c] : 0;
}
void fx_turn(Step& s, int e, int d, bool func, int l) {
  if (e > 3) return;
  Fx& f = s.fx[e / 2];
  if (!(e & 1)) {
    int c = clampi(f.cmd + l, 0, kFxCmds - 1);
    if (c != f.cmd) f.cmd = (uint8_t)c, f.val = (uint8_t)(int8_t)fx_default(c);
    return;
  }
  if (!f.cmd) return;
  if (f.cmd == kFxLop) {
    int n = (f.val & 15) + 1, k = (f.val >> 4) + 1;
    if (func) k = clampi(k + l, 1, 16);
    else n = clampi(n + l, 1, 16);
    f.val = (uint8_t)((k - 1) << 4 | (n - 1));
    return;
  }
  int lo = 0, hi = 0;
  fx_range(f.cmd, &lo, &hi);
  bool sgn = f.cmd == kFxOct || f.cmd == kFxTrs;
  int v = sgn ? (int8_t)f.val : f.val;
  v = clampi(v + d * (func ? 8 : 1), lo, hi);
  f.val = (uint8_t)(sgn ? (uint8_t)(int8_t)v : v);
}
// The lock pages (V1 / X1): a long push puts that knob on its lock's COND (the label gets a ?; a turn steps ---, FILL,
// !FILL, 1ST, !1ST, the A:Bs, 1..99 %; another long push: the value again); FUNC + push toggles the lock's SLIDE (on for
// every held step that locks the param, off when all of them slid). Only a step that locks the param changes.
int lcond_index(int c) {   // the knob's order of the lock condition codes
  static const uint8_t kFirst[5] = {kCondNone, kCondFill, kCondNotFill, kCond1st, kCondNot1st};
  for (int i = 0; i < 5; ++i)
    if (c == kFirst[i]) return i;
  if (c >= kCondAB && c < kCondKnob) return 5 + (c - kCondAB);
  return 0;
}
int lcond_code(int i) {
  static const uint8_t kFirst[5] = {kCondNone, kCondFill, kCondNotFill, kCond1st, kCondNot1st};
  if (i < 5) return kFirst[i < 0 ? 0 : i];
  return kCondAB + (i - 5);
}
int lcond_count() { return 5 + (kCondKnob - kCondAB); }
void lcond_turn(int prm, int d, bool func) {
  Track* t = ui_track_data(false);
  int n = 0;
  for (int k = 0; t && k < 16; ++k) {
    if (!(ui.held >> k & 1)) continue;
    Step& s = t->step[ui.page * kStepsPerPage + k];
    for (int i = 0; i < s.nl; ++i)
      if (s.lock[i].param == prm) {
        s.lock[i].cond = (uint8_t)lcond_code(clampi(lcond_index(s.lock[i].cond) + d * (func ? 8 : 1), 0, lcond_count() - 1));
        ++n;
      }
    ui.held_used[k] = true;
  }
  if (!n) say("NO LOCK: TURN IT FIRST");
  else replan(ui_track()), mark_dirty();   // (a step planned already plays its new condition)
}
void slide_toggle(int prm) {
  if (arp_lock(prm)) {   // (a choice, not a level)
    say("ARP LOCKS DO NOT SLIDE");
    return;
  }
  Track* t = ui_track_data(false);
  int locks = 0, sliding = 0;
  for (int pass = 0; pass < 2; ++pass)
    for (int k = 0; t && k < 16; ++k) {
      if (!(ui.held >> k & 1)) continue;
      Step& s = t->step[ui.page * kStepsPerPage + k];
      ui.held_used[k] = true;
      if (lock_of(s, prm) < 0) continue;
      if (!pass) {
        ++locks, sliding += lock_slides(s, prm);
      } else {
        bool on = sliding < locks;
        s.slide = on ? s.slide | 1u << prm : s.slide & ~(1u << prm);
      }
    }
  if (!locks) { say("NO LOCK: TURN IT FIRST"); return; }
  say(sliding < locks ? "SLIDE ON (TO NEXT LOCK)" : "SLIDE OFF");
  replan(ui_track());
  mark_dirty();
}
double vnow(int r, const Track* t);
// R1: print - the random notes of loop `loop` written into the steps as plain notes (the flags / TRACK mode off)
int print_rnd(int r, int64_t loop) {
  Track* t = track_of(*cur, r, false);
  if (!t || !t->rnd_mode) return 0;
  int n = 0;
  uint32_t sd = eff_seed(*cur, *t) + (uint32_t)(t->smod_src && smod_last[r] > 0 ? smod_last[r] : 0);
  for (int i = 0; i < kMaxSteps; ++i) {
    Step& s = t->step[i];
    if (!s.n || !(t->rnd_mode == kRndTrack || (s.xf & kXfRnd))) continue;
    uint8_t wr[kNotes], rp[kNotes];
    for (int k = 0; k < s.n; ++k) wr[k] = s.note[k].pitch;
    rnd_notes(s.n, sd, r, i, t->seed_same ? -1 : loop, cur->key, cur->scale, t->rnd_low, t->rnd_oct, t->rnd_wght,
              t->rnd_wght == kWChord ? chord_pcs(s, cur->key, cur->scale) : 0, wr, rp);
    for (int k = 0; k < s.n; ++k) s.note[k].pitch = rp[k];
    s.xf &= (uint8_t)~kXfRnd;
    ++n;
  }
  t->rnd_mode = kRndOff;
  return n;
}
// The poly track menu's PLAY MODE (the direction: d +-1, wrapping) and PRINT RND (the loop playing, else the first)
void menu_dir(int d) {
  Track* t = ui_track_data(true);
  if (!t) return;
  t->dir = (uint8_t)((t->dir + d + kDirs) % kDirs);
  replan(ui_track());
  mark_dirty();
}
void menu_print() {
  int r = ui_track();
  const Track* t = track_of(*cur, r);
  int n = 0;
  for (int i = 0; t && t->rnd_mode && i < kMaxSteps; ++i)
    n += t->step[i].n && (t->rnd_mode == kRndTrack || (t->step[i].xf & kXfRnd));
  if (!n) { say("NO RANDOM NOTES TO PRINT"); return; }
  int64_t loop = transport == kPlay && play_abs[r] >= 0 ? map_step(*cur, t, r, vstep(r, (int64_t)vnow(r, t))).loop : 0;
  print_rnd(r, loop < 0 ? 0 : loop);
  replan(r);
  mark_dirty();
  char b[28];
  sniprintf(b, sizeof b, "PRINTED: %d STEP%s", n, n == 1 ? "" : "S");
  say(b);
}

const char* cond_text_i(const Step& s, char* b, int cap) {
  static const char* const kNames[9] = {"---", "FILL", "!FILL", "PRE", "!PRE", "NEI", "!NEI", "1ST", "!1ST"};
  int c = cond_of(s), a = 0, bb = 0;
  if (cond_ab(c, &a, &bb)) sniprintf(b, cap, "%d:%d", a, bb);
  else if (c) sniprintf(b, cap, "%s", kNames[c]);
  else if (s.prob && s.prob < 100) sniprintf(b, cap, "%d%%", s.prob);
  else sniprintf(b, cap, "%s", kNames[0]);
  return b;
}

// P2: the track's own step playing now (its count since PLAY: the Rytm's last tick, interpolated toward the next one)
double vnow(int r, const Track* t) {
  double x = (double)play_abs[r];
  if (clk[r].period > 0 && fol.valid) {
    double y = clk[r].step_at((double)fol.to_rytm(stream_now()));
    x = y < x ? x : y > x + 1 ? x + 1 : y;
  }
  Ratio q = rat_of(t);
  return q.num == q.den ? x : x * q.num / q.den;
}
int play_step_of(int r, const Track* t) {
  if (transport != kPlay || !clk[r].on || play_abs[r] < 0) return -1;
  Ratio q = rat_of(t);
  int64_t v = q.num == q.den ? play_abs[r] : (int64_t)vnow(r, t);
  return map_step(*cur, t, r, vstep(r, v)).index;
}


// ---- U1 NOTE EDIT (docs/SEQ-IDEAS.md U1, docs/SEQUENCER.md "Built: NOTE EDIT"): DATA walks a highlight through the
// shown poly track's notes in play order (a note is (step idx, pitch): a step never holds a pitch twice, add_note); A..E
// edit the selection when it has notes, else the highlighted note. The selection is a pitch bitmap a step, so it follows
// edits that move notes (ne_move) and is dropped with another pattern / track.
bool ne_sel_has(int idx, int p) { return idx >= 0 && idx < kMaxSteps && p >= 0 && p < 128 && (ui.ne_sel[idx][p >> 5] >> (p & 31) & 1); }
void ne_sel_set(int idx, int p, bool on) {
  if (idx < 0 || idx >= kMaxSteps || p < 0 || p > 127) return;
  if (on) ui.ne_sel[idx][p >> 5] |= 1u << (p & 31);
  else ui.ne_sel[idx][p >> 5] &= ~(1u << (p & 31));
}
void ne_sel_clear() { memset(ui.ne_sel, 0, sizeof ui.ne_sel), ui.ne_nsel = 0; }
bool ne_has(const Step& s, int p) {
  for (int k = 0; k < s.n; ++k)
    if (s.note[k].pitch == p) return true;
  return false;
}
// the notes DATA walks, in play order (key idx << 7 | pitch, ascending): scope -1 the track's steps up to its length, else
// that step's
int ne_list(const Track* t, int len, int scope, uint16_t* out) {
  int n = 0;
  if (!t) return 0;
  int a = scope >= 0 ? scope : 0, b = scope >= 0 ? scope + 1 : len;
  for (int i = a; i < b && i < kMaxSteps; ++i) {
    const Step& s = t->step[i];
    uint8_t p[kNotes];
    int m = 0;
    for (int k = 0; k < s.n && m < kNotes; ++k) {
      int j = m++;
      p[j] = s.note[k].pitch;
      for (; j > 0 && p[j] < p[j - 1]; --j) { uint8_t x = p[j]; p[j] = p[j - 1], p[j - 1] = x; }
    }
    for (int k = 0; k < m; ++k) out[n++] = (uint16_t)(i << 7 | p[k]);
  }
  return n;
}
uint16_t ne_buf[kMaxSteps * kNotes];
void ne_bump() { ++ui.ne_gen; }
void ne_go(int idx, int p) {
  if (ui.ne_idx != idx || ui.ne_pitch != p) ne_bump();
  ui.ne_idx = idx, ui.ne_pitch = p;
  if (idx >= 0) ui.page = idx / kStepsPerPage;   // the page follows the highlight
}
int ne_scope() {   // the first held step (its chord is DATA's walk), -1 none
  for (int k = 0; k < 16; ++k)
    if (ui.held >> k & 1) return ui.page * kStepsPerPage + k;
  return -1;
}
// The highlight against the data as it is now: another track or pattern drops the selection; a note that is gone
// (the touchscreen, an undo) is looked up as the first note at or after its step (else the last one). The track no
// longer a poly track: NOTE EDIT off. True: a note is highlighted.
void ne_recount() {
  int c = 0;
  for (int i = 0; i < kMaxSteps; ++i)
    for (int w = 0; w < 4; ++w) c += __builtin_popcount(ui.ne_sel[i][w]);
  ui.ne_nsel = c;
}
// review round 1: selection bits that name no note any more (the touchscreen, an undo, the Rytm's edits) dropped
void ne_sel_prune(const Track* t) {
  if (!ui.ne_nsel) return;
  for (int i = 0; i < kMaxSteps; ++i) {
    uint32_t keep[4] = {0, 0, 0, 0};
    if (t)
      for (int k = 0; k < t->step[i].n; ++k) {
        int p = t->step[i].note[k].pitch;
        keep[p >> 5] |= 1u << (p & 31);
      }
    for (int w = 0; w < 4; ++w) ui.ne_sel[i][w] &= keep[w];
  }
  ne_recount();
}
bool ne_fix() {
  int r = ui_track();
  if (!ui.ne) return false;
  if (!in_mask(r)) {
    ui.ne = false, ne_sel_clear(), ne_bump();
    return false;
  }
  if (r != ui.ne_track || cur->index != ui.ne_pattern) {
    ui.ne_track = r, ui.ne_pattern = cur->index;
    ne_sel_clear(), ne_bump();
    ui.ne_undo_e = -1, ui.ne_del_ms = 0;   // (round 2: no gesture or question carries over)
  }
  const Track* t = track_of(*cur, r);
  if (ui.ne_edits != st.edits) {   // the data changed (here or elsewhere): stale selection bits go
    ui.ne_edits = st.edits;
    int was = ui.ne_nsel;
    ne_sel_prune(t);
    if (was != ui.ne_nsel) ne_bump();
  }
  int len = eff_len(t, r), n = ne_list(t, len, -1, ne_buf);
  if (!n) {
    if (ui.ne_idx >= 0) ui.ne_idx = -1, ne_bump();
    return false;
  }
  if (ui.ne_idx >= 0 && ui.ne_idx < len && ne_has(t->step[ui.ne_idx], ui.ne_pitch)) return true;
  int want = ui.ne_idx < 0 ? 0 : ui.ne_idx << 7 | (ui.ne_pitch & 0x7F), k = 0;
  while (k < n && ne_buf[k] < want) ++k;
  if (k == n) k = n - 1;
  ui.ne_idx = -1;
  ne_go(ne_buf[k] >> 7, ne_buf[k] & 0x7F);
  return true;
}
// Into NOTE EDIT (DATA turned or pushed on a poly track's SEQ page): a held trig's lowest note; else the last
// highlighted note if it is still there and on the page shown, else the page's first note (after the last: the
// pattern's first) - docs/SEQ-IDEAS.md U1
void ne_land() {
  int r = ui_track();
  const Track* t = track_of(*cur, r);
  int len = eff_len(t, r), n = ne_list(t, len, -1, ne_buf);
  int pg = clampi(ui.page, 0, npages_of(len) - 1);
  bool keep = ui.ne_track == r && ui.ne_pattern == cur->index && ui.ne_idx >= 0 && ui.ne_idx < len && t &&
              ne_has(t->step[ui.ne_idx], ui.ne_pitch) && ui.ne_idx / kStepsPerPage == pg;
  if (ui.ne_track != r || ui.ne_pattern != cur->index) ne_sel_clear();
  ui.ne_track = r, ui.ne_pattern = cur->index, ui.ne_edits = st.edits;
  if (!ui.ne) ui.ne = true, ui.tv = kTvNotes, ui.sv = kSvNotes, ui.ne_undo_e = -1, ui.ne_del_ms = 0, ne_bump();
  int sc = ne_scope();
  if (sc >= 0 && sc < len && t && t->step[sc].n) {   // review round 1: a trig held - its step
    ne_list(t, len, sc, ne_buf);
    ui.ne_idx = -1;
    ne_go(sc, ne_buf[0] & 0x7F);
    return;
  }
  if (keep) return;
  if (!n) {
    ui.ne_idx = -1, ui.ne_pitch = -1;
    return;
  }
  int k = 0;
  while (k < n && (ne_buf[k] >> 7) < pg * kStepsPerPage) ++k;
  if (k == n) k = 0;
  ui.ne_idx = -1;
  ne_go(ne_buf[k] >> 7, ne_buf[k] & 0x7F);
}
// DATA turned: d notes along (func: d steps along), in the held step's chord while one is held; no wrap
void ne_turn(int d, bool func) {
  int r = ui_track();
  ui.ne_undo_e = -1, ui.ne_del_ms = 0;   // (round 2: a new gesture; FUNC + NO asks again)
  if (!ui.ne) {
    ne_land();
    return;
  }
  bool was = ui.ne_idx >= 0 && ui.ne_track == r && ui.ne_pattern == cur->index;
  const Track* t0 = track_of(*cur, r);
  if (was && !(ui.ne_idx < eff_len(t0, r) && t0 && ne_has(t0->step[ui.ne_idx], ui.ne_pitch))) {
    ne_fix();   // the note went meanwhile: this turn lands on the next one
    return;
  }
  int sc = ne_scope();
  if (sc < 0 && ui.ne_idx >= 0 && ui.ne_idx / kStepsPerPage != ui.page) {   // PAGE moved away: the page's first note
    ne_land();
    return;
  }
  if (!ne_fix()) return;
  const Track* t = track_of(*cur, r);
  int n = ne_list(t, eff_len(t, r), sc, ne_buf);
  if (!n) return;
  int cur_k = 0, want = ui.ne_idx << 7 | ui.ne_pitch;
  while (cur_k < n - 1 && ne_buf[cur_k] < want) ++cur_k;
  int k = cur_k;
  if (func && sc < 0) {   // by step: the first note of the next / previous step with notes
    int step = ui.ne_idx;
    for (int i = 0; i < (d < 0 ? -d : d); ++i) {
      if (d > 0) {
        while (k < n && (ne_buf[k] >> 7) == step) ++k;
        if (k == n) { k = cur_k; break; }
        step = ne_buf[k] >> 7, cur_k = k;
      } else {
        while (k > 0 && (ne_buf[k] >> 7) >= step) --k;
        if ((ne_buf[k] >> 7) >= step) { k = cur_k; break; }
        step = ne_buf[k] >> 7;
        while (k > 0 && (ne_buf[k - 1] >> 7) == step) --k;
        cur_k = k;
      }
    }
  } else {
    k = clampi(k + d, 0, n - 1);
  }
  ne_go(ne_buf[k] >> 7, ne_buf[k] & 0x7F);
}
// The targets (keys into out, play order): a trig held - its highlighted note, the selection ignored (review round 1);
// else the selection when it has notes, else the highlighted note. How many.
int ne_targets(const Track& t, int len, uint16_t* out) {
  int n = 0;
  bool held = ne_scope() >= 0;
  if (ui.ne_nsel && !held) {
    for (int i = 0; i < len && i < kMaxSteps; ++i)
      for (int k = 0; k < t.step[i].n; ++k)
        if (ne_sel_has(i, t.step[i].note[k].pitch)) out[n++] = (uint16_t)(i << 7 | t.step[i].note[k].pitch);
    if (n) return n;
  }
  if (ui.ne_idx >= 0 && ui.ne_idx < len && (!held || ui.ne_idx == ne_scope()) && ne_has(t.step[ui.ne_idx], ui.ne_pitch))
    out[n++] = (uint16_t)(ui.ne_idx << 7 | ui.ne_pitch);
  return n;
}
// ---- review rounds 1 / 2: the undo levels go to the platform's history (seq.h UndoHooks; the Pi: pi/ui/seq_touch's).
// A gesture's level is the track before it, saved only when the gesture changed something. One level a gesture: the
// same knob on the same note (the highlight as the last detent left it) of the same track and pattern, within
// kNeUndoMs, with that track unchanged since (N2). The track after the last gesture is kept (ne_after): when its
// content changed outside NOTE EDIT since (the step pages, a pad into a held trig, live recording, the Rytm's own ops;
// round 3: the track's bytes against the snapshot, not the global edit count - an edit elsewhere is not one), that
// state becomes a level before the next level, an undo, another pattern (install) or another track's gesture, so an
// UNDO takes back the outside edit alone (N3). The touchscreen's UNDO / REDO end the snapshot (undo_prepare).
int ne_key() { return ui.ne_idx << 7 | (ui.ne_pitch & 0x7F); }
bool ne_after_changed() {   // the snapshot's track (in the current pattern) is not what the snapshot holds
  if (!ne_after_on || !cur || ne_after_p != cur->index) return false;
  const Track* t = track_of(*cur, ne_after_r);
  return !t || memcmp(t, &ne_after, sizeof ne_after) != 0;
}
void ne_snapshot(const Track& t, int r) {
  memcpy(&ne_after, &t, sizeof ne_after);   // (whole bytes: the comparison above is a memcmp)
  ne_after_on = true, ne_after_r = r, ne_after_p = cur->index;
}
void ne_cover_outside() {
  if (!ne_after_changed()) return;
  undo_save(ne_after_r, ne_after_p, ne_after);
  ne_after_on = false;
}
// a gesture of kind (a knob 0..4, -2 a fill, -3 a delete) begins: true when it needs a level (the track then in ne_pre)
bool ne_begin(int kind) {
  uint32_t ms = now_ms();
  int r = ui_track();
  bool same = kind >= 0 && kind == ui.ne_undo_e && ms - ui.ne_undo_ms < kNeUndoMs && ui.ne_undo_r == r &&
              ui.ne_undo_p == cur->index && ui.ne_undo_key == ne_key() && ne_after_on && ne_after_r == r &&
              ne_after_p == cur->index && !ne_after_changed();
  if (same) return false;
  ne_cover_outside();
  const Track* t = track_of(*cur, r);
  if (t) ne_pre = *t;
  return t != nullptr;
}
// the gesture done (after its mark_dirty): its level saved if it needed one and changed something; the state after it
void ne_commit(int kind, bool need, bool done) {
  if (!done) return;   // a refused gesture: no level
  int r = ui_track();
  if (need) undo_save(r, cur->index, ne_pre);
  ui.ne_undo_e = kind, ui.ne_undo_ms = now_ms(), ui.ne_undo_r = r, ui.ne_undo_p = cur->index, ui.ne_undo_key = ne_key();
  const Track* t = track_of(*cur, r);
  if (t) ne_snapshot(*t, r);
}
void ne_undo() {
  int r = ui_track();
  Track* t = ui_track_data(false);
  ui.ne_undo_e = -1;
  if (reading()) {   // refused before a level is taken (round 2)
    say("PROJECT LOADING");
    return;
  }
  ne_cover_outside();
  if (!t || !undo_take(r, cur->index, *t)) {
    say("NOTHING TO UNDO");
    return;
  }
  ne_sel_prune(t);
  ne_fix();
  replan(r), mark_dirty(), ne_bump();
  ne_snapshot(*t, r);
  say("UNDONE");
}
// fix1028: RESTORE n NOTES? answered NO - the kept steps cleared as an edit: the track before it a level in the
// platform's history (as a NOTE EDIT gesture's), so FUNC + YES on the SEQ page or the touchscreen's UNDO bring them back
void start_empty(int r) {
  if (!cur || !in_mask(r)) return;   // (review: prompt_answer dropped a question of another pattern / track already)
  if (reading()) {   // review: refused, and said
    say("PROJECT LOADING: NOTES KEPT");
    return;
  }
  Track* t = track_of(*cur, r, false);
  bool any = false;
  for (int i = 0; t && i < kMaxSteps && !any; ++i) any = step_used(t->step[i]);
  if (!any) {   // review: emptied meanwhile (the touchscreen, the console) - no level that undoes nothing
    say("EMPTY");
    return;
  }
  ne_cover_outside();
  undo_save(r, cur->index, *t);
  clear_steps(*t, 0, kMaxSteps);
  replan(r), mark_dirty(), ne_bump();
  ne_snapshot(*t, r);
  say("EMPTY  FUNC+YES: UNDO");
}
// Bitmaps of one ne_move call (O(n) a shift): the targets, the landings this shift (cleared at each call and after each
// shift: N1); the notes each step keeps, those arriving this shift; each target's landing this shift (np cached)
uint32_t ne_tbit[kMaxSteps][4], ne_land_bit[kMaxSteps][4];
uint8_t ne_stay[kMaxSteps], ne_arr[kMaxSteps];
uint16_t ne_tg[kMaxSteps * kNotes];
int16_t ne_ni[kMaxSteps * kNotes];
uint8_t ne_np[kMaxSteps * kNotes], ne_di[kMaxSteps * kNotes];
uint32_t ne_work = 0;
// the pattern's scale as a table (I6 round 2: a degree step is O(1)): its pitches 0..127 ascending, each pitch's
// quantised degree index
uint8_t ne_deg_tab[128], ne_deg_of[128];
int ne_deg_n = 0, ne_deg_key = -1, ne_deg_scale = -1;
void ne_deg_build() {
  if (ne_deg_key == cur->key && ne_deg_scale == cur->scale) return;
  ne_deg_key = cur->key, ne_deg_scale = cur->scale, ne_deg_n = 0;
  for (int p = 0; p < 128; ++p)
    if (in_scale(p, cur->key, cur->scale)) ne_deg_tab[ne_deg_n++] = (uint8_t)p;
  for (int p = 0, k = 0; p < 128; ++p) {
    int q = quantise(p, cur->key, cur->scale);
    while (k + 1 < ne_deg_n && ne_deg_tab[k] < q) ++k;
    int j = k;
    while (j > 0 && ne_deg_tab[j] > q) --j;
    ne_deg_of[p] = (uint8_t)j;
  }
}
bool bit_has(const uint32_t (*b)[4], int i, int p) { return b[i][p >> 5] >> (p & 31) & 1; }
// the shifts a detent tries at most (I6 round 2): past them the footer says NO ROOM THERE / NO PITCH FREE
constexpr int kNeTriesPos = 16, kNeTriesSemi = 12, kNeTriesDeg = 7, kNeTriesOct = 2;
// A POS / D PTCH: every target moved by shift (steps / semitones / scale degrees), the whole shape at once. A shift
// where a note would land on a pitch its step keeps, on another moved note (I2: degrees can merge two notes), or past
// kNotes a step is skipped (the shift grows, kNeTries* at most); the track's ends (step 1 .. the length, pitch 0..127)
// stop it. POS: a step whose every note moves, into a step that will be free, moves whole (its trig: condition, locks,
// ratchet, FX columns, CHD / INV / strum); else its notes go alone and a step left with locks stays a lock trig
// (C1 / I1). True: moved.
bool ne_move(Track& t, int len, bool pos, int d, bool func) {
  ne_work = 0;
  int n = ne_targets(t, len, ne_tg);
  if (!n || !d) return false;
  bool degrees = !pos && cur->qnt && cur->scale && !func;
  int unit = !pos && func && !(cur->qnt && cur->scale) ? 12 : 1;
  int tries = pos ? kNeTriesPos : degrees ? kNeTriesDeg : unit == 12 ? kNeTriesOct : kNeTriesSemi;
  int sg = d > 0 ? 1 : -1;
  if (degrees) {
    ne_deg_build();
    for (int i = 0; i < n; ++i) ne_di[i] = ne_deg_of[ne_tg[i] & 0x7F];
  }
  memset(ne_tbit, 0, sizeof ne_tbit), memset(ne_land_bit, 0, sizeof ne_land_bit);
  for (int i = 0; i < n; ++i) ne_tbit[ne_tg[i] >> 7][(ne_tg[i] & 0x7F) >> 5] |= 1u << (ne_tg[i] & 31);
  for (int i = 0; i < len; ++i) {
    const Step& s = t.step[i];
    int k = 0;
    for (int j = 0; j < s.n; ++j) k += !bit_has(ne_tbit, i, s.note[j].pitch);
    ne_stay[i] = (uint8_t)k, ne_arr[i] = 0;
  }
  int sh = d * unit;
  for (int tr = 0;; sh += sg * unit, ++tr) {
    if (tr >= tries) return false;
    bool ok = true;
    int i = 0;
    for (; i < n; ++i) {
      ++ne_work;
      int idx = ne_tg[i] >> 7, p = ne_tg[i] & 0x7F;
      int ni = pos ? idx + sh : idx, np = p;
      if (!pos) {
        if (degrees) {
          int di = ne_di[i] + sh;
          np = di >= 0 && di < ne_deg_n ? ne_deg_tab[di] : -1;
        } else {
          np = p + sh;
        }
      }
      if (ni < 0 || ni >= len || np < 0 || np > 127) return false;   // an end: no further shift helps
      ne_ni[i] = (int16_t)ni, ne_np[i] = (uint8_t)np;
      if ((!pos && np == p) || bit_has(ne_land_bit, ni, np) ||           // (two moved notes on one)
          (ne_has(t.step[ni], np) && !bit_has(ne_tbit, ni, np)) ||     // a pitch there that stays
          ne_stay[ni] + ++ne_arr[ni] > kNotes) {
        ok = false;
        ++i;
        break;
      }
      ne_land_bit[ni][np >> 5] |= 1u << (np & 31);
    }
    if (ok) break;
    for (int j = 0; j < i; ++j)   // this shift's marks cleared (the ones set: O(n), the landings cached)
      ne_land_bit[ne_ni[j]][ne_np[j] >> 5] &= ~(1u << (ne_np[j] & 31)), ne_arr[ne_ni[j]] = 0;
  }
  bool hl_moves = bit_has(ne_tbit, ui.ne_idx < 0 ? 0 : ui.ne_idx, ui.ne_pitch < 0 ? 0 : ui.ne_pitch) && ui.ne_idx >= 0;
  int hl_to_i = -1, hl_to_p = -1;
  if (!pos) {   // PTCH: in place (the shift is checked: no pitch twice in a step)
    static uint8_t was_sel[kMaxSteps * kNotes], at[kMaxSteps * kNotes];
    for (int i = 0; i < n; ++i) {   // each target's place in its step first (no note moves between steps here)
      int idx = ne_tg[i] >> 7, p = ne_tg[i] & 0x7F;
      const Step& s = t.step[idx];
      for (int k = 0; k < s.n; ++k)
        if (s.note[k].pitch == p) at[i] = (uint8_t)k;
      was_sel[i] = ne_sel_has(idx, p), ne_sel_set(idx, p, false);
    }
    for (int i = 0; i < n; ++i) {
      int idx = ne_tg[i] >> 7, p = ne_tg[i] & 0x7F, np = ne_np[i];
      t.step[idx].note[at[i]].pitch = (uint8_t)np;
      if (was_sel[i]) ne_sel_set(idx, np, true);
      if (hl_moves && idx == ui.ne_idx && p == ui.ne_pitch) hl_to_i = idx, hl_to_p = np;
    }
  } else {
    // whole steps: every note a target; in descending order of the move a step's target counts as free when it is
    // unused or itself moves whole (a run of chords moving one step)
    static uint8_t whole[kMaxSteps];
    static Step ws[kMaxSteps];
    for (int i = 0; i < len; ++i) whole[i] = t.step[i].n && ne_stay[i] == 0;
    for (int k = 0; k < len; ++k) {
      int i = sh > 0 ? len - 1 - k : k;
      if (!whole[i]) continue;
      int ni = i + sh;
      bool free = !step_used(t.step[ni]) || (whole[ni] == 2);
      whole[i] = free ? 2 : 1;   // 2: moves whole
    }
    struct Mv { Note nt; int16_t ni; uint8_t sel; };
    static Mv mv[kMaxSteps * kNotes];
    int nm = 0;
    for (int i = 0; i < len; ++i) {   // take every moving note out (a whole step: its copy kept)
      Step& s = t.step[i];
      if (!s.n) continue;
      bool any = ne_stay[i] < s.n;
      if (!any) continue;
      if (whole[i] == 2) ws[i] = s;
      for (int k = 0; k < s.n;) {
        int p = s.note[k].pitch;
        if (!bit_has(ne_tbit, i, p)) { ++k; continue; }
        Mv& m = mv[nm++];
        m.nt = s.note[k], m.ni = (int16_t)(i + sh), m.sel = ne_sel_has(i, p);
        ne_sel_set(i, p, false);
        if (hl_moves && i == ui.ne_idx && p == ui.ne_pitch) hl_to_i = i + sh, hl_to_p = p;
        for (int j = k + 1; j < s.n; ++j) s.note[j - 1] = s.note[j];
        --s.n;
      }
      if (!s.n && (whole[i] == 2 || !s.nl)) memset(&s, 0, sizeof s);   // moved whole, or a trig off; locks: a lock trig
    }
    for (int i = len - 1; i >= 0; --i) {   // the whole steps first, their notes put in below
      if (whole[i] != 2) continue;
      Step& dst = t.step[i + sh];
      dst = ws[i];
      dst.n = 0;
    }
    for (int i = 0; i < nm; ++i) {
      Step& s = t.step[mv[i].ni];
      bool empty = !step_used(s);
      add_note(s, mv[i].nt);
      if (empty) s.flags |= 1, s.prob = s.prob ? s.prob : 100;
      if (mv[i].sel) ne_sel_set(mv[i].ni, mv[i].nt.pitch, true);
    }
  }
  if (hl_to_i >= 0) ne_go(hl_to_i, hl_to_p);
  ne_recount(), ne_bump();
  return true;
}
// A..E (F..H: the v4 blocks to come, nothing yet): POS NUDG LEN PTCH VEL. A trig held with no notes: the track's note
// there first (as the step edit's first turn), highlighted.
// True: done (the web's seqed=nedit says why not: POS / PTCH found no room)
bool ne_enc(int e, int d, bool func) {
  int r = ui_track();
  int sc = ne_scope();
  Track* t = ui_track_data(sc >= 0);
  if (!t) return false;
  int len = eff_len(t, r);
  if (e > 4) return false;
  bool filled = false, need = false;
  if (sc >= 0 && sc < len && !t->step[sc].n) {   // (the fill and the turn: one level)
    need = ne_begin(-2), filled = true;
    fill_default(*t, t->step[sc], false);
    ui.ne_idx = -1;
    ne_go(sc, t->step[sc].note[0].pitch);
    ui.ne_edits = st.edits;
  }
  if (!ne_fix()) return false;
  bool done = false;
  if (e == 0 && func) e = 1, func = false;   // FUNC + POS: by 1/96 (as NUDG)
  int n = ne_targets(*t, len, ne_tg);
  if (!n) return false;
  if (!filled) need = ne_begin(e);
  if (e == 0 || e == 3) {
    done = ne_move(*t, len, e == 0, d, func);
    if (!done) say(e == 0 ? "NO ROOM THERE" : "NO PITCH FREE");
  } else {
    for (int i = 0; i < n; ++i) {
      Step& s = t->step[ne_tg[i] >> 7];
      for (int k = 0; k < s.n; ++k) {
        if (s.note[k].pitch != (ne_tg[i] & 0x7F)) continue;
        Note& x = s.note[k];
        if (e == 1) x.micro = (int8_t)clampi(x.micro + d * (func ? 12 : 1), -kSub, kSub);
        else if (e == 2) x.len = (uint16_t)clampi(x.len + d * (func ? kSub : kSub / 16), 1, 16 * kSub);
        else x.vel = (uint8_t)clampi(x.vel + d * (func ? 8 : 1), 1, 127);
        if (e == 2 && n == 1) t->dlen = x.len;   // (the edited note's: a new note's length follows it)
      }
    }
    done = true;
  }
  if (done || filled) replan(r), mark_dirty(), ne_bump();
  ne_commit(e, need, done || filled);
  return done;
}
// FUNC + NO: the targets deleted - more than one asks first (a second FUNC + NO within kNeDelMs); the highlight on to
// the next note (else the previous), the selection cleared; a step left empty is cleared as a trig off (its locks too)
constexpr uint32_t kNeDelMs = 2000;
// ask: more than one note asks first (the Rytm's keys; the web's seqed=ndel does not). How many were deleted.
int ne_delete(bool ask = true) {
  int r = ui_track();
  if (!ne_fix()) return 0;
  Track* t = ui_track_data(false);
  if (!t) return 0;
  int len = eff_len(t, r), n = ne_targets(*t, len, ne_tg);
  if (!n) return 0;
  uint32_t ms = now_ms();
  if (ask && n > 1 && !(ui.ne_del_ms && ms - ui.ne_del_ms < kNeDelMs && ui.ne_del_n == n)) {
    ui.ne_del_ms = ms | 1, ui.ne_del_n = n;
    char b[28];
    sniprintf(b, sizeof b, "F+NO AGAIN: DEL %d NOTES", n);
    say(b);
    return 0;
  }
  ui.ne_del_ms = 0;
  bool need = ne_begin(-3);
  int all = ne_list(t, len, -1, ne_buf), k = 0, want = ui.ne_idx << 7 | ui.ne_pitch;
  memset(ne_tbit, 0, sizeof ne_tbit);
  for (int i = 0; i < n; ++i) ne_tbit[ne_tg[i] >> 7][(ne_tg[i] & 0x7F) >> 5] |= 1u << (ne_tg[i] & 31);
  while (k < all && ne_buf[k] < want) ++k;
  int next = -1;
  for (int j = k; j < all && next < 0; ++j)
    if (!bit_has(ne_tbit, ne_buf[j] >> 7, ne_buf[j] & 0x7F)) next = ne_buf[j];
  for (int j = k - 1; j >= 0 && next < 0; --j)
    if (!bit_has(ne_tbit, ne_buf[j] >> 7, ne_buf[j] & 0x7F)) next = ne_buf[j];
  for (int i = 0; i < n; ++i) {
    Step& s = t->step[ne_tg[i] >> 7];
    remove_pitch(s, ne_tg[i] & 0x7F);
    if (!s.n) memset(&s, 0, sizeof s);   // an emptied step: as a trig off (its locks with it)
  }
  ne_sel_clear();
  if (next >= 0) ne_go(next >> 7, next & 0x7F);
  else ui.ne_idx = -1, ui.ne_pitch = -1, ne_bump();
  char b[28];
  sniprintf(b, sizeof b, "%d NOTE%s DELETED", n, n == 1 ? "" : "S");
  say(b);
  replan(r), mark_dirty();
  ne_commit(-3, need, true);
  return n;
}
// The DATA push: the highlighted note in / out of the selection; FUNC + push: every note, or none when all are in. The
// footer says what it did (I5: the Rytm drops a DATA turn ~0.55 s after the push: the message is that pause)
void ne_push(bool func) {
  if (!ui.ne) {
    ne_land();
    return;
  }
  if (!ne_fix()) return;
  ui.ne_undo_e = -1, ui.ne_del_ms = 0;
  int r = ui_track();
  const Track* t = track_of(*cur, r);
  if (func) {
    int n = ne_list(t, eff_len(t, r), -1, ne_buf);
    bool all = ui.ne_nsel == n;
    ne_sel_clear();
    if (!all)
      for (int i = 0; i < n; ++i) ne_sel_set(ne_buf[i] >> 7, ne_buf[i] & 0x7F, true);
  } else {
    ne_sel_set(ui.ne_idx, ui.ne_pitch, !ne_sel_has(ui.ne_idx, ui.ne_pitch));
  }
  ne_recount(), ne_bump();
  char b[28];
  if (ui.ne_nsel) sniprintf(b, sizeof b, "SELECTED %d", ui.ne_nsel);
  else sniprintf(b, sizeof b, "NONE SELECTED");
  say(b, 1000);
}
void ne_leave() {
  if (!ui.ne) return;
  ui.ne = false, ne_sel_clear(), ne_bump();
  ui.touched = -1;
}

}  // namespace

bool ui_key(int code, bool down, bool shown) {
  if (reading() && code != 0x80) {   // nothing to edit until the pattern is read: only what is let go counts
    if (down) return code != 0x45 && (seqmode || shown);
    if (code < 16) ui.held &= (uint16_t)~(1u << code);
    if (code == 0x84) ui.page_held = false;
    if (code >= 0x70 && code <= 0x77) ui.push_down &= (uint8_t)~(1u << (code - 0x70));
    return true;
  }
  if (code == 0x80) {   // rui1050: FUNC (the SEQ page catches it, the Rytm keeps it too: both sides'); never taken
    ui.func = down;
    return false;
  }
  if (!seqmode && !shown) return false;
  uint32_t ms = now_ms();
  // seq-ux: a prompt on the SEQ page takes YES / NO; the trig keys and PAGE do nothing under it
  if (ui.prompt && shown) {
    if (ui.prompt == kPromptMenu && (code == 0x42 || code == 0x43)) {   // S2: the menu's rows
      if (down) ui.prompt_sel = clampi(ui.prompt_sel + (code == 0x42 ? -1 : 1), 0, kMenuRows - 1);
      return true;
    }
    if (ui.prompt == kPromptMenu && ui.prompt_sel == kMenuDir && (code == 0x40 || code == 0x41)) {   // rui1050: PLAY MODE
      if (down) menu_dir(code == 0x41 ? 1 : -1);
      return true;
    }
    if (code == 0x44 || code == 0x45) {
      if (down) prompt_answer(code == 0x44);
      return true;
    }
    return code < 16 || code == 0x84;
  }
  // U1 NOTE EDIT: the DATA push (caught only on a poly track's page, data_wanted): the selection (FUNC: all / none)
  if (code == 0x78) {
    if (down && shown && in_mask(ui_track())) ne_push(ui.func);
    return shown;
  }
  // review round 1: FUNC + YES in NOTE EDIT - the undo (the platform's history: the touchscreen's UNDO is the same)
  if (code == 0x44 && ui.ne && ui.func && shown) {
    if (down) ne_undo();
    return true;
  }
  // fix1028: FUNC + YES on a poly track's SEQ page (no trig held) is the same undo (RESTORE n NOTES? answered NO)
  if (code == 0x44 && ui.func && shown && !ui.held && in_mask(ui_track())) {
    if (down) ne_undo();
    return true;
  }
  // UX review S2: the poly track's menu (BACK / TURN OFF / LENGTH / QUANTISE ...) on its SEQ page, no trig held. ux1027
  // (the user, 2026-10-27): on DOWN, not YES - a caught YES took the Rytm's own YES combos (YES + PLAY / SCNE: its quick
  // saves). YES is caught now only while yes_wanted (a question, FUNC + YES's undo, trig + YES's preview). DOWN moved
  // to the next page on the SIDECAR ring before, a ring the page has no more (core/ui/remote.cpp standalone).
  // updown1029 (the user, 2026-10-29): on FUNC + DOWN - UP / DOWN alone are the Rytm's (CHRO's octave on the pads), caught
  // only while updown_wanted (FUNC held, a question); review 6's guard was against a stray menu inside a FUNC chord,
  // FUNC is the menu's own modifier now (FUNC + DOWN is nothing else here: the DOWN is caught, stock never sees it)
  if (code == 0x43 && shown && !ui.held && ui.func && !ui.page_held && in_mask(ui_track())) {   // (not PAGE held + DOWN)
    if (down) ui.prompt = kPromptMenu, ui.prompt_track = ui_track(), ui.prompt_sel = 0, ui.prompt_pat = cur->index;
    return true;
  }
  // rui1037: trigs held + YES - the step preview (above); YES's release goes where its press went
  if (code == 0x44 && down && ui.held) {
    preview();
    ui.preview_yes = true;
    return true;
  }
  if (code == 0x44 && !down && ui.preview_yes) {
    ui.preview_yes = false;
    return true;
  }
  // rui1040: TRIG (the user's request after rui1039): the SEQ page's two views, as stock's TRIG page beside the grid -
  // the notes (the roll; a held step's keyboard and values) and the trig values (a held step's NOTE VEL LEN MICRO COND
  // STRUM CHD INV, else the track's defaults for new steps: NOTE VEL LEN SWING). The page closed (seq mode): it opens on
  // the notes; open: TRIG toggles the view; under held trigs too (it ends a lock page; the trigs' release is no tap).
  // (TRK + TRIG, the SEQ page in / out, never comes here: the Rytm eats it.)
  // rui1050: TRIG cycles the pages - no trig held NOTES -> DEFAULTS -> SCALE -> RANDOM, trigs held NOTES -> TRIG -> RTRG
  // -> FX (from a lock page: TRIG, as stock's TRIG key picks its page). The step pages stay where they were while the
  // track's are on (a hold on the notes view starts on the notes).
  if (code == 0x30) {
    if (down) {
      if (shown && !ui.held) ne_leave();   // U1: TRIG leaves NOTE EDIT (on to DEFAULTS, as from the notes); a trig held:
                                           // its step pages as before, NOTE EDIT again at the next hold
      if (!shown) ui.tv = kTvNotes, ui.sv = kSvNotes, ui::remote_show_seq();
      else if (ui.held) ui.sv = ui.lockpg >= 0 ? kSvTrig : (ui.sv + 1) % kSvPages;
      else ui.tv = (ui.tv + 1) % kTvPages, ui.sv = ui.tv == kTvNotes ? kSvNotes : ui.sv ? ui.sv : kSvTrig;
      ui.lockpg = -1, ui.touched = -1, ui.cond_e = -1, ui.push_down = 0, ui.msg_ms = 0;
      for (int k = 0; k < 16; ++k)
        if (ui.held >> k & 1) ui.held_used[k] = true;
    }
    return true;
  }
  // seq-ux: trigs held - a page key opens its lock page (the page opens if it was closed: seq mode), NO clears the
  // held steps' locks, an encoder's push the lock of its param on the lock page
  int lp = code == 0x10 ? kLpFx : code >= 0x30 && code <= 0x35 ? code - 0x30 : -1;
  if (ui.held && lp >= 0) {
    if (down) {
      if (lp == kLpFx && ui.lockpg == kLpFx) lp = kLpIns;   // fx-ins: FX again - the voice's INSERT params
      ui.lockpg = lp, ui.touched = -1, ui.cond_e = -1, ui.push_down = 0, ui.msg_ms = 0;
      for (int k = 0; k < 16; ++k)
        if (ui.held >> k & 1) ui.held_used[k] = true;   // no tap toggle at the release
      if (!shown) ui::remote_show_seq();
    }
    return true;
  }
  // U1 NOTE EDIT: FUNC + NO deletes the highlighted note / the selection; NO alone back a level (the selection, then
  // NOTE EDIT itself); with trigs held NO still clears their locks
  if (ui.ne && shown && code == 0x45 && (ui.func || !ui.held) && !(ui.held && ui.sv != kSvNotes)) {
    if (down) {
      if (ui.func) ne_delete();
      else if (ui.ne_nsel) ne_sel_clear(), ne_bump();
      else ne_leave();
    }
    return true;
  }
  if (ui.held && code == 0x45) {
    if (down) lock_clear(-1);
    return true;
  }
  // an encoder's push on the lock page: a short one clears its lock (at the release: rui1050), a long one (kLongPushMs,
  // seen by tick() while held) its COND, FUNC + push its SLIDE
  if (ui.held && code >= 0x70 && code <= 0x77) {
    int e = code - 0x70, prm = ui.lockpg >= 0 ? lock_param_of(ui.lockpg, e) : -1;
    uint8_t bit = (uint8_t)(1u << e);
    if (down) {
      ui.push_down |= bit, ui.push_done &= (uint8_t)~bit, ui.push_ms[e] = ms;
      if (prm >= 0 && ui.func) slide_toggle(prm), ui.push_done |= bit;
    } else if (ui.push_down & bit) {
      ui.push_down &= (uint8_t)~bit;
      if (prm >= 0 && !(ui.push_done & bit)) {
        if (ms - ui.push_ms[e] >= kLongPushMs) {
          if (ui.cond_e != e && held_lock(prm) < 0) say("NO LOCK: TURN IT FIRST");
          else ui.cond_e = ui.cond_e == e ? -1 : e;
        }
        else {
          lock_clear(prm);
          if (ui.cond_e == e) ui.cond_e = -1;
        }
      }
      ui.push_done &= (uint8_t)~bit;
    }
    return true;
  }
  if (code == 0x45 && down && shown && ui.view_opened && !ui.held) {   // NO on the page TRK + TRIG opened: back
    close_view();
    return true;
  }
  // fix1028 review: on the SEQ page of a track that is no poly track (TURN OFF, the page list) the trig keys and PAGE are
  // not the sequencer's - a tap would edit kept steps nobody sees (the page asks the Rytm for none of them: seq_trigs)
  if ((code < 16 || code == 0x84) && !seqmode && !in_mask(ui_track()) && !(code < 16 && !down && (ui.held >> code & 1)))
    return false;
  if (code >= 0 && code < 16) {
    uint16_t bit = (uint16_t)(1u << code);
    Track* t = ui_track_data(false);
    int np = npages_of(eff_len(t, ui_track()));
    if (down) {
      if (ui.page_held) {   // PAGE held + a trig: that page
        if (code < np) ui.page = code;
        ui.page_used = true;
        ui.follow = false;
        return true;
      }
      if (!ui.held) {   // rui1050: a new hold - on the notes view the step's notes, on a track page its step pages
        if (ui.tv == kTvNotes) ui.sv = kSvNotes;
        else if (ui.sv == kSvNotes) ui.sv = kSvTrig;
      }
      ui.held |= bit;
      ui.held_ms[code] = ms, ui.held_used[code] = false, ui.held_first[code] = true;
      ui.sel = 0;
      ui.touched = -1;
      if (ui.ne && ne_fix() && t) {   // U1: the held step's lowest note highlighted (its chord is DATA's walk now)
        int idx = ui.page * kStepsPerPage + code, n = idx < kMaxSteps ? ne_list(t, eff_len(t, ui_track()), idx, ne_buf) : 0;
        if (n && ui.ne_idx != idx) ne_go(idx, ne_buf[0] & 0x7F);
      }
    } else if (ui.held & bit) {
      ui.held &= (uint16_t)~bit;
      int idx = ui.page * kStepsPerPage + code;
      if (ui.ne && idx < kMaxSteps) {   // U1: a tap never toggles a step off; on an empty step it adds the note
        bool tap = !ui.held_used[code] && ms - ui.held_ms[code] < kTapMs;
        t = ui_track_data(false);
        if (tap && (!t || !t->step[idx].n) && !(t && t->step[idx].nl)) {
          if (idx >= eff_len(t, ui_track())) say("BEYOND THE LENGTH");   // (it would never play)
          else toggle(code), t = ui_track_data(false);
        }
        int n = t ? ne_list(t, eff_len(t, ui_track()), idx, ne_buf) : 0;
        if (n && ui.ne_idx != idx) ne_go(idx, ne_buf[0] & 0x7F);
        if (n) ne_fix();
      } else if (!ui.held_used[code] && ms - ui.held_ms[code] < kTapMs) toggle(code);
      if (!ui.held) ui.lockpg = -1, ui.cond_e = -1, ui.push_down = 0, ui.touched = -1;   // seq-ux: the last trig let go: the
                                                                                         // lock page ends (rui1050: and the
                                                                                         // step knob's footer)
    }
    return true;
  }
  if (code == 0x84) {   // PAGE: a press steps the page; held, the trig LEDs are the page map
    if (down) {
      ui.page_held = true, ui.page_used = false;
    } else if (ui.page_held) {
      ui.page_held = false;
      Track* t = ui_track_data(false);
      int np = npages_of(eff_len(t, ui_track()));
      if (!ui.page_used) ui.page = (ui.page + 1) % (np < 1 ? 1 : np);
      ui.follow = false;   // a page chosen by hand: follow off until turned on again (E)
    }
    return true;
  }
  return false;
}

// The size of the small list under encoder e on the track pages (ui::list_turn: a touch after a rest changes none of
// them), 0 for the rest (values, long lists, the held trigs' pages: as before)
int enc_list_n(int e, bool func, bool shown) {
  if (!shown || ui.held || ui.ne) return 0;
  switch (ui.tv) {
    case kTvNotes: return e == 1 || e == 3 || e == 4 ? 2 : 0;            // the track on / off, QNT, FOLW
    case kTvDefaults: return e == 4 ? kDirs : e == 5 ? (func ? kSpeeds : 7) : 0;   // DIR, SPD (FUNC: all ten)
    case kTvScale: return e == 2 ? kQnts : 0;                            // QNT (KEY 12, SCL: as before)
    case kTvRandom:                                                      // RNG, WGHT, MODE, SQNT, SAFF
      return e == 1 ? 4 : e == 2 ? kWeights : e == 3 ? kRndModes : e == 5 ? kSqs : e == 6 ? kAffs : 0;
    default: return 0;
  }
}

bool ui_enc(int e, int delta, bool func, bool shown) {
  if (reading()) return seqmode || shown;
  // U1 NOTE EDIT: DATA (encoder 8; the page catches it on a poly track only, data_wanted) walks the highlight
  if (e == 8) {
    if (!shown || !delta || !in_mask(ui_track())) return false;
    if (ui.prompt || (ui.held && ui.lockpg >= 0)) return true;   // (nothing under a prompt or a lock page)
    ui.touched = 8;
    if (const int l = ui::list_turn(e, delta)) ne_turn(l, func);
    return true;
  }
  if ((!seqmode && !shown) || e < 0 || e > 7 || !delta) return false;
  if (!shown && !ui.held) return false;   // trk-rec: another page open in seq mode, no step held: the page's knob
  ui.touched = e;
  if (ui.prompt && shown) return true;   // seq-ux: nothing under a prompt
  // the lists, switches and small counts below (ui::list_turn, once a report; the long ones: the conditions); the rest values
  const int l = ui.held && (e == ui.cond_e || (ui.sv == kSvTrig && e == 4)) ? ui::list_turn_long(e, delta)
                                                                            : ui::list_turn(e, delta, enc_list_n(e, func, shown));
  if (ui.held && ui.lockpg >= 0) {      // seq-ux: the lock page: the held steps' locks (rui1050: a knob on COND, its condition)
    if (e == ui.cond_e && lock_param_of(ui.lockpg, e) >= 0) {
      if (l) lcond_turn(lock_param_of(ui.lockpg, e), l, func);
    } else lock_turn(e, delta, func);
    return true;
  }
  if (ui.ne && shown && !(ui.held && ui.sv != kSvNotes)) {   // U1 NOTE EDIT: A..E on the highlighted note / the selection
    for (int k = 0; k < 16; ++k)
      if (ui.held >> k & 1) ui.held_used[k] = true;
    ne_enc(e, delta, func);
    return true;
  }
  if (ui.held && (ui.sv == kSvRtrg || ui.sv == kSvFx)) {   // rui1050: RTRG / FX of every held step
    Track* t = ui_track_data(true);
    if (!t) return true;
    for (int k = 0; k < 16; ++k)
      if (ui.held >> k & 1) {
        Step& s = t->step[ui.page * kStepsPerPage + k];
        if (ui.sv == kSvRtrg) rtrg_turn(*t, s, e, delta, func, l);
        else fx_turn(s, e, delta, func, l);
        ui.held_used[k] = true;
      }
    replan(ui_track());
    mark_dirty();
    return true;
  }
  if (ui.held && ui.sv == kSvTrig) {   // rui1040: the trig values of the held steps: A NOTE B VEL C LEN D MICRO E COND F STRUM
    static const int8_t kMap[8] = {0, 1, 2, 3, -1, 6, 4, 5};   // G CHD H INV (edit_step's), E COND here
    Track* t = ui_track_data(true);
    if (!t) return true;
    for (int k = 0; k < 16; ++k)
      if (ui.held >> k & 1) {
        Step& s = t->step[ui.page * kStepsPerPage + k];
        if (e == 0) note_turn(*t, s, delta, func), replan(ui_track());   // rui1050: RND below the lowest note
        else if (kMap[e] >= 0) edit_step(*t, s, kMap[e], delta, func, l);
        else {   // COND: the trig condition / probability on one knob, as stock's
          if (!s.n) fill_default(*t, s, false);
          cond_knob_set_i(s, cond_knob_i(s) + l * (func ? 8 : 1));
        }
        ui.held_used[k] = true;
      }
    mark_dirty();
    return true;
  }
  if (ui.held) {
    Track* t = ui_track_data(true);
    if (!t) return true;
    for (int k = 0; k < 16; ++k)
      if (ui.held >> k & 1) {
        Step& s = t->step[ui.page * kStepsPerPage + k];
        if (e == 0) note_turn(*t, s, delta, func), replan(ui_track());   // rui1050: RND below the lowest note
        else edit_step(*t, s, e, delta, func, l);
        ui.held_used[k] = true;
      }
    mark_dirty();
    return true;
  }
  if (shown && ui.tv != kTvNotes) {   // rui1040: the track's defaults for new steps; rui1050: DEFAULTS / SCALE / RANDOM
    track_page_enc(e, delta, func, l);
    return true;
  }
  if (shown) settings_enc(e, delta, func, l);
  return true;
}

bool leds(uint8_t c[16]) {
  int r = ui_track();
  const Track* t = track_of(*cur, r);
  int len = eff_len(t, r), np = npages_of(len);
  int ps = play_step_of(r, t);
  if (ui.page_held) {
    for (int k = 0; k < 16; ++k)
      c[k] = k >= np ? kLedOff : (ps >= 0 && ps / kStepsPerPage == k) ? kLedPlay : k == ui.page ? kLedPageOn : kLedPageDim;
    return true;
  }
  if (ui.ne) ne_fix();
  for (int k = 0; k < 16; ++k) {
    int idx = ui.page * kStepsPerPage + k;
    const Step* s = t && idx < kMaxSteps ? &t->step[idx] : nullptr;
    bool sel = false;
    for (int w = 0; ui.ne && ui.ne_nsel && idx < kMaxSteps && w < 4; ++w) sel |= ui.ne_sel[idx][w] != 0;
    if (ui.held >> k & 1) c[k] = kLedHeld;
    else if (ui.ne && idx == ui.ne_idx) c[k] = kLedHeld;   // U1: the highlighted note's step (as a held trig)
    else if (idx >= len) c[k] = kLedBeyond;
    else if (idx == ps) c[k] = kLedPlay;
    else if (sel) c[k] = kLedNeSel;                        // U1: a step with selected notes (the playhead over it)
    else if (s && s->nl) c[k] = s->n ? kLedLock : kLedLockOnly;   // seq-ux: a locked step
    else if (s && s->n) c[k] = s->n > 1 ? kLedChord : kLedNote;
    else c[k] = kLedOff;
  }
  return true;
}

void page_leds(uint8_t c[4]) {
  int r = ui_track();
  const Track* t = track_of(*cur, r);
  int np = npages_of(eff_len(t, r)), ps = play_step_of(r, t);
  int pp = ps >= 0 ? ps / kStepsPerPage : -1, g = ui.page / 4 * 4;
  for (int i = 0; i < 4; ++i) {
    int p = g + i;
    c[i] = p >= np ? kLedOff : p == ui.page ? kLedPageOn : p == pp ? kLedPlay : kLedPageDim;
  }
}

double play_pos(int r) {
  if (!cur || r < 0 || r >= kRytmTracks) return -1;
  const Track* t = track_of(*cur, r);
  if (play_step_of(r, t) < 0 || clk[r].period <= 0 || !fol.valid) return -1;
  int len = eff_len(t, r);
  double x = vnow(r, t);   // P2: in the track's own steps
  int64_t v = (int64_t)x;
  StepAt at = map_step(*cur, t, r, vstep(r, v));   // E1: the mapped step plus how far into it the playhead is
  double m = (double)at.index + (x - (double)v);
  return m >= len ? m - len : m;
}

NoteEdit note_edit() {
  NoteEdit o = {};
  o.idx = -1, o.pitch = -1, o.held = -1;
  ne_fix();
  o.on = ui.ne, o.gen = ui.ne_gen, o.sel = ui.ne ? ui.ne_nsel : 0;
  if (!ui.ne || ui.ne_idx < 0) return o;
  int r = ui_track();
  const Track* t = track_of(*cur, r);
  o.idx = ui.ne_idx, o.pitch = ui.ne_pitch, o.held = ne_scope();
  int n = ne_list(t, eff_len(t, r), o.held >= 0 && o.held < eff_len(t, r) ? o.held : -1, ne_buf), want = o.idx << 7 | o.pitch;
  o.count = n;
  for (int k = 0; k < n; ++k)
    if (ne_buf[k] == want) o.pos = k + 1;
  n = ne_list(t, eff_len(t, r), o.idx, ne_buf);
  o.chord_n = n;
  for (int k = 0; k < n; ++k)
    if (ne_buf[k] == want) o.chord_i = k + 1;
  return o;
}
bool note_selected(int idx, int pitch) { return ui.ne && ne_sel_has(idx, pitch); }
bool note_edit_range(int e, int* lo, int* hi) {
  if (!cur || !ne_fix()) return false;
  int r = ui_track();
  const Track* t = track_of(*cur, r);
  if (!t) return false;
  int n = ne_targets(*t, eff_len(t, r), ne_tg);
  *lo = 1 << 30, *hi = -(1 << 30);
  for (int i = 0; i < n; ++i) {
    int idx = ne_tg[i] >> 7;
    const Step& s = t->step[idx];
    for (int k = 0; k < s.n; ++k) {
      const Note& x = s.note[k];
      if (x.pitch != (ne_tg[i] & 0x7F)) continue;
      int v = e == 0 ? idx : e == 1 ? x.micro : e == 2 ? x.len : e == 3 ? x.pitch : x.vel;
      *lo = v < *lo ? v : *lo, *hi = v > *hi ? v : *hi;
    }
  }
  return n > 0;
}
bool data_wanted() {
  return in_mask(ui_track());
}
// ux1027: YES is the SEQ page's only while a question shows (the menu, the make / RESTORE / TURN OFF prompts), FUNC is
// held (FUNC + YES: the undo) or a trig is held (trig + YES: the step preview); else the Rytm's (rytm-mods 0026 catches
// per key: the host names YES in its mask at FUNC's or the trig's press, which it sees - FUNC is caught on both sides)
bool yes_wanted() { return ui.prompt || ui.func || ui.held; }
// updown1029 (the user, 2026-10-29): UP / DOWN are the SEQ page's only while the track menu shows (its rows) or FUNC is
// held (FUNC + DOWN: the menu); else the Rytm's - in CHRO the pads' octave. A trig held: none of the page's (stock never
// saw the poly trig, its arrow is the octave too). updown044 (0.4.4, the user: CHRO's octave dead under UP + TRIG): the
// other questions (make, why not, RESTORE, TURN OFF) use only YES / NO, so UP / DOWN stay the Rytm's under them too
bool updown_wanted() { return ui.prompt == kPromptMenu || ui.func; }

View view() {
  View w = {};
  int r = ui_track();
  w.track = r;
  w.seq = in_mask(r);
  w.seqmode = seqmode;
  w.t = track_of(*cur, r);
  w.length = eff_len(w.t, r);
  w.npages = npages_of(w.length);
  w.page = ui.page < w.npages ? ui.page : w.npages - 1;
  w.play_step = play_step_of(r, w.t);
  w.play_pos = play_pos(r);
  w.held = -1;
  for (int k = 0; k < 16; ++k)
    if (ui.held >> k & 1) {
      w.held = k;
      break;
    }
  w.held_mask = ui.held;
  w.page_held = ui.page_held;
  w.transport = transport;
  w.rec_live = rec_live;
  w.pattern = cur->index, w.queued = pat_queued;
  w.bpm = bpm;
  w.quant = quant;
  w.follow = ui.follow;
  w.sel = ui.sel;
  w.touched = ui.touched;
  w.latency = latency;
  w.loaded = !hold;
  w.locked = mcur->locked ? 1 : 0;
  w.loading = hold;
  w.rytm_len = pat_len_of() > 0 ? pat_len_of() : sc_len[r] >= 0 ? sc_len[r] : (clk[r].on ? clk[r].rytm_len : -1);
  w.rytm_speed = sc_spd[r] >= 0 ? sc_spd[r] : (clk[r].on ? clk[r].speed : -1);
  w.fill = fill;
  w.swing = w.t && w.t->swing > 50 ? w.t->swing : 50;
  w.prompt = ui.prompt;
  w.prompt_track = ui.prompt_track;
  w.prompt_n = ui.prompt_n, w.prompt_locks = ui.prompt_locks;
  w.prompt_undo = true;
  w.prompt_why = ui.prompt == kPromptExplain ? can_seq(ui.prompt_track) : 0;
  w.can_make = can_seq(r) == 1;
  w.prompt_sel = ui.prompt_sel;
  w.off_hint = ui.off_hint_ms && (int32_t)(now_ms() - ui.off_hint_ms) < 3000;
  w.lock_page = ui.held ? ui.lockpg : -1;
  w.view_opened = ui.view_opened;
  w.tpage = ui.held ? ui.sv : ui.tv;
  w.trigview = w.tpage != 0;
  w.cond_e = ui.held && ui.lockpg >= 0 ? ui.cond_e : -1;
  w.func = ui.func;
  w.msg = ui.msg_ms && now_ms() - (ui.msg_ms & ~1u) < ui.msg_dur ? ui.msg : nullptr;   // (msg_ms: the time | 1)
  return w;
}

int held_lock(int param) {
  const Track* t = track_of(*cur, ui_track());
  if (!t) return -1;
  for (int k = 0; k < 16; ++k)
    if (ui.held >> k & 1) {
      int v = lock_of(t->step[ui.page * kStepsPerPage + k], param);
      if (v >= 0) return v;
    }
  return -1;
}
int lock_param(int page, int e) { return lock_param_of(page, e); }
bool pattern_seed(int* seed) {
  *seed = cur->seed;
  return cur->seed_fixed != 0;
}
void pattern_scale(int* key, int* scale, int* qnt) {
  *key = cur->key, *scale = cur->scale, *qnt = cur->qnt;
}
int held_lock_cond(int param, bool* slide) {
  const Track* t = track_of(*cur, ui_track());
  for (int k = 0; t && k < 16; ++k) {
    if (!(ui.held >> k & 1)) continue;
    const Step& s = t->step[ui.page * kStepsPerPage + k];
    for (int i = 0; i < s.nl; ++i)
      if (s.lock[i].param == param) {
        if (slide) *slide = lock_slides(s, param);
        return s.lock[i].cond;
      }
  }
  if (slide) *slide = false;
  return -1;
}
int seed_offset(int r) {
  if (!cur || r < 0 || r >= kRytmTracks) return 0;
  const Track* t = track_of(*cur, r);
  return t && t->smod_src && smod_last[r] > 0 ? smod_last[r] : 0;
}
int lock_base(int param) { return base_value(ui_track(), param); }

void view_request(int r) {
  if (r < 0 || r >= kRytmTracks) return;
  if (!seqmode) ui.track = r;   // (seq mode: its track, the Rytm's selected one: this one)
  ui.view_opened = true, ui.lockpg = -1;
  ui.prompt = in_mask(r) ? 0 : can_seq(r) == 1 ? kPromptMake : kPromptExplain, ui.prompt_track = r;
}
void selected_track(int t) {
  // (a make or explain prompt up goes with the selection, "Follow, never close"; the menu, restore and off questions wait
  // for their answer)
  if (t < 0 || t >= kRytmTracks || t == ui.track) return;
  if (ui.prompt && !(seq_shown() && (ui.prompt == kPromptMake || ui.prompt == kPromptExplain))) return;
  ui.held = 0, ui.page_held = false, ui.lockpg = -1, ui.touched = -1, ui.cond_e = -1, ui.push_down = 0, ui.func = false, ui.msg_ms = 0;
  if (in_mask(t)) {
    ui.track = t, ui.page = 0, ui.prompt = 0;
    return;
  }
  // Owner 2026-11-15 (hardware testing): a selection of a track that is no poly track (TRK + pad, a plain pad press; a
  // Sidecar track with no poly track, or a track of the Rytm's own synth) CLOSES the SEQ page, whoever opened it (TRK +
  // TRIG, seq mode, the ring, UP + T2): "they just want to edit that tracks trigs, seq or not". The page asks the Rytm to
  // close (3A 0 0, as every page leaves); its 30 0 0 comes back and books TRK's release (remote.cpp), so TRK is never left
  // held. A poly track follows (above). INSERT, ARP and POLY follow, never close (remote.cpp). An explicit open on a track
  // that is no poly track (TRK + TRIG, UP + T2) keeps its make / explain prompt: only a selection closes.
  if (!seq_shown()) return;
  if (seqmode) {   // seq mode's page: the Rytm leaves seq mode on a track that is no seq track (its 08 0 follows)
    if (ui.ne) ne_leave();
    seqmode = false;
  }
  we_opened = false, ui.view_opened = false, ui.prompt = 0;
  ui::remote_request(false);
}
void page_closed() {
  ui.view_opened = false, ui.prompt = 0;
  ne_leave();   // U1
  ui.func = false, ui.push_down = 0, ui.cond_e = -1, ui.tv = kTvNotes, ui.sv = kSvNotes, ui.msg_ms = 0;   // rui1050 (a FUNC
}                                                                                                        // release lost with the page)
bool shown_wanted() { return false; }   // (what page_seq.cpp's entry in upstream's page list asks)
bool any_tracks() { return mask != 0; }
bool shown_poly() { return in_mask(ui_track()); }
int cond_knob(const Step& s) { return cond_knob_i(s); }                                       // (these two in draw(): no state)
const char* cond_text(const Step& s, char* b, int cap) { return cond_text_i(s, b, cap); }

namespace {
void seqmode_end(bool view_too) {
  if (ui.ne && !in_mask(ui.ne_track)) ne_leave();   // (NOTE EDIT is a poly track's)
  seqmode = false;
  ui.held = 0, ui.page_held = false;
  if ((we_opened || (view_too && ui.view_opened)) && ui::remote_open()) ui::remote_request(false);
  we_opened = false;
  if (view_too) ui.view_opened = false, ui.prompt = 0;
}

// ---- what the sequencer tells the page (declared at seq.cpp's top)
void page_reset() {
  ui = Ui{};
  ne_after_on = false, ne_after_r = ne_after_p = -1, ne_deg_key = ne_deg_scale = -1;
  seqmode = we_opened = false, seqmode_track = -1, seqopen_track = -2;
  undo_clear();
}
void page_project() {   // the history and the state after the last gesture are the old project's; so is a pending seq mode
  if (seqopen_track == -1) seqmode_end(false);
  seqopen_track = -2;
  undo_clear();
  ne_after_on = false, ui.ne_undo_e = -1, ui.ne_del_ms = 0;
}
void page_switch() { ne_cover_outside(); }   // an outside edit after a gesture becomes a level before its pattern goes
void page_entered() { prompt_drop_stale(); }
void page_remask(uint16_t gone) {
  prompt_drop_stale();
  if ((seqopen_track >= 0 && (gone >> seqopen_track & 1)) ||
      (seqopen_track == -1 && seqmode && seqmode_track >= 0 && (gone >> seqmode_track & 1)))
    seqopen_track = -2;
  if (seqmode && seqmode_track >= 0 && (gone >> seqmode_track & 1)) seqmode_end(false);   // its track is no poly track now
}
void page_seq_set(int r, bool on, bool took) {
  if (!took) return say("4 POLY TRACKS IN PATTERN");
  if (!on && r == ui_track() && (ui.view_opened || we_opened)) seqmode_end(true);   // no poly page left over the track
}
void page_seqmode(bool on, int tr) {
  const int want = on && tr >= 0 ? tr : -1, have = seqmode ? seqmode_track : -1;
  if (want == have) seqopen_track = -2;   // back to what is applied: a blip
  else if (want != seqopen_track) seqopen_track = want, seqopen_ms = now_ms();
}
// A note played on a Sidecar voice: the last chord (a tap's notes), and under a held trig its step's. true: taken
bool page_note(int vi, bool on, int pitch, int vel) {
  if (!on || vi < 0) return false;
  uint8_t d2 = (uint8_t)vel;
  uint32_t ms = now_ms();
  if (ms - ui.chord_ms > kChordGapMs) ui.chord_n = 0;
  ui.chord_ms = ms;
  bool seen = false;
  for (int i = 0; i < ui.chord_n; ++i) seen |= ui.chord[i] == pitch;
  if (!seen && ui.chord_n < kNotes) ui.chord[ui.chord_n] = (uint8_t)pitch, ui.chord_vel[ui.chord_n++] = d2;
  if (!ui.held || !(seqmode || seq_shown())) return false;
  Track* t = reading() ? nullptr : ui_track_data(true);
  if (!t) return true;
  for (int k = 0; k < 16; ++k) {
    if (!(ui.held >> k & 1)) continue;
    Step& s = t->step[ui.page * kStepsPerPage + k];
    if (ui.held_first[k]) s.n = 0, s.flags = 1, s.prob = 100, s.chd = 0, s.inv = 0, s.strum = 0, ui.held_first[k] = false;
    add_note(s, new_note(*t, pitch, d2));
    ui.held_used[k] = true;
  }
  mark_dirty();
  return true;
}
void page_tick(uint32_t ms) {
  if (seqopen_track != -2 && ms - seqopen_ms >= kSeqOpenMs) {
    const int w = seqopen_track;
    seqopen_track = -2;
    if (w < 0) {
      seqmode_end(false);
    } else if (in_mask(w) || (mask_sent >= 0 && (mask_sent >> w & 1))) {   // (a switch: the mask the Rytm has is the next pattern's)
      seqmode = true, seqmode_track = w;
      ui.track = w;
      if (!ui::remote_open()) we_opened = true;
      ui::remote_show_seq();
    }
  }
  // a lock page's encoder held kLongPushMs: its COND (or back to its value), at once while it is still held
  for (int e = 0; e < 8 && ui.push_down; ++e)
    if ((ui.push_down >> e & 1) && !(ui.push_done >> e & 1) && ui.held && ui.lockpg >= 0 &&
        ms - ui.push_ms[e] >= kLongPushMs && lock_param_of(ui.lockpg, e) >= 0) {
      ui.push_done |= (uint8_t)(1u << e);
      if (ui.cond_e != e && held_lock(lock_param_of(ui.lockpg, e)) < 0) { say("NO LOCK: TURN IT FIRST"); continue; }
      ui.cond_e = ui.cond_e == e ? -1 : e;
    }
  int r = ui_track();
  const Track* t = track_of(*cur, r);
  int ps = play_step_of(r, t);
  if (ui.follow && ps >= 0 && !ui.held && !ui.page_held && !ui.ne) ui.page = ps / kStepsPerPage;   // (NOTE EDIT: the highlight's)
  // The trig keys' LEDs (34): the poly track's on its page and in seq mode, else the Rytm's own; another page's are
  // page_svc.cpp's
  const bool open = seq_shown();
  if (ui::remote_open() && !open) {
    ui.leds_sent = false;
  } else if (open ? shown_poly() : seqmode) {
    uint8_t b[17] = {1};
    leds(b + 1);
    if ((!ui.leds_sent || memcmp(b + 1, ui.leds, 16)) && ms - ui.leds_ms >= 10) {
      send_cmd(kTrigLedsCmd, b, 17);
      memcpy(ui.leds, b + 1, 16), ui.leds_sent = true, ui.leds_ms = ms;
    }
  } else if (ui.leds_sent) {
    uint8_t b = 0;
    send_cmd(kTrigLedsCmd, &b, 1);
    ui.leds_sent = false;
  }
  // The PAGE LEDs (2F), the same way
  if (seqmode || open) {
    uint8_t c[4];
    page_leds(c);
    if (!ui.pleds_sent || ui.pleds_stock || memcmp(c, ui.pleds, 4)) {
      send_cmd(kPageLedsCmd, c, 4);
      memcpy(ui.pleds, c, 4), ui.pleds_sent = true, ui.pleds_stock = false;
    }
  } else if (!ui.pleds_stock) {
    uint8_t c[4] = {kNone, kNone, kNone, kNone};
    send_cmd(kPageLedsCmd, c, 4);
    ui.pleds_stock = true;
  }
}

}  // namespace

void page_hello() { ui.leds_sent = ui.pleds_sent = false; }   // the box forgot its LEDs
bool page_busy() {   // a time runs that no event ends: a hold, a footer, a question's seq mode
  return ui.held || ui.push_down || ui.msg_ms || ui.off_hint_ms || seqopen_track != -2;
}

// ---- the picture (page.h): what the page shows, copied for draw(), which runs beside the steps
namespace {
int pic_step = -1;              // the playhead as shown: it moves at most every kPicPlayheadMs, as upstream's page
double pic_pos = -1;
uint32_t pic_ms = 0;
uint64_t pic_key = 0;
constexpr uint32_t kPicPlayheadMs = 250;
template <class... T>
uint64_t mix(T... v) {          // a number that changes with any of them
  uint64_t h = 0xcbf29ce484222325ull;
  ((h = (h ^ (uint64_t)(int64_t)v) * 0x100000001b3ull, h ^= h >> 29), ...);
  return h;
}
}  // namespace

bool picture(uint32_t ms, bool all) {
  if (ui.msg_ms && ms - (ui.msg_ms & ~1u) >= ui.msg_dur) ui.msg_ms = 0;
  if (ui.off_hint_ms && (int32_t)(ms - ui.off_hint_ms) >= 3000) ui.off_hint_ms = 0;
  View w = view();
  if (w.play_step != pic_step && (pic_step < 0 || w.play_step < 0 || ms - pic_ms >= kPicPlayheadMs))
    pic_step = w.play_step, pic_pos = w.play_pos, pic_ms = ms;
  w.play_step = pic_step, w.play_pos = pic_step < 0 ? -1 : pic_pos;
  if (ui.ne) ne_fix();
  const bool locks = w.lock_page >= 0 && w.held >= 0;
  int base[8] = {}, about = w.prompt ? w.prompt_track : w.track;
  for (int e = 0; e < 8 && locks; ++e)
    if (int p = lock_param_of(w.lock_page, e); p >= 0) base[e] = base_value(w.track, p);
  uint64_t key = mix(w.track, w.seq, w.seqmode, w.length, w.npages, w.page, w.play_step, w.play_pos * 1000, w.held_mask,
                     w.page_held, w.transport, w.rec_live, w.pattern, w.quant, w.follow, w.sel, w.touched, w.latency, w.locked,
                     w.loading, w.swing, w.prompt, w.prompt_track, w.prompt_n, w.prompt_locks, w.prompt_sel, w.can_make,
                     w.off_hint, w.lock_page, w.tpage, w.cond_e, ui.msg_ms, st.edits, st.loads, ui.ne, ui.ne_gen, ui.ne_nsel, seed_offset(w.track),
                     ui::remote_track_machine(about), ui::remote_track_smpl(about), voice::held(w.track, 8), voice::held(w.track, 9), voice::held(w.track, 11)) ^
                 mix(base[0], base[1], base[2], base[3], base[4], base[5], base[6], base[7]);
  if (!all && key == pic_key) return false;
  pic_key = key;
  page::Picture& p = page::back();
  p.which = page::kSeq, p.w = w;
  if (w.t) memcpy(&p.track, w.t, sizeof p.track);
  sniprintf(p.msg, sizeof p.msg, "%s", w.msg ? w.msg : "");
  p.has_track = w.t != nullptr, p.has_msg = w.msg != nullptr;
  p.ne = note_edit();
  if (p.ne.on) {
    memcpy(p.ne_sel, ui.ne_sel, sizeof p.ne_sel);
    for (int e = 0; e < 5; ++e) p.range[e].on = note_edit_range(e, &p.range[e].lo, &p.range[e].hi);
  }
  for (int e = 0; e < 8; ++e) {
    page::Lock& l = p.lock[e];
    l.param = locks ? lock_param_of(w.lock_page, e) : -1, l.base = base[e];
    l.value = l.param < 0 ? -1 : held_lock(l.param), l.slide = false;
    l.cond = l.value < 0 ? -1 : held_lock_cond(l.param, &l.slide);
  }
  p.key = cur->key, p.scale = cur->scale, p.qnt = cur->qnt;
  p.seed = cur->seed, p.seed_fixed = cur->seed_fixed != 0, p.seed_offset = seed_offset(w.track);
  p.loads = st.loads;
  for (int r = 0; r < kRytmTracks; ++r) p.voice[r] = ui::remote_track_voice(r), p.machine[r] = ui::remote_track_machine(r);
  for (int k = 0; k < 16; ++k) voice::label(w.track, k, p.label[k], sizeof p.label[k]);
  p.sampler = ui::remote_track_smpl(w.track), p.grain = voice::grain(w.track);
  int m = -1;
  p.resolved = w.prompt == kPromptMake && inst::resolve_for(ui::remote_track_voice(about), poly_of(about), &p.notes, &m);
  return true;
}
}  // namespace seq
}  // namespace core
