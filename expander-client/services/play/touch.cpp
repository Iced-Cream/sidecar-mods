// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/touch.cpp - the touchscreen's SEQ, SONG and PAT pages: what they show, sent to Display (../display/,
// ../common/display_feed.h), and SEQ's edits. After upstream's pi/engine/seqed_pi.cpp, song_pi.cpp and rytmpat_pi.cpp;
// the edits themselves and the undo history are upstream's (../../upstream/pi/ui/seq_touch.cpp).
//
// Upstream makes a view in one go on a core with time to spare. Here all of it is a guest in the sequencer's step: a view
// is made when there is time left, and SONG's lanes, which are read from up to 65536 events, some events a step.
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "display_feed.h"
#include "exb.h"
#include "inst.h"
#include "play.h"
#include "seq/rytm_dump.h"
#include "seq_touch.h"
#include "song_lanes.h"
#include "ui/remote.h"
#include "web_view.h"

namespace core {
namespace touch {
namespace {
constexpr int kBytes = 1000;                 // to Display a step at most
constexpr uint32_t kSeqMs = 5, kSongMs = 100, kHeadMs = 15;   // the SEQ view looked at, SONG's, the play head sent
constexpr uint32_t kRecMs = 250, kAgainMs = 2000;             // SONG's lanes again: while it records, else
constexpr uint32_t kPatMs = 250, kFetchMs = 10;               // PAT's line about its age; the fetch, while one is due
constexpr int kEvents = 64;                  // of a take a step
constexpr uint32_t kViewUs = 25, kLanesUs = 20;               // no view, no piece of lanes begun after this of the step
constexpr uint32_t kLateMs = 20;             // but a view that has waited this long for a step with time left is made all the same
constexpr int kSeqPage = 4;                  // Display's number of the page with the play head

int display = -1;                            // its instance, -1 not known
dpy::Wants wants;                            // serial 0: it has not said yet
bool web;                                    // the web page wants SEQ's view (web_view.cpp)
uint32_t sgen;                               // counts sv's, 0 none yet

// Whether a view's turn is now: when this step has time left, or has not had any for too long
struct Turn {
  bool waits;
  uint32_t since;
  bool now(uint32_t ms, bool (*time_left)(uint32_t)) {
    if (!time_left(kViewUs) && !(waits && ms - since >= kLateMs)) {
      if (!waits) waits = true, since = ms;
      return false;
    }
    return waits = false, true;
  }
} seq_turn, song_turn, pat_turn;

// ---- SEQ
sidecar_seq_view_t sv;
dpy::Sender<sidecar_seq_view_t> sfeed;
bool sout;                                   // sv is on its way
int show;                                    // the Rytm track the page shows, -1: the SEQ page's, else the first seq track
int selected;                                // the Rytm's, as it was last
uint32_t req;                                // TRK + TRIG's requests taken
struct Sig {
  uint32_t edits, loads, ne;
  int pattern, show, transport, bpm10, page, length, undo, redo, tracks, swing, poly;
} sig;
bool force, looked;                          // looked: since the last step that brought something
uint32_t seq_ms, head_ms;
int32_t head_sent;

int shown_track(const seq::View& v) {
  seq::Pattern& p = seq::edit_pattern();
  if (show >= 0 && seq::owns_track(show) && seq::track_of(p, show)) return show;
  if (v.seq) return v.track;
  for (const seq::Track& t : p.t)
    if (t.rytm >= 0 && seq::owns_track(t.rytm)) return t.rytm;
  return -1;
}
void fill(const seq::View& v, int r, const Sig& s) {
  seq::Pattern& p = seq::edit_pattern();
  sidecar_seq_view_t& o = sv;
  const int had = o.n;
  memset(&o, 0, offsetof(sidecar_seq_view_t, note));
  o.valid = 1;
  o.track = r;
  for (int i = 0; i < SEQED_TRACKS && i < seq::kTracks; ++i) o.tracks[i] = seq::owns_track(p.t[i].rytm) ? p.t[i].rytm : -1;
  o.pattern = p.index;
  const seq::Track* t = r >= 0 ? seq::track_of(p, r) : nullptr;
  o.length = t && t->length ? t->length : v.length > 0 ? v.length : 16;
  o.npages = (o.length + seq::kStepsPerPage - 1) / seq::kStepsPerPage;
  o.edit_page = v.track == r ? v.page : -1;
  o.transport = v.transport;
  o.bpm10 = s.bpm10;
  o.undo = s.undo, o.redo = s.redo;
  o.show_req = req;
  o.swing = t && t->swing > 50 ? t->swing : 50;
  o.gen = s.edits + s.loads + (uint32_t)r * 0x10000u + (uint32_t)p.index * 0x1000000u;
  seq_touch::to_view(t, &o);
  o.ne_step = o.ne_pitch = -1;
  if (r >= 0 && r == v.track) {              // NOTE EDIT on the Rytm's SEQ page of this track: the editor follows it
    const seq::NoteEdit ne = seq::note_edit();
    o.ne_on = ne.on, o.ne_step = ne.idx, o.ne_pitch = ne.pitch, o.ne_sel = ne.sel, o.ne_gen = ne.gen;
    for (int i = 0; ne.sel && i < o.n; ++i)
      if (seq::note_selected(o.note[i].step, o.note[i].pitch)) o.note[i].flags |= 2;
  }
  o.key = p.key, o.scale = p.scale, o.qnt = p.qnt, o.seed = p.seed, o.seed_fixed = p.seed_fixed;
  if (r >= 0) {                              // the config the track plays with, and what its machine makes of it
    const seq::PolyCfg c = seq::poly_of(r);
    o.poly_voices = c.voices, o.poly_alloc = c.alloc, o.poly_unison = c.unison;
    inst::Resolved x;
    int m = -1;
    const int vi = ui::remote_track_voice(r);
    if (vi >= 0 && inst::resolve_for(vi, c, &x, &m)) inst::describe_short(x, m, o.poly_info, sizeof o.poly_info);
  }
  if (o.n < had) memset(o.note + o.n, 0, (size_t)(had - o.n) * sizeof *o.note);
}
void head(uint32_t ms, int r) {
  const double pos = r >= 0 ? seq::play_pos(r) : -1;
  const int32_t x = pos >= 0 ? (int32_t)(pos * 1000) : -1;
  if (x == head_sent || wants.page != kSeqPage || (x >= 0 && ms - head_ms < kHeadMs)) return;
  const uint8_t m[6] = {dpy::kPlayhead, 1, (uint8_t)x, (uint8_t)(x >> 8), (uint8_t)(x >> 16), (uint8_t)(x >> 24)};
  if (exb_send(display, EXB_EV_MSG, 0, 0, m, sizeof m, 0) == 0) head_sent = x, head_ms = ms;
}
void seq_tick(uint32_t ms) {
  if (!force && ms - seq_ms < kSeqMs) return;
  seq_ms = ms, looked = true;
  const int st = ui::remote_selected_track(nullptr);
  if (st != selected) {                      // the page follows the track selected on the Rytm
    selected = st;
    if (st >= 0 && seq::owns_track(st) && seq::track_of(seq::edit_pattern(), st)) show = st, force = true;
  }
  int rt = -1;
  const uint32_t rq = seq::view_requests(&rt);
  if (rq != req) {                           // TRK + TRIG: its track, and Display turns to the page (show_req)
    req = rq, force = true;
    if (rt >= 0) show = rt;
  }
  const seq::View v = seq::view();
  const int r = shown_track(v);
  head(ms, r);
  if (sout) return;                          // (one view after the other)
  const seq::Pattern& p = seq::edit_pattern();
  int tracks = 0;
  for (const seq::Track& t : p.t) tracks = tracks * 13 + (seq::owns_track(t.rytm) ? t.rytm + 1 : 0);
  const seq::Track* t = r >= 0 ? seq::track_of(p, r) : nullptr;
  Sig s;
  memset(&s, 0, sizeof s);
  s.edits = seq::stats().edits, s.loads = seq::stats().loads, s.pattern = p.index, s.show = r;
  s.transport = v.transport, s.bpm10 = (int)(v.bpm * 10 + 0.5), s.page = v.track == r ? v.page : -1, s.length = v.length;
  s.undo = seq_touch::undo_levels(r, p.index), s.redo = seq_touch::redo_levels(r, p.index);
  s.tracks = tracks, s.swing = t ? t->swing : -1;
  if (r >= 0 && r == v.track) {
    const seq::NoteEdit ne = seq::note_edit();
    s.ne = ne.gen << 1 | (ne.on ? 1u : 0u);
  }
  if (r >= 0) {
    const seq::PolyCfg c = seq::poly_of(r);
    s.poly = c.voices | c.alloc << 4 | c.unison << 6 |
             (ui::remote_track_voice(r) >= 0 ? ui::remote_track_machine(r) & 0x7F : 0x7F) << 10;
  }
  if (!force && memcmp(&s, &sig, sizeof s) == 0) return;
  force = false, sig = s, sout = true;
  fill(v, r, s);
  if (++sgen == 0) sgen = 1;
}

// ---- SONG
sidecar_song_view_t gv;
dpy::Sender<sidecar_song_view_t> gfeed;
bool gout;
uint32_t song_ms, lanes_ms, lanes_n, lanes_gen, gen_built;
song::LaneBuilder L;
bool lanes_new;                              // L.o is whole and not yet in the view

void lanes_piece() {
  uint32_t gen;
  const song::Take* t = song::shown(&gen);
  if (gen != lanes_gen || !t || t->n < L.n) { L.stop(), gen_built = 0; return; }   // another take: from its start
  if (L.piece(*t, kEvents)) lanes_new = true;
}
void lanes_tick(uint32_t ms, bool (*time_left)(uint32_t)) {
  uint32_t gen;
  const song::Take* t = song::shown(&gen);
  if (!L.busy() && !lanes_new &&
      (gen != gen_built || ms - lanes_ms >= (song::status().state == song::kRec ? kRecMs : kAgainMs)))
    {
    lanes_ms = ms, gen_built = lanes_gen = gen;
    if (t) L.begin(*t);
    else memset(&L.o, 0, sizeof L.o), lanes_new = true;
  }
  for (bool first = true; L.busy() && (first || time_left(kLanesUs)); first = false) lanes_piece();
}
void song_fill() {
  const song::Status s = song::status();
  sidecar_song_view_t& o = gv;
  memset(&o, 0, offsetof(sidecar_song_view_t, nblocks));
  o.valid = 1;
  o.state = s.state;
  memcpy(o.name, s.name, sizeof o.name);
  memcpy(o.project, s.project, sizeof o.project);
  memcpy(o.msg, s.msg, sizeof o.msg);
  song::config_text(s.problems, o.config, sizeof o.config);
  o.cfg_wrong = s.cfg_wrong;
  for (int k = 0; k < SSG_CFG_ROWS && k < song::kCfgRows; ++k) sniprintf(o.cfg_row[k], sizeof o.cfg_row[k], "%s", song::config_row(k));
  o.playhead = s.t_now, o.events = s.events;
  o.bpm10 = (int)((s.tempo * 10 + 60) / 120);
  o.pattern = s.pattern, o.takes = s.takes, o.take_i = s.take_i, o.recovered = s.recovered, o.settings = s.settings;
  o.undo = s.undo;
  static uint32_t length;                    // the lanes'
  if (lanes_new) {
    lanes_new = false, ++lanes_n;
    const song::Lanes& l = L.o;
    length = l.length;
    memset(&o.blocks, 0, offsetof(sidecar_song_view_t, show_req) - offsetof(sidecar_song_view_t, blocks));
    o.nblocks = l.nblocks, o.nmutes = l.nmutes, o.nscenes = l.nscenes, o.nperf = l.nperf, o.ntempo = l.ntempo;
    o.nmarks = l.nmarks, o.nlanes = l.nlanes;
    static_assert(SSG_BLOCKS == song::kLaneBlocks && SSG_MUTES == song::kLaneMutes && SSG_SCENES == song::kLaneScenes &&
                  SSG_POINTS == song::kLanePoints && SSG_TEMPO == song::kLaneTempo && SSG_LANES == song::kLanes && SSG_MARKS == 16);
    for (int i = 0; i < l.nblocks; ++i) o.blocks[i].t0 = l.blocks[i].t0, o.blocks[i].t1 = l.blocks[i].t1, o.blocks[i].v = l.blocks[i].v;
    for (int i = 0; i < l.nmutes; ++i) o.mutes[i].t0 = l.mutes[i].t0, o.mutes[i].t1 = l.mutes[i].t1, o.mutes[i].v = l.mutes[i].v;
    for (int i = 0; i < l.nscenes; ++i) o.scenes[i].t0 = l.scenes[i].t0, o.scenes[i].t1 = l.scenes[i].t1, o.scenes[i].v = l.scenes[i].v;
    for (int i = 0; i < l.nperf; ++i) o.perf[i].t = l.perf[i].t, o.perf[i].v = l.perf[i].v;
    for (int i = 0; i < l.ntempo; ++i) o.tempo[i].t = l.tempo[i].t, o.tempo[i].v = l.tempo[i].v;
    for (int i = 0; i < l.nmarks; ++i) o.marks[i] = l.marks[i];
    for (int k = 0; k < l.nlanes; ++k) {
      const song::Lane& a = l.lane[k];
      ssg_lane_t& b = o.lane[k];
      memcpy(b.label, a.label, sizeof b.label);
      b.label[sizeof b.label - 1] = 0;
      b.sidecar = a.sidecar, b.n = a.n;
      for (int i = 0; i < a.n; ++i) b.p[i].t = a.p[i].t, b.p[i].v = a.p[i].v;
    }
  }
  o.length = s.length > length ? s.length : length;
  o.show_req = song::show_requests();
  o.gen = lanes_n * 16u + (uint32_t)s.state;
}
void song_tick(uint32_t ms, bool (*time_left)(uint32_t)) {
  const uint32_t asked = song::show_requests();
  const bool shown = wants.wants(dpy::kSong);
  if (shown) lanes_tick(ms, time_left);
  if (gout || (!shown && asked == gv.show_req) || ms - song_ms < kSongMs || !song_turn.now(ms, time_left)) return;
  song_ms = ms, gout = true;
  song_fill();
}

// ---- PAT, and the locks on VOICE: the Rytm's own pattern, which upstream's rytm_dump fetches and paces while a page wants it
dpy::Pattern pv;
dpy::Sender<dpy::Pattern> pfeed;
bool pout, lost;                             // lost: the last request had no answer
uint32_t pat_gen, pat_at, pat_ms, timeouts;  // the record in pv, when it came; when `where` was made; rytm_dump's count

int pat_page() { return !wants.wants(dpy::kPattern) ? rytm_dump::kOff : wants.wants(dpy::kVoice) ? rytm_dump::kPageVoice : rytm_dump::kPagePattern; }
void pat_where(uint32_t ms) {                // upstream's words (pi/engine/kernel.cpp RytmPatWhere)
  const bool pending = rytm_dump::pending();
  const int stale = rytm_dump::stale(), age = pat_gen ? (int)(ms - pat_at) : -1;
  char* const w = pv.where;
  constexpr size_t cap = sizeof pv.where;
  if (age < 0) sniprintf(w, cap, "%s", pending ? "fetching..." : lost ? "no answer from the Rytm" : "waiting");
  else if (pending) sniprintf(w, cap, "fetching...");
  else if (lost) sniprintf(w, cap, "no answer, %d s old", age / 1000);
  else if (stale) sniprintf(w, cap, "edited: updates %s", stale == 2 ? "after STOP" : "when edits settle");
  else if (age < 2000) sniprintf(w, cap, "from the Rytm");
  else sniprintf(w, cap, "from the Rytm %d s ago", age / 1000);
  pv.stale = pending || lost || stale;
}
void pat_tick(uint32_t ms, bool (*time_left)(uint32_t)) {
  const int page = pat_page();
  if (page != rytm_dump::page()) rytm_dump::set_page(page), pat_ms = ms - kPatMs;   // turned on: a fetch at once
  if (rytm_dump::stats().timeouts != timeouts) timeouts = rytm_dump::stats().timeouts, lost = true;
  int index;
  uint32_t gen;
  const uint8_t* rec = rytm_dump::record(&index, &gen);
  if (rec && gen != pat_gen && !pout && page && pat_turn.now(ms, time_left)) {
    pat_gen = gen, pat_at = ms, lost = false;
    rytm_pattern_decode(rec, rytm_dump::kRecord, &pv.pat);
    pv.index = index, pat_ms = ms - kPatMs;
    sniprintf(pv.project, sizeof pv.project, "%s", song::status().project);
  }
  if (page && !pout && ms - pat_ms >= kPatMs) pat_ms = ms, pat_where(ms), pout = pfeed.differs(pv);
}

void resend() {
  sfeed.reset(), gfeed.reset(), pfeed.reset(), sout = sv.valid, gout = gv.valid, head_sent = -2, force = true;
  pout = false, pat_ms = now_ms() - kPatMs;
}
}  // namespace

void reset() {
  display = -1, memset(&wants, 0, sizeof wants), web = false, sgen = 0;
  memset(&sv, 0, sizeof sv), memset(&gv, 0, sizeof gv), memset(&sig, 0, sizeof sig);
  show = selected = -1, req = 0, L.stop(), lanes_new = false, gen_built = 0;
  dpy::defaults(&pv), pat_gen = timeouts = 0, lost = false, pfeed.reset();
  sout = gout = pout = false, seq_turn = song_turn = pat_turn = {};
}
bool from(int inst) {
  int first, count;
  return exb_part(req::kDisplay, -1, &first, &count) == 0 && first == inst && (display = inst, true);
}
void message(const uint8_t* d, int n) {
  if (d[0] != dpy::kWants || n < 2 + (int)sizeof wants) return;
  const uint32_t was = wants.serial;
  memcpy(&wants, d + 2, sizeof wants);
  if (wants.serial != was) resend();         // a Display that has nothing yet
}

bool command(const char* p, char* out, int cap) {
  if (strncmp(p, "seqed=", 6)) return false;
  const int pattern = seq::edit_pattern().index;
  looked = false;
  if (!strncmp(p, "seqed=show:", 11)) {      // the page's track chips
    const int t = p[11] >= '0' && p[11] <= '9' ? atoi(p + 11) : -1;
    show = t < seq::kRytmTracks ? t : -1, force = true;
    return sniprintf(out, (size_t)cap, "seqed: showing T%d", show + 1), true;
  }
  const bool undoing = !strncmp(p, "seqed=undo:", 11) || !strncmp(p, "seqed=redo:", 11);
  const char* c = strchr(p, ':');
  const int r = c ? atoi(c + 1) : -1;
  const bool track = r >= 0 && r < seq::kRytmTracks;
  if (undoing && track) seq::undo_prepare(r);   // (an edit of the Rytm's since its last level becomes one)
  if (seq_touch::apply(p, pattern, [](int t, bool create, void*) { return seq::edit_seq_track(t, create); }, nullptr, out, cap) <= 0)
    return true;
  if (!undoing && track) seq::level_taken(r);
  if (!strncmp(p, "seqed=move:", 11)) {      // NOTE EDIT's highlight goes with a note that was moved here
    int a[5] = {-1, -1, -1, -1, -1};
    const char* q = c;
    for (int k = 0; q && k < 5; ++k, q = strchr(q + 1, ':')) a[k] = atoi(q + 1);
    seq::note_moved(a[0], a[1], a[2], a[3], a[4]);
  }
  seq::touched(), force = true;
  return true;
}

void web_wants(bool on) {
  if (on && !web) force = true;
  web = on;
}
const sidecar_seq_view_t& seq_view(uint32_t* gen) { return *gen = web ? sgen : 0, sv; }

void tick(uint32_t ms, bool (*time_left)(uint32_t us)) {
  if (!wants.serial && !web) return;
  looked = false;
  if (force || seq_turn.now(ms, time_left)) seq_tick(ms);
  if (!wants.serial) return void(sout = false);   // (nobody else to send it to)
  song_tick(ms, time_left);
  pat_tick(ms, time_left);
  int budget = kBytes;
  if (sout && sfeed.send(display, sv, budget)) sout = false;
  if (gout && !sout && gfeed.send(display, gv, budget)) gout = false;
  if (pout && !sout && !gout && pfeed.send(display, pv, budget)) pout = false;
}
uint32_t wake_us() {
  if (!wants.serial) return web && force ? 1000 : web && !looked ? kSeqMs * 1000 : 0;
  if (sout || gout || pout || force || (wants.wants(dpy::kSong) && L.busy())) return 1000;
  if (!looked) return kSeqMs * 1000;         // what this step brought is looked at then
  if (wants.wants(dpy::kPattern)) return (rytm_dump::pending() || rytm_dump::stale() ? kFetchMs : kPatMs) * 1000;
  return wants.wants(dpy::kSong) ? kSongMs * 1000 : 0;
}
}  // namespace touch
}  // namespace core
