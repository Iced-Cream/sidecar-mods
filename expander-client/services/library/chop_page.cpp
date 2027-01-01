// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/chop_page.cpp - see chop_page.h.
#include "chop_page.h"

#include <string.h>

#include "../common/page_codes.h"
#include "../common/rec_msg.h"
#include "../common/requests.h"
#include "machines.h"
#include "sidecar_chop.h"
#include "src_page.h"
#include "status_page.h"
#include "ui/widgets.h"

namespace {
using slices::Slot;
using slices::Voice;
constexpr int kFromMod = 0x3FFF;
constexpr int kBins = core::chop::kBins, kMostBins = (1 << 22) / kBins, kCols = 128, kHeads = core::chop::kPerVoice;
constexpr uint32_t kFrame = 50000;           // us: the playheads' too
constexpr uint32_t kLookUs = 100000;         // the tracks' machines are looked up again
constexpr uint32_t kAgainUs = 200000;        // an outline the voice does not go on with
constexpr uint32_t kHeadsUs = 1000000, kHeadsOld = 300000;   // the playheads are asked for; and are over, without a word
constexpr uint32_t kTapUs = 150000;          // a LAZY tap the voice has nothing to say to

slices::Slices* cut;
uint64_t now_, looked;
uint32_t chops;                              // the tracks that play CHOP, a bit each

struct Sample {                              // a track's, as the voice can say what is in it
  uint16_t row, slot;
  uint32_t frames;
  bool operator==(const Sample& o) const { return row == o.row && slot == o.slot && frames == o.frames; }
};
struct View {
  uint32_t a, b;
  int cols;
  bool operator==(const View& o) const { return a == o.a && b == o.b && cols == o.cols; }
};
constexpr int kWide = SCH_COLS;             // the touchscreen's columns, kCols of them asked for at a time
static_assert(kWide >= kCols, "the page's and the touchscreen's are in one array");
// What the voice says of a track's sample, for one who shows it: this page, or the touchscreen's. The voice works out one
// outline at a time, so the two take turns
struct Look {
  int track;                                 // whose playheads these are, -1 none
  Sample of;                                 // whose outline this is; frames 0 none
  int8_t bin[kMostBins][2];
  uint32_t bins;                             // so many are here
  int16_t col[2][kWide][2];                  // the columns there are, and those on their way
  View had, comes, wants;                    // cols 0: none. comes: asked for, unless `whole`
  int got, piece;                            // of `comes`; and where the piece asked for begins
  bool whole, wants_whole;                   // the bins are what was asked for; they are wanted
  uint8_t tag;
  uint16_t asked;                            // the voice
  uint64_t since;                            // it was asked, or last went on with it; 0: nothing is on its way

  uint32_t head[kHeads];
  int heads;
  uint64_t heads_at, heads_asked;

  void begin() { track = -1, of = Sample{}, bins = 0, had = comes = wants = View{}, wants_whole = false, since = 0, heads = 0, heads_asked = 0; }
  void about(const Sample& s) {              // another sample: nothing is known of it
    if (of == s) return;
    of = s, bins = 0, had.cols = 0, since = 0;
  }
  uint32_t all_bins() const { return (of.frames + kBins - 1) / kBins; }
  int piece_end() const { return piece + kCols < comes.cols ? piece + kCols : comes.cols; }
  bool waits(uint64_t now) const { return since && now - since < kAgainUs; }
  void show(int t) {
    if (t != track) track = t, heads = 0, heads_asked = 0;
  }
  void ask(uint64_t now, Look* other);
  bool outlined(uint16_t who, const uint8_t* d, uint32_t n);
  bool headed(uint16_t who, const uint8_t* d, uint32_t n);
  bool step(uint64_t now, Look* other);
  int outline(uint32_t a, uint32_t b, int cols, float* mn, float* mx);
};
Look mine, screen;                           // the Rytm's page's, the touchscreen's

int as_ = -1;                                // the track whose SRC page is being drawn (src_page.h), for upstream's voices
uint32_t news;                               // another with each outline that came
int on(int t) { return as_ >= 0 ? as_ : t; }

uint32_t r32(const uint8_t* d) { return d[0] | (uint32_t)d[1] << 8 | (uint32_t)d[2] << 16 | (uint32_t)d[3] << 24; }
void w32(uint8_t* d, uint32_t v) { d[0] = (uint8_t)v, d[1] = (uint8_t)(v >> 8), d[2] = (uint8_t)(v >> 16), d[3] = (uint8_t)(v >> 24); }

// The Rytm's outputs, BD SD RS/CP BT LT MT/HT CH/OH CY/CB (status_page.h)
bool two_tracks(int voice) { return voice == 2 || voice >= 5; }
int output_of_track(int t) {
  static const uint8_t kVoice[req::kTracks] = {0, 1, 2, 2, 3, 4, 5, 5, 6, 6, 7, 7};
  return kVoice[t];
}
bool has_chop(int t) {                       // a machine of its own, by the second knob
  int first, count;
  struct exb_param p;
  for (int k = 0; k < voices::kParts; ++k)
    if (exb_part(t, k, &first, &count) == 0 && count > 0 && exb_param_info(first, 1, &p) == 0 && !strncmp(p.name, "SLC", sizeof p.name)) return true;
  return false;
}
// A track may still have a CHOP that it played before: what the mod says of the output decides, which of two tracks on one is
// not always the one asked for
void look_up() {
  const uint64_t now = exb_now();
  if (looked && now - looked < kLookUs) return;
  looked = now, chops = 0;
  for (int t = 0; t < req::kTracks; ++t) {
    const int v = output_of_track(t);
    if (has_chop(t) && (two_tracks(v) || status_page::machine_of(v) == core::kChopMachine)) chops |= 1u << t;
  }
}

bool sample_of(int t, Sample* s) {           // it is in the pool
  const Slot* x = t >= 0 && t < req::kTracks ? cut->slot_of(t) : nullptr;
  if (!x) return false;
  const int row = voices::row_of(x->code);
  const voices::Row& w = cut->vs->row[row];
  if (w.st != voices::kReady || !w.frames) return false;
  *s = {(uint16_t)row, w.slot, w.frames < 1u << 22 ? w.frames : 1u << 22};
  return true;
}
// The next piece of the outline, if one is missing
void Look::ask(uint64_t now, Look* other) {
  const bool cols = wants.cols && !(wants == had), rest = wants_whole && bins < all_bins();
  if (waits(now) && (whole ? rest && !cols : cols && wants == comes)) return;   // on its way
  if (since) since = 0;
  const Voice* y = cut->voice_of(track);
  if ((!cols && !rest) || !y) return;
  if (other->waits(now) && !(cols && other->whole)) return;   // (columns go before the other's bins, which go on after them)
  other->since = 0;
  if (cols && !(wants == comes)) comes = wants, got = 0;
  uint8_t m[16] = {'C', 'O', ++tag, 0, (uint8_t)of.row, (uint8_t)(of.row >> 8), (uint8_t)of.slot, (uint8_t)(of.slot >> 8)};
  whole = !cols;
  if (cols) {
    const double span = (double)(comes.b - comes.a) / comes.cols;
    piece = got = got / kCols * kCols;
    const int to = piece_end();
    m[3] = (uint8_t)(to - piece);
    w32(m + 8, comes.a + (uint32_t)(span * piece)), w32(m + 12, to == comes.cols ? comes.b : comes.a + (uint32_t)(span * to));
  } else {
    w32(m + 8, bins), w32(m + 12, 0);
  }
  asked = y->inst;
  if (exb_send(asked, EXB_EV_MSG, 0, 0, m, sizeof m, 0) == 0) since = now;
}
bool Look::outlined(uint16_t who, const uint8_t* d, uint32_t n) {   // true: there is more to show
  const int count = d[3], size = whole ? 2 : 4;
  const uint32_t first = r32(d + 4), here = whole ? bins : (uint32_t)(got - piece);
  if (who != asked || !since || d[2] != tag || n < 8u + (uint32_t)(count * size) || first != here) return false;   // (a piece is missing: asked for again)
  since = exb_now();
  if (whole) {
    for (int k = 0; k < count && bins < all_bins(); ++k, ++bins) bin[bins][0] = (int8_t)d[8 + 2 * k], bin[bins][1] = (int8_t)d[9 + 2 * k];
    if (bins == all_bins()) since = 0;
    return true;
  }
  for (int k = 0; k < count && got < comes.cols; ++k, ++got)
    for (int e = 0; e < 2; ++e) col[1][got][e] = (int16_t)(d[8 + 4 * k + 2 * e] | d[9 + 4 * k + 2 * e] << 8);
  if (got == piece_end()) since = 0;       // the next piece
  if (got < comes.cols) return false;
  memcpy(col[0], col[1], sizeof col[0]), had = comes, comes = View{}, since = 0;
  return true;
}
bool Look::headed(uint16_t who, const uint8_t* d, uint32_t n) {
  const Voice* y = track >= 0 ? cut->voice_of(track) : nullptr;
  if (!y || y->inst != who) return false;
  const int was = heads;
  heads = 0, heads_at = exb_now();
  for (int k = 0; k < d[2] && k < kHeads && n >= 6u + 3u * (uint32_t)k; ++k) head[heads++] = d[3 + 3 * k] | (uint32_t)d[4 + 3 * k] << 8 | (uint32_t)d[5 + 3 * k] << 16;
  return heads || was;
}
bool Look::step(uint64_t now, Look* other) {   // true: the playheads are gone
  const bool over = heads && now - heads_at >= kHeadsOld;
  if (over) heads = 0;
  const Voice* y = track >= 0 ? cut->voice_of(track) : nullptr;
  if (!y) return over;
  if (!heads_asked || now - heads_asked >= kHeadsUs) {
    const uint8_t m[2] = {'C', 'H'};
    if (exb_send(y->inst, EXB_EV_MSG, 0, 0, m, sizeof m, 0) == 0) heads_asked = now;
  }
  Sample s;
  if (sample_of(track, &s) && s == of) ask(now, other);
  return over;
}
// Upstream's rule for which it is, the bins or the frames, a column each
int Look::outline(uint32_t a, uint32_t b, int cols, float* mn, float* mx) {
  if (b > of.frames) b = of.frames;
  if (a >= b) return 0;
  const double span = (double)(b - a) / cols;
  const bool far = span >= 2.0 * kBins;
  wants_whole = true;                        // (a view from afar is one turn away)
  wants = far ? View{} : View{a, b, cols};
  for (int c = 0; c < cols; ++c) {
    int lo = 0, hi = 0;
    if (far) {
      uint32_t i0 = a + (uint32_t)(span * c), i1 = a + (uint32_t)(span * (c + 1));
      if (i1 > b) i1 = b;
      for (uint32_t k = i0 / kBins; k < (i1 + kBins - 1) / kBins && k < bins; ++k) {
        const int l = bin[k][0] * 256, h = bin[k][1] * 256;
        lo = l < lo ? l : lo, hi = h > hi ? h : hi;
      }
    } else if (c < had.cols) {
      lo = col[0][c][0], hi = col[0][c][1];
    }
    mn[c] = (float)lo / 32768.0f, mx[c] = (float)hi / 32768.0f;
  }
  return cols;
}
}  // namespace

namespace core {
namespace chop {
using namespace slices;
bool forced(int) { return false; }
const Map* map_of(int t) {
  const Slot* x = cut->slot_of(on(t));
  return x ? &x->m : nullptr;
}
uint32_t map_gen(int t) {                    // (with its slices, the sample's arrival and its outline's: each comes after the map has its id)
  const Slot* x = cut->slot_of(on(t));
  Sample s;
  return (x ? x->id ^ (uint32_t)(x->st << 8 | x->m.n) * 16777619u : 0) ^ news * 40503u ^ (sample_of(on(t), &s) ? 0x80000000u : 0);
}
bool sample_ready(int t) {
  Sample s;
  return sample_of(on(t), &s);
}
bool map_dirty(int t) {
  const Slot* x = cut->slot_of(t);
  return x && x->dirty;
}
int outline(int t, uint32_t a, uint32_t b, int cols, float* mn, float* mx) {
  Sample s;
  if (!sample_of(on(t), &s) || cols <= 0 || cols > kCols || b <= a) return 0;
  return mine.about(s), mine.outline(a, b, cols, mn, mx);
}
int playheads(int t, int32_t* pos, int max) {
  int n = 0;
  for (; on(t) == mine.track && n < mine.heads && n < max; ++n) pos[n] = (int32_t)mine.head[n];
  return n;
}

bool edit_grid(int t, int n) { return cut->edit_now(t, kGrid, 0, n); }
bool edit_transient(int t, int sens) { return cut->edit_now(t, kTrans, 0, sens); }
bool transient_busy(int t) { return cut->transient_on(t); }
bool edit_add(int t, uint32_t frame) { return cut->edit_now(t, kAdd, 0, (int)frame); }
bool edit_del(int t, int k) { return cut->edit_now(t, kDel, k + 1); }
bool edit_merge(int t, int k) { return cut->edit_now(t, kMerge, k + 1); }
bool edit_start(int t, int k, int32_t frame) { return cut->edit_now(t, kStart, k + 1, frame); }
bool edit_end(int t, int k, int32_t frame) { return cut->edit_now(t, kEnd, k + 1, frame); }
bool edit_field(int t, int k, int f, int value) { return cut->edit_now(t, kSet, k + 1, value, f); }
bool edit_field_all(int t, int f, int value) { return cut->edit_now(t, kSet, 0, value, f); }
bool edit_undo(int t) { return cut->edit_now(t, kUndo); }

int latency() { return cut->latency(); }
void set_latency(int frames) { cut->lat = frames < 0 ? -1 : frames > 9600 ? 9600 : frames; }
bool lazy_on(int t) {
  const Voice* y = cut->voice_of(t);
  return y && y->lazy.on;
}
const Lazy* lazy_state(int t) {
  const Voice* y = cut->voice_of(t);
  return y ? &y->lazy : nullptr;
}
bool lazy_arm(int t) { return sample_ready(t) && cut->edit_now(t, kArm); }
int32_t lazy_tap(int t) {                    // (the marker comes when the voice has said how far it was)
  if (!cut->edit_now(t, kTapNow)) return -1;
  return cut->tapped = now_, 0;
}
bool lazy_undo(int t) { return cut->edit_now(t, kBack); }
bool lazy_stop(int t, bool keep) { return cut->edit_now(t, keep ? kStop : kCancel); }
void audition(int t, int k) { cut->edit_now(t, kPlay, k + 1); }

bool resample(int t, int k, bool fx) { return sample_ready(t) && cut->edit_now(t, kResample, k + 1, fx); }
int resample_state(int* slice, char* row) {
  if (slice) *slice = cut->rs.k;
  if (row) txt::copy(row, 8, cut->rs.row);
  return cut->rs.st;
}
bool resample_answer(bool yes) {
  if (!yes || cut->rs.st != slices::kRsOffer) return cut->keep_slice() && !yes;
  if (cut->edit_now(cut->rs.track, kReplace)) return true;
  return cut->keep_slice(), false;           // (its track has another sample now)
}
}  // namespace chop

namespace ui {
namespace {
int chop_machine(int t) {
  look_up();
  return t >= 0 && t < req::kTracks && chops >> t & 1 ? kChopMachine : -1;
}
}  // namespace
int remote_selected_track(uint32_t*) { return -1; }
int remote_track_voice(int t) { return t; }
int remote_param_write(int t, int, int k, int value, int lo) {
  const uint32_t v = (uint32_t)value << 7 | (uint32_t)lo;
  const uint8_t m[6] = {'P', 'W', (uint8_t)t, (uint8_t)k, (uint8_t)(v & 127), (uint8_t)(v >> 7 & 127)};
  return exb_tell(m, sizeof m) == 0;
}
}  // namespace ui
}  // namespace core

// Upstream's file. (AUTO's machines are asked for by the same name: samp_page.cpp)
#define CORE_MSAMP 1
#define CORE_POLY 1
#define remote_track_machine chop_machine
#include "../../upstream/core/ui/page_chop.cpp"
#undef remote_track_machine

namespace chop_page {
namespace {
void opened() { mine.track = -1, mine.heads = 0, mine.heads_asked = 0, mine.wants = View{}, mine.wants_whole = false, cut->refused = -1, cut->tapped = 0; }
void step(uint64_t now) {
  now_ = now;
  const int t = core::ui::ed_voice();
  mine.show(t);
  if (cut->tapped && now - cut->tapped >= kTapUs) cut->tapped = 0, cut->refused = slices::kTap;   // (the sample has ended)
  if (cut->refused >= 0) {
    const int what = cut->refused;
    cut->refused = -1;
    if (what == slices::kAdd) core::ui::say("NO ROOM FOR A MARKER");
    if (what == slices::kTap) core::ui::say("TAP REFUSED");
    if (what == slices::kResample) core::ui::say("RESAMPLE: NOT NOW");
    pages::changed();
  }
  if (mine.step(now, &screen)) pages::changed();
}
}  // namespace

namespace {
int8_t lately[req::kTracks];                 // the slice a track's voice last played, as its playheads say: from 1, 0 none
void forget();
}  // namespace
void begin(slices::Slices* s) {
  cut = s, now_ = exb_now(), looked = 0, chops = 0;
  mine.begin(), screen.begin(), forget(), memset(lately, 0, sizeof lately);
  core::ui::ed = core::ui::Ed{false, -1, 0, 0, 1, 16, 64, 0, -1, false, "", 0, 0, false, false, false, 0, 0};
  opened();
}
bool msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (who == kFromMod) {
    if (n < 4 || d[0] != 'P' || d[1] != 'O' || d[2] != page_codes::kChop) return false;
    if (d[3] < req::kTracks) looked = 0, core::ui::chop_page_open(d[3]);
    return true;
  }
  if (n >= 8 && d[0] == 'C' && d[1] == 'O') {
    if (mine.outlined(who, d, n)) ++news, pages::changed();
    screen.outlined(who, d, n);
    return true;
  }
  if (n < 3 || d[0] != 'C' || d[1] != 'H') return false;
  if ((pages::shown() || src_page::on()) && mine.headed(who, d, n)) pages::changed();
  screen.headed(who, d, n);
  return true;
}
// ---- the picture over the SRC page
void src_track(int t) { as_ = t; }
void src_step(int t, uint64_t now) { mine.show(t), mine.step(now, &screen); }

// ---- the touchscreen's page (touch.h)
namespace {
int texts;                                   // the slices whose settings are in the view, of the map `of_map`
uint32_t of_map;
const char* text_of;
static_assert(SCH_SLICES == core::chop::kMaxSlices && SCH_FIELDS == core::chop::kFields && SCH_HEADS == kHeads, "upstream's page is of one version");
}  // namespace

int output_of(int track) { return output_of_track(track); }
int track_of(int voice, int selected) {      // the track whose CHOP that is, -1 none has one
  look_up();
  if (selected >= 0 && selected < req::kTracks && chops >> selected & 1) return selected;
  int first = -1;
  for (int t = 0; t < req::kTracks; ++t) {
    if (!(chops >> t & 1)) continue;
    if (recmsg::kVoiceOfTrack[t] == voice) return t;
    if (first < 0) first = t;
  }
  return first;
}
void show(int track) { screen.show(track), screen.wants = track < 0 ? View{} : screen.wants, screen.wants_whole = screen.wants_whole && track >= 0; }
bool follow(uint64_t now) { return screen.track >= 0 && screen.step(now, &mine); }
namespace {
void forget() { texts = 0, text_of = nullptr; }
}  // namespace
// Upstream's pi/engine/chopview_pi.cpp Fill, the slices' settings some at a time. false: the rest at the next call
bool view(sidecar_chop_view_t* o, uint32_t a, uint32_t b) {
  constexpr int kBite = 4;
  using namespace core::chop;
  const int t = screen.track;
  if (t < 0) return memset(o, 0, sizeof *o), forget(), true;
  if (!o->valid) memset(o, 0, sizeof *o), forget();
  o->valid = 1, o->voice = recmsg::kVoiceOfTrack[t], o->track = t;
  const Slot* x = cut->slot_of(t);
  const Map* m = x ? &x->m : nullptr;
  Sample s = {};
  const bool in = sample_of(t, &s);
  if (in) screen.about(s);
  o->ready = in && m;
  o->frames = in ? s.frames : 0, o->rate = m ? m->rate : 0;
  sniprintf(o->name, sizeof o->name, "%s", m ? m->name : "");
  if (!m) o->n = 0, forget();
  else {
    if (text_of != x->path || of_map != x->id) forget(), text_of = x->path, of_map = x->id;
    o->n = m->n;
    for (int k = 0; k < SCH_SLICES; ++k) o->start[k] = k < o->n ? m->s[k].start : 0, o->end[k] = k < o->n ? m->s[k].end : 0;
    for (const int to = texts + kBite; texts < o->n && texts < to; ++texts)
      for (int f = 0; f < SCH_FIELDS; ++f) {
        char* q = o->ftext[texts][f];
        memset(q, 0, SCH_TEXT);
        o->field[texts][f] = field_get(m->s[texts], f), field_text(m->s[texts], f, o->rate, q, SCH_TEXT);
      }
    if (texts < o->n) return false;
  }
  for (int f = 0; f < SCH_FIELDS; ++f) sniprintf(o->fname[f], sizeof o->fname[f], "%s", field_name(f)), field_range(f, &o->flo[f], &o->fhi[f]);
  static float mn[SCH_COLS], mx[SCH_COLS];
  o->ncols = o->nheads = 0;
  if (o->ready) {
    if (b > o->frames) b = o->frames;
    if (b <= a) a = 0, b = o->frames;
    o->a = a, o->b = b;
    o->ncols = screen.outline(a, b, SCH_COLS, mn, mx);
    for (int i = 0; i < o->ncols; ++i) o->lo[i] = (short)(mn[i] * 32767.0f), o->hi[i] = (short)(mx[i] * 32767.0f);
    o->nheads = screen.heads;
    if (screen.heads) lately[t] = 0;
    for (int i = 0; i < screen.heads; ++i) {
      o->head[i] = screen.head[i];
      for (int k = 0; k < o->n; ++k)
        if (o->head[i] >= o->start[k] && o->head[i] < o->end[k]) lately[t] = (int8_t)(k + 1);
    }
  }
  const Lazy* l = lazy_state(t);
  o->lazy = l && l->on, o->lazy_n = o->lazy ? l->n : 0;
  for (int i = 0; i < o->lazy_n; ++i) o->lazy_at[i] = l->at[i];
  o->lazy_pos = o->lazy && screen.heads ? screen.head[0] : 0;
  const Voice* y = cut->voice_of(t);
  const int slc = y ? exb_param_value(y->inst, 1) : -1;
  o->slc = slc < 0 ? 0 : (slc >> 7) * 64 / 128;
  o->played = lately[t] - 1;
  o->dirty = x && x->dirty;
  o->rs_state = resample_state(&o->rs_slice, o->rs_row);
  o->lat = latency();
  return true;
}
const pages::Page kPage = {&core::ui::kChopPage, 0, kFrame, opened, nullptr, step};
}  // namespace chop_page
