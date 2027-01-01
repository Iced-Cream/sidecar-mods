// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/src_page.cpp - see src_page.h.
#define CORE_MSAMP 1
#define CORE_POLY 1
#include "src_page.h"

#include <string.h>

#include "../../upstream/core/lib/srclib.h"
#include "../../upstream/core/poly.h"
#include "../../upstream/core/seq/seq.h"
#include "../common/look.h"
#include "../common/rec_msg.h"
#include "../common/requests.h"
#include "bank_list.h"
#include "chop_page.h"
#include "granular/granular.h"
#include "machines.h"
#include "shim/voices.h"
#include "src_wave.h"
#include "status_page.h"
#include "ui/extra.h"
#include "ui/widgets.h"
#include "wavetable/wavetable.h"
#include "msamp/msamp.h"

namespace {
constexpr int kFromMod = 0x3FFF;
constexpr int kInsts = 16;                   // the notes a track's machine may have
constexpr uint32_t kTick = 50000, kSoon = 25000;   // us: two looks at what may have moved, and after a turn
constexpr uint32_t kAskUs = 1000000, kLook = 250000;   // the voices are asked again; the track's machine is looked for again
constexpr uint32_t kPlayUs = 100000, kPlaySlow = 500000;   // PLAY is asked, for a machine with chords and for the others
constexpr uint32_t kFirst = 120000;          // a picture that waits for its voices' word does no longer
constexpr uint32_t kWake = 60000;            // and before that its first voice is woken
constexpr int kWhole = 8;                    // every how many asks a whole answer is due
constexpr uint32_t kTurnMs = 1500;           // a turned knob is named

touch::Parts x;
bool on_, taken_, begun_;
int track, machine;
uint8_t flag;
uint16_t val[16];                            // as the mod has them: value << 7 | fraction
int last;                                    // the knob that changed last, alone; -1
uint64_t last_at, since, asked, looked, played;
bool input, first;                           // something to draw at once; no picture of this page yet
int inst0, insts;                             // the track's instances of the machine, inst0 -1 none
uint32_t owes;                               // those asked for a whole answer that have not said anything since
int asks;                                    // since they were found
bool woken;
uint32_t list_gen_;

// ---- what the voices said
struct Notes { uint8_t n, note; uint64_t at; } notes[kInsts];   // at: the last trig, 0 none
uint16_t head[kInsts];
struct { uint8_t tag; int got; uint16_t frames, table, frames_in, table_in; float pos, pos_in; int16_t c[look::kWtCols], in[look::kWtCols]; bool any; } tabl;
constexpr int kOwn = 64;
struct Cloud {
  uint8_t flags, n;
  uint16_t source;
  float head;
  struct { uint16_t at; uint8_t amp, rev; } g[kOwn];
};
struct { Cloud c, in; uint8_t tag; int got, cols; int16_t o[look::kGrCols][2], oin[look::kGrCols][2]; bool any, outlined; } cloud[kInsts];
struct { uint8_t flags, root, loads; core::poly::Chord c; uint64_t at; bool known; } play;   // at: its last note
struct { int root; core::poly::Chord c; bool live; } chord;

void forget() {
  memset(notes, 0, sizeof notes), memset(head, 0, sizeof head);
  tabl.any = false, tabl.got = -1, tabl.frames = 0;
  for (auto& c : cloud) c.any = c.outlined = false, c.got = -1, c.in.n = 0;
  play.known = false, play.flags = 0, play.at = 0, chord = {60, {0, 0, 0, 0}, false};
  asked = played = looked = 0, inst0 = -1, insts = 0, owes = 0, asks = 0, woken = false;
}
uint32_t r32(const uint8_t* d) { return d[0] | (uint32_t)d[1] << 8 | (uint32_t)d[2] << 16 | (uint32_t)d[3] << 24; }
uint16_t r16(const uint8_t* d) { return (uint16_t)(d[0] | d[1] << 8); }
float rf(const uint8_t* d) { const uint32_t u = r32(d); float f; return memcpy(&f, &u, 4), f; }

bool chords() { return machine == core::kFm || machine == core::kMultiMachine; }
void find() {
  const int was = inst0, n = insts;
  inst0 = touch_voice::inst_of(track, machine), insts = 0;
  for (int k = 0; inst0 >= 0 && k < voices::kParts; ++k) {
    int f, c;
    if (exb_part(track, k, &f, &c) == 0 && c > 0 && f == inst0) insts = c < kInsts ? c : kInsts;
  }
  if (inst0 != was || insts != n) asked = 0, owes = 0, asks = 0, woken = false;
}
// The member of a track's voice group that rests is not called until a trig makes it play, and what it is sent waits in its queue,
// where too much of it would leave no room for the trig. So every kWhole-th ask wants a whole answer, and one that owes it is not
// asked again
void ask(uint64_t now) {
  const uint8_t m[3] = {'V', 'L', asks % kWhole == 0};
  asked = now, ++asks;
  for (int k = 0; k < insts; ++k)
    if (!(owes >> k & 1) && exb_send(inst0 + k, EXB_EV_MSG, 0, 0, m, sizeof m, 0) == 0 && m[2]) owes |= 1u << k;
}
void ask_play(uint64_t now) {
  int p, c;
  const uint8_t m[3] = {'V', 'P', (uint8_t)track};
  played = now;
  if (exb_part(req::kPlay, -1, &p, &c) == 0) exb_send(p, EXB_EV_MSG, 0, 0, m, sizeof m, 0);
}
// The chord that shows: the pads' while they played last, else the last trig's root with the knobs' chord (upstream's poly::View).
// Worked out as PLAY answers, which it is asked to at each trig, so that the two are of one moment
void view() {
  constexpr uint32_t kSame = 60000;          // a pad's note is a voice's too, a moment later
  int k = -1;
  for (int i = 0; i < insts; ++i)
    if (notes[i].at && (k < 0 || notes[i].at > notes[k].at)) k = i;
  const bool live = play.flags & look::kPlayLive && !(k >= 0 && notes[k].at > play.at + kSame);
  chord.live = live, chord.c = play.c;
  chord.root = live || play.flags & look::kPlayOwns ? play.root : k >= 0 ? notes[k].note : 60;
}

bool from_voice(int k, const uint8_t* d, uint32_t n) {
  owes &= ~(1u << k);
  const uint64_t now = exb_now();
  switch (d[1]) {
    case 'H':
      if (n >= 4) head[k] = r16(d + 2);
      return true;
    case 'N': {
      if (n < 8) return true;
      const uint32_t ms = r32(d + 4);
      notes[k].n = d[2];
      if (ms != ~0u) notes[k].note = d[3], notes[k].at = now > ms * 1000ull ? now - ms * 1000ull : 1;
      if (chords() && ms < 1000) played = 0;
      return true;
    }
    case 'F':
      if (k || n < 12) return true;          // (the track's first voice's, where upstream has one POS a track)
      tabl.tag = d[2], tabl.got = 0, tabl.frames_in = r16(d + 4), tabl.table_in = r16(d + 6), tabl.pos_in = rf(d + 8);
      if (!tabl.frames_in) tabl.frames = 0, tabl.any = true, tabl.got = -1;
      return true;
    case 'C':
      if (k || n < 4 || d[2] != tabl.tag || tabl.got != d[3]) return true;
      for (uint32_t i = 4; i + 2 <= n && tabl.got < look::kWtCols; i += 2) tabl.in[tabl.got++] = (int16_t)r16(d + i);
      if (tabl.got == look::kWtCols) memcpy(tabl.c, tabl.in, sizeof tabl.c), tabl.frames = tabl.frames_in, tabl.table = tabl.table_in, tabl.pos = tabl.pos_in, tabl.any = true, tabl.got = -1;
      return true;
    default: break;
  }
  auto& c = cloud[k];
  if (d[1] == 'S') {
    if (n < 12) return true;
    c.tag = d[2], c.got = 0, c.cols = 0;
    c.in.flags = d[3], c.in.n = d[4] < kOwn ? d[4] : kOwn, c.in.source = r16(d + 6), c.in.head = rf(d + 8);
    return true;
  }
  if (n < 3 || d[2] != c.tag || c.got < 0) return true;
  if (d[1] == 'G' && n >= 4 && d[3] == c.got)
    for (uint32_t i = 4; i + 4 <= n && c.got < c.in.n; i += 4, ++c.got) c.in.g[c.got] = {r16(d + i), d[i + 2], d[i + 3]};
  if (d[1] == 'O' && n >= 4 && d[3] == c.cols)
    for (uint32_t i = 4; i + 4 <= n && c.cols < look::kGrCols; i += 4, ++c.cols) c.oin[c.cols][0] = (int16_t)r16(d + i), c.oin[c.cols][1] = (int16_t)r16(d + i + 2);
  if (d[1] != 'E') return true;
  if (c.got == c.in.n) {
    if (c.cols == look::kGrCols) memcpy(c.o, c.oin, sizeof c.o), c.outlined = true;
    else if (!c.any || c.in.source != c.c.source) c.outlined = false;
    c.c = c.in, c.any = true;
  }
  c.got = -1;
  return true;
}

// ---- the page's values
class Values : public core::ui::Source {
 public:
  int param(int k) const override { return val[k & 15] >> 7; }
  int voice() const override { return recmsg::kVoiceOfTrack[track]; }
  int code(int k) const override { return core::srclib::code_of14(val[k & 15]); }
} values;
core::ui::PageView page_view;
core::ui::Canvas work;
const char* const kTrack[req::kTracks] = {"BD", "SD", "RS", "CP", "BT", "LT", "MT", "HT", "CH", "OH", "CY", "CB"};

using core::ui::Page;
// Upstream's voice_footer (core/ui/remote.cpp)
void value_bar(core::ui::Canvas& c, const Page& p, const char* name, int e) {
  using namespace core::ui;
  const int k = p.enc[e], v = values.param(k);
  char b[kTextLen + 1];
  const Cell* at = nullptr;
  for (int i = 0; i < p.ncells && !at; ++i)
    for (int j = 0; j < 4; ++j)
      if (p.cells[i].in[j] == k) { at = &p.cells[i]; break; }
  if (const char* nm = src_value_name(p, k, values)) {
    sniprintf(b, sizeof b, "%s %s:%.16s", name, p.label[e], nm), footer(c, b);
  } else if (at && at->kind == kList) {
    sniprintf(b, sizeof b, "%s %s:%.8s", name, p.label[e], list_name(at->names, core::eng_zone((float)v, list_count(at->names)))), footer(c, b);
  } else if (at && (at->kind == kKnobBi || at->kind == kPan)) {
    sniprintf(b, sizeof b, "%s %s:%s%d", name, p.label[e], v < 64 ? "-" : "+", v < 64 ? 64 - v : v - 64), footer(c, b, v, true);
  } else {
    sniprintf(b, sizeof b, "%s %s:%d", name, p.label[e], v), footer(c, b, v);
  }
}
bool waits() {                               // its voices have not said yet what they play
  if (inst0 < 0) return false;
  return machine == core::kWaveMachine ? !tabl.any : machine == core::kGranMachine ? !cloud[0].any : false;
}
}  // namespace

namespace src_page {
void begin(const touch::Parts& p) {
  x = p, on_ = taken_ = begun_ = false, track = 0, machine = -1, last = -1, list_gen_ = 1;
  forget(), src_wave::begin(p.lists);
}
bool on() { return on_; }
bool taken() { const bool b = taken_; return taken_ = false, b; }
bool begun() { const bool b = begun_; return begun_ = false, b; }
void redraw() { input = true; }
void lists_changed() { ++list_gen_; }

bool msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (who != kFromMod) {
    if (n < 2 || d[0] != 'V') return false;
    if (!on_) return true;
    if (d[1] == 'P') {
      if (n < 15 || d[2] != track) return true;
      const uint32_t ms = r32(d + 11);
      const uint64_t now = exb_now();
      play.flags = d[3], play.root = d[4], play.c = {d[5], d[6], d[7], d[8]}, play.loads = d[9], play.known = true;
      play.at = ms == ~0u || ms * 1000ull >= now ? 0 : now - ms * 1000ull;
      return view(), true;
    }
    if (inst0 >= 0 && who >= inst0 && who < inst0 + insts) from_voice(who - inst0, d, n);
    return true;
  }
  if (n < 4 || d[0] != 'P' || d[1] != 'X') return false;
  if (d[2] == 0x7F) return bank_list::leave(), taken_ = on_ && d[3], on_ = false, true;
  const int t = d[2] & 0x3F, from = n > 4 ? d[4] : 16, count = n > 5 ? d[5] : 0;
  if (t >= req::kTracks || !count || from + count > 16 || n < 6u + 2u * (uint32_t)count) return true;
  const int m = status_page::code_of(d[3]);
  if (!on_ || t != track || m != machine) {
    if (count != 16) return true;            // (an older one's: its whole comes)
    begun_ = on_ = true, taken_ = false, track = t, machine = m, last = -1, since = exb_now(), first = true;
    forget(), core::ui::src_list_quiet(), find();
    const core::ui::BankListState s = core::ui::src_bank_state();
    if (s.on && (s.track != t || s.machine != m)) bank_list::leave();
  }
  flag = d[3], input = true;
  for (int k = 0; k < count; ++k) val[from + k] = (uint16_t)((d[6 + 2 * k] & 127) << 7 | (d[7 + 2 * k] & 127));
  if (count == 1) last = from, last_at = exb_now();
  else core::ui::src_list_quiet();
  return true;
}
bool done(const struct exb_event& e) { return src_wave::done(e); }

void step(uint64_t now) {
  if (!on_) return;
  if (!looked || now - looked >= kLook) looked = now, find();
  if (!asked || now - asked >= kAskUs) ask(now);
  // The machine was chosen and has not been played since: its voice rests behind the one before. Made the track's, as its first note
  // would, it reads its knobs, loads its table or its source, and says what it plays
  if (!woken && owes & 1 && waits() && now - asked >= kWake) woken = exb_select(inst0) == 0;
  if (!played || now - played >= (chords() ? kPlayUs : kPlaySlow)) ask_play(now);
  if (core::sample_machine(machine)) src_wave::step((uint32_t)(now / 1000));
  if (machine == core::kChopMachine) chop_page::src_step(track, now);
}
uint32_t due(uint64_t now) {
  if (!on_) return ~0u;
  (void)now;
  return input || first ? kSoon : kTick;
}
bool draw(core::ui::Canvas& to, uint64_t now, bool whole) {
  using namespace core::ui;
  if (!on_) return false;
  if (first && waits() && now - since < kFirst) return false;
  input = false;
  if (whole || first) page_view.invalidate();
  first = false;
  const int vi = values.voice();
  chop_page::src_track(track);
  const Page* const open = src_bank_page(track, machine);
  const Page* p = open ? open : page_for_voice(machine, vi, values.param(11));
  if (!open) p = p ? src_list_page(chord_view_page(src_view_page(p), values), values) : nullptr;
  int drawn = 0;
  if (p) {
    char right[12];
    sniprintf(right, sizeof right, "%s%s", kTrack[track], play.flags & look::kPlayOwns ? " POLY" : "");
    int e = -1;
    for (int i = 0; i < 8 && last >= 0; ++i)
      if (p->enc[i] == last) { e = i; break; }
    const bool turned = e >= 0 && now - last_at < kTurnMs * 1000ull;
    if (!voice_screen(work, page_view, *p, values, right, 0, 0, turned ? e : -1, true, &drawn)) {
      page_view.draw(work, *p, values, right, 0, 0);
      value_bar(work, *p, kTrack[track], e < 0 ? 0 : e);
    }
  }
  chop_page::src_track(-1);
  if (!p) return false;
  to = work;
  return true;
}
}  // namespace src_page

// ---- what upstream's page code asks
namespace core {
namespace {
using ::pools::Entry;
int rows_there() { return x.lists->ready() ? ::pools::kCodes : 0; }
const Entry* entry(int l, int e) { return e >= 0 && e < rows_there() ? &x.lists->e[l][e] : nullptr; }
int within(int e) { const int n = rows_there(); return !n ? -1 : e < 0 ? 0 : e >= n ? n - 1 : e; }
const char* name_of(int l, int e) {          // as upstream's srclib.cpp compose()
  const Entry* p = entry(l, within(e));
  return !p ? "" : !::pools::row_of(within(e)) || p->type == ::pools::kOff ? "OFF" : p->type == ::pools::kEmpty ? "---" : p->name;
}
const char* group_of(int l, int e) {
  static const char* const kGroup[8] = {"BANK A", "BANK B", "BANK C", "BANK D", "BANK E", "BANK F", "BANK G", "BANK H"};
  const Entry* p = entry(l, e);
  return !p ? "" : p->type == ::pools::kInput ? "LIVE" : p->type == ::pools::kBuiltin ? "BUILT-IN" : kGroup[::pools::bank_of(e)];
}
int lib_of(int l, int e) {
  const Entry* p = entry(l, e);
  return !p || p->type == ::pools::kOff || !::pools::row_of(e) ? srclib::kLibOff : p->type == ::pools::kEmpty ? srclib::kLibHole
         : ::pools::has_file(*p) && p->st == ::card::kMissing ? srclib::kLibMissing : srclib::kLibNone;
}
const char* note_of(int l, int e, char* b, int cap) {
  if (cap < 1) return "";
  b[0] = 0;
  if (e > 0 && e < rows_there()) touch_lists::note(l, e, b, cap);
  return b;
}
}  // namespace

namespace gr {
int entries() { return rows_there(); }
const char* entry_name(int e) { return name_of(::pools::kSamples, e); }
const char* entry_group(int e) { return group_of(::pools::kSamples, e); }
int entry_lib(int e) { return lib_of(::pools::kSamples, e); }
const char* entry_note(int e, char* b, int cap) { return note_of(::pools::kSamples, e, b, cap); }
uint32_t list_gen() { return list_gen_; }
int src_entry(int, int v) { return within(v); }
// Every note of a track is a voice of its own here, with grains of its own: together they are what upstream's one voice has
bool viz(int, Viz* o) {
  o->n = 0, o->entry = -1;
  int k = 0;
  while (k < insts && !(cloud[k].any && cloud[k].c.flags & look::kGrSource)) ++k;
  if (k == insts) return false;
  const Cloud& f = cloud[k].c;
  for (int i = k; i < insts; ++i)            // the head: of a note that sounds, if any does
    if (cloud[i].any && cloud[i].c.n) { k = i; break; }
  o->entry = f.source, o->live = f.flags & look::kGrLive, o->frozen = f.flags & look::kGrFrozen;
  o->anim = f.flags & look::kGrAnim ? 1.0f : 0.0f, o->head = cloud[k].c.head;
  for (int i = 0; i < insts; ++i)
    for (int g = 0; cloud[i].any && g < cloud[i].c.n && o->n < kMaxGrains; ++g, ++o->n)
      o->pos[o->n] = cloud[i].c.g[g].at / 65535.0f, o->amp[o->n] = cloud[i].c.g[g].amp / 255.0f, o->rev[o->n] = cloud[i].c.g[g].rev;
  return true;
}
int viz_wave(int, int cols, float* mn, float* mx) {
  for (int k = 0; k < insts; ++k) {
    if (!cloud[k].any || !cloud[k].outlined) continue;
    if (cols > look::kGrCols) cols = look::kGrCols;
    for (int c = 0; c < cols; ++c) mn[c] = cloud[k].o[c][0] / 32768.0f, mx[c] = cloud[k].o[c][1] / 32768.0f;
    return cols;
  }
  return 0;
}
}  // namespace gr

namespace wt {
int entries() { return rows_there(); }
const char* entry_name(int e) { return name_of(::pools::kTables, e); }
const char* entry_group(int e) { return group_of(::pools::kTables, e); }
int entry_lib(int e) { return lib_of(::pools::kTables, e); }
const char* entry_note(int e, char* b, int cap) { return note_of(::pools::kTables, e, b, cap); }
uint32_t list_gen() { return list_gen_; }
int src_entry(int, int v) { return within(v); }
int voice_entry(int) { return tabl.frames ? tabl.table : -1; }
float viz_pos(int, int* frames) { return *frames = tabl.frames, tabl.pos < 0 ? 0.0f : tabl.pos > 1 ? 1.0f : tabl.pos; }
int viz_frame(int, float, int cols, float* y) {
  if (!tabl.frames) return 0;
  if (cols > look::kWtCols) cols = look::kWtCols;
  for (int c = 0; c < cols; ++c) y[c] = tabl.c[c] * look::kWtScale;
  return cols;
}
}  // namespace wt

namespace msamp {
int entries() { return rows_there(); }
const char* entry_name(int e) { return name_of(::pools::kInstr, e); }
const char* entry_group(int e) { return group_of(::pools::kInstr, e); }
int entry_lib(int e) { return lib_of(::pools::kInstr, e); }
const char* entry_note(int e, char* b, int cap) { return note_of(::pools::kInstr, e, b, cap); }
uint32_t list_gen() { return list_gen_; }
int src_entry(int, int v) { return within(v); }
}  // namespace msamp

namespace poly {
View view(int) { return {chord.root, chord.c, chord.live}; }
int voice_notes(int) {
  int n = 0;
  for (int k = 0; k < insts; ++k) n += notes[k].n;
  return n;
}
}  // namespace poly
namespace seq {
const Stats& stats() {
  static Stats s;
  return s.loads = play.loads, s;
}
}  // namespace seq

namespace ui {
bool remote_voice_smpl(int) { return machine == kSmplMachine; }
}  // namespace ui

bool voice_sound(int, VoiceSound* o) { return o->machine = machine, true; }
int dsp_playhead(int) {
  for (int k = 0; k < insts; ++k)
    if (head[k]) return head[k] - 1;
  return -1;
}
// Upstream's voices.cpp, 135 to 145
constexpr int kPlays = 9;
int dsps_play_zone(bool smpl, float play) { return smpl ? rytm::SampleModes::Zone(play, kPlays) : -1; }
int dsps_mode_of(bool smpl, float play) {
  const int z = dsps_play_zone(smpl, play);
  if (z < 0) return rytm::SampleModes::Zone(play, rytm::SampleModes::kModes);
  return z <= kPlayRev ? rytm::SampleModes::kOneShot : z <= kPlayRlp ? rytm::SampleModes::kLoop : z - 2;
}
const char* dsps_play_name(bool smpl, float play) {
  static const char* const n[kPlays] = {"FWD", "REV", "FLP", "RLP", "SLICE", "GRAIN", "STRCH", "PLUCK", "WAVE"};
  const int z = dsps_play_zone(smpl, play);
  return z < 0 ? rytm::SampleModes::Name(dsps_mode_of(smpl, play)) : n[z];
}

// JUNO's and 6-OP FM's presets: the project's lists, or the built-in ones
const uint8_t* JunoBytes::operator[](int) const {
  const char* name;
  return x.pre->lists.pick(val[0] >> 7, &name);
}
int JunoList::listed() const { return x.pre->lists.l[presets::kJuno].n; }
jlib::Patch JunoList::slot(int s) const {
  const presets::Row& r = x.pre->lists.l[presets::kJuno].row[s];
  return {r.used, r.name};
}
int FmList::listed() const { return x.pre->lists.l[presets::kFm].n; }
bool FmList::voice(int e, uint8_t* b) const {
  const presets::Row& r = x.pre->lists.l[presets::kFm].row[e];
  if (!r.used || !r.have) return false;
  return memcpy(b, r.b, 128), true;
}
const uint8_t* dx7::rom_bank(int b) { return presets::rom_voice(32 * b); }
}  // namespace core
namespace juno {
PatchName PatchNames::operator[](int pat) const {
  PatchName p;
  return presets::Presets::factory(pat, &p.name), p;
}
}  // namespace juno
