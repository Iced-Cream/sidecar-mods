// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/touch_lists.cpp - the touchscreen's machine view and POOL page (touch.h): upstream's
// pi/engine/wgview_pi.cpp Fill, a part of it a step.
#include <math.h>
#include <string.h>

#define CORE_MSAMP 1
#include "../../upstream/core/lib/srclib.h"
#include "../common/rec_msg.h"
#include "../common/requests.h"
#include "chop_page.h"
#include "lists_page.h"
#include "machines.h"
#include "sidecar_wgview.h"
#include "status_page.h"
#include "table_looks.h"
#include "touch.h"
#include "touch_look.h"
#include "touch_zones.h"
#include "wavetable/wavetable.h"

extern "C" int sniprintf(char* out, size_t cap, const char* f, ...);   // ../play/libc.cpp

namespace {
using pools::Entry;
using pools::kCodes;
constexpr uint32_t kRoomUs = 2000000;        // BOX POOL is asked for its room
constexpr int kPos = 1, kTableB = 12, kMix = 14, kWarp = 2, kHold = 10, kAnim = 11;   // parameters, from 0
static_assert(WGV_SAMPLES == pools::kSamples && WGV_TABLES == pools::kTables && WGV_INSTR == pools::kInstr, "upstream's numbers");
static_assert(WGV_RT_INSTR == pools::kInstrument && WGV_RT_BUILTIN == pools::kBuiltin && WGV_CODES == kCodes, "upstream's numbers");

touch::Parts x;
touch_lists::Ask of;                         // what is being filled
int stage, at;                               // and how far it is
uint64_t asked;

// ---- which voice
struct Machine { int kind, track, inst; };   // kind WGV_NONE: none of the three
int kind_of(int t, int part, int* inst) {    // a machine's, by the names of its knobs
  int first, count;
  struct exb_param p;
  if (exb_part(t, part, &first, &count) != 0 || count <= 0 || exb_param_info(first, 0, &p) != 0) return WGV_NONE;
  *inst = first;
  if (!strncmp(p.name, "TBL", sizeof p.name)) return WGV_WAVETABLE;
  if (!strncmp(p.name, "INST", sizeof p.name)) return WGV_MULTISAMPLE;
  return !strncmp(p.name, "SRC", sizeof p.name) && exb_param_info(first, 1, &p) == 0 && !strncmp(p.name, "POS", sizeof p.name) ? WGV_GRANULAR : WGV_NONE;
}
using touch_look::machine;                   // what the voices say of themselves
int flag_of(int kind) { return kind == WGV_GRANULAR ? core::kGranMachine : kind == WGV_WAVETABLE ? core::kWaveMachine : core::kMultiMachine; }
// A track keeps the machines it played before: the mod's word on the voice decides, and where two tracks are one voice and it is
// neither's of these, any there is will do (as chop_page.cpp)
Machine on_track(int t) {
  const uint8_t says = status_page::machine_of(chop_page::output_of(t));
  const bool two = t == 2 || t == 3 || t >= 6;
  Machine any = {WGV_NONE, -1, -1};
  for (int p = 0; p < voices::kParts; ++p) {
    int inst = -1;
    const int k = kind_of(t, p, &inst);
    if (k == WGV_NONE) continue;
    if (says == flag_of(k)) return {k, t, inst};
    if (two && any.kind == WGV_NONE) any = {k, t, inst};
  }
  return any;
}
Machine on_voice(int v) {
  for (int t = 0; t < req::kTracks; ++t)
    if (v >= 0 && recmsg::kVoiceOfTrack[t] == v) {
      const Machine m = on_track(t);
      if (m.kind != WGV_NONE) return m;
    }
  return {WGV_NONE, -1, -1};
}
Machine find(int want, int selected) {       // upstream's order: the Rytm's selected track, the voice tapped, any
  const Machine tapped = on_voice(want);
  if (selected >= 0) {
    const Machine m = on_track(selected);
    if (m.kind != WGV_NONE && (tapped.kind == WGV_NONE || m.kind != WGV_MULTISAMPLE)) return m;
  }
  if (tapped.kind != WGV_NONE) return tapped;
  for (int v = 0; v < 8; ++v) {
    const Machine m = on_voice(v);
    if (m.kind != WGV_NONE) return m;
  }
  return tapped;
}
Machine now_ = {WGV_NONE, -1, -1};            // the one being filled
int list_of(int kind) { return kind == WGV_GRANULAR ? pools::kSamples : kind == WGV_WAVETABLE ? pools::kTables : kind == WGV_MULTISAMPLE ? pools::kInstr : -1; }
int shown_list() { return of.pool_page ? of.list : list_of(now_.kind); }   // the POOL page's tab, else the voice's machine's
int knob(int p) {                            // 0..127, as the box holds it
  const int v = exb_param_value(now_.inst, p);
  return v < 0 ? 0 : v >> 7;
}
int row_picked(int p) {                      // the code in a knob of 14 bits (sample_rows.h)
  const int v = exb_param_value(now_.inst, p);
  return v < 0 ? -1 : pools::code((v & 127) >> 4, v >> 7);
}

void listen() {                              // ... which is asked for as long as the view is made
  uint8_t flag = 0;
  const int m = now_.kind == WGV_NONE ? -1 : flag_of(now_.kind);
  const bool current = m >= 0 && status_page::machine_on(now_.track, &flag) && status_page::code_of(flag) == m;
  machine.follow(m, now_.track, now_.inst, current, exb_now());
}

// ---- a row
enum Load { kNone, kLoading, kIn, kFailed };
Load loaded(int l, int c) {
  if (!pools::row_of(c)) return kNone;
  if (l == pools::kSamples) {
    const voices::Row& r = x.vs->row[voices::row_of(c)];
    return r.st == voices::kNone ? kNone : r.st == voices::kReady ? kIn : kLoading;
  }
  if (l == pools::kTables) return x.tabs->resident(c) >= 0 ? kIn : x.tabs->failed(c) ? kFailed : x.tabs->st != tables::Tables::kIdle && x.tabs->code == c ? kLoading : kNone;
  const int s = x.ins->set_of(c);
  if (s < 0) return kNone;
  const uint8_t st = x.ins->set[s].st;
  return st == inst::Set::kReady ? kIn : st == inst::Set::kFailed ? kFailed : kLoading;
}
void bank_rows(sidecar_wg_view_t* o, int l, int bank, int from, int n) {
  for (int r = from; r < from + n; ++r) {
    const int c = pools::code(bank, r);
    const Entry& e = x.lists->e[l][c];
    const int t = r ? e.type : (int)pools::kOff;
    char* name = o->rname[r];
    memset(name, 0, WGV_NAME);
    txt::copy(name, WGV_NAME, !r ? "OFF" : t == pools::kEmpty ? "" : e.name);
    unsigned f = 0, u = 0;
    if (r && t != pools::kEmpty) {
      const Load in = loaded(l, c);
      if (e.st == card::kMissing) f |= WGV_RF_MISSING;
      else if (e.st == card::kChanged) f |= WGV_RF_CHANGED;
      f |= in == kLoading ? WGV_RF_LOADING : in == kFailed ? WGV_RF_FAILED : in == kIn ? WGV_RF_RAM : 0;
      if (x.lists->used[l][c]) f |= WGV_RF_USED;
      if (pools::has_file(e) && e.ch) f |= e.ch >= 2 ? WGV_RF_ST : WGV_RF_MONO;
    }
    if (r) u = (unsigned)x.lists->users(x.lists->ctx, l, c);
    o->rtype[r] = (uint8_t)t, o->rflags[r] = (uint8_t)f, o->rusers[r] = (uint8_t)(u > 255 ? 255 : u);
  }
}
}  // namespace
void touch_lists::note(int l, int c, char* b, int cap) {   // the machines' entry_note(), as far as it is known here
  const Entry& e = x.lists->e[l][c];
  b[0] = 0;
  if (!pools::has_file(e)) return;
  switch (loaded(l, c)) {
    case kFailed: sniprintf(b, cap, "FAILED"); break;
    case kLoading: sniprintf(b, cap, "LOADING"); break;
    case kNone: sniprintf(b, cap, e.st == card::kMissing ? "MISSING" : ""); break;
    case kIn: {
      const uint32_t tenths = e.rate ? (uint32_t)((uint64_t)e.frames * 10 / e.rate) : 0;
      if (l == pools::kTables) sniprintf(b, cap, "%d FRAMES", x.tabs->slot[x.tabs->resident(c)].frames);
      else if (l == pools::kInstr) sniprintf(b, cap, x.ins->set[x.ins->set_of(c)].ram ? "RAM" : "STREAM");
      else if (l == pools::kSamples && tenths) sniprintf(b, cap, "%lu.%lu S", (unsigned long)(tenths / 10), (unsigned long)(tenths % 10));
    }
  }
}

namespace {
// ---- the browser's items that are in the list already: by their content, or their place
uint32_t key[kCodes][2];                     // a row's, 0 none
uint32_t sha_key(const uint8_t* s) {
  uint32_t k;
  memcpy(&k, s, 4);
  return k | 1;
}
void keys(int l, int from, int n) {
  for (int c = from; c < from + n; ++c) {
    const Entry& e = x.lists->e[l][c];
    const bool file = pools::has_file(e);
    key[c][0] = file && e.has_sha ? sha_key(e.sha) : 0;
    key[c][1] = file ? card::key_of(e.path) : e.type == pools::kInput || e.type == pools::kBuiltin ? 0xFFFF0000u | (uint32_t)e.type << 8 | e.id : 0;
  }
}
int row_with(int l, int i, const char* path) {
  int type = 0, id = 0;
  if (core::srclib::special(l, path, &type, &id)) {
    for (int c = 0; c < kCodes; ++c)
      if (key[c][1] == (0xFFFF0000u | (uint32_t)type << 8 | (uint32_t)id) && x.lists->e[l][c].type == type) return c;
    return -1;
  }
  const int f = lists_page::file_at(l, i);
  if (f < 0) return -1;
  const card::File& g = x.idx->f[f];
  const uint32_t a = x.idx->hashed(f) ? sha_key(g.sha) : 0, b = card::key_of(g.path);
  for (int c = 0; c < kCodes; ++c) {
    const Entry& e = x.lists->e[l][c];
    if (a && key[c][0] == a && !memcmp(e.sha, g.sha, 32)) return c;
    if (key[c][1] == b && pools::has_file(e) && txt::same_nocase(e.path, g.path)) return c;
  }
  return -1;
}
bool browser(sidecar_wg_view_t* o, int l) {  // some items; true: that is all
  constexpr int kBite = 12;
  namespace lib = core::srclib;
  static uint32_t shown;
  if (!at) {
    shown = lib::view_gen(l);
    memset(o->lib_cwd, 0, sizeof o->lib_cwd);
    sniprintf(o->lib_cwd, sizeof o->lib_cwd, "%s", lib::cwd(l));
    o->lib_total = lib::count(l), o->lib_done = lib::listing_done(l), o->lib_n = 0;
  } else if (shown != lib::view_gen(l)) {    // another folder meanwhile
    return at = 0, false;
  }
  const char* name;
  bool dir;
  for (int k = 0; k < kBite; ++k, ++at) {
    char path[lib::kPath];
    if (at >= WGV_LIB || !lib::item(l, at, &name, &dir, nullptr)) {
      o->lib_n = at, o->lib_gen = shown + 1;
      return true;
    }
    memset(o->lib_name[at], 0, WGV_LNAME), txt::copy(o->lib_name[at], WGV_LNAME, name);
    o->lib_flags[at] = (uint8_t)((dir ? WGV_LIB_DIR : 0) | (name[0] == '@' || o->lib_cwd[0] == '@' ? WGV_LIB_VIRT : 0));
    o->lib_row[at] = (short)(dir || !lib::item_path(l, at, path, sizeof path) ? -1 : row_with(l, at, path));
  }
  return false;
}

// ---- the pictures
int table_shown = -1;                        // whose stack o has: a code, and its slot's file
uint64_t table_stamp;
void column(const float* a, const float* b, float t, float* y) {   // upstream's viz_frame: level 0, some of its samples
  a += core::wt::level_off(0), b += core::wt::level_off(0);
  for (int c = 0; c < WGV_COLS; ++c) {
    const int i = c * core::wt::kFrame / WGV_COLS;
    y[c] = a[i] + (b[i] - a[i]) * t;
  }
}
bool table(sidecar_wg_view_t* o, int c) {
  const Entry* e = c >= 0 ? &x.lists->e[pools::kTables][c] : nullptr;
  const int s = e && pools::has_file(*e) ? x.tabs->resident(c) : -1;
  const bool own = e && e->type == pools::kBuiltin && e->id < looks::kTables;
  const auto& said = machine.tabl;           // (a voice that has not said yet: the knob)
  o->pos = !said.any || !said.frames ? knob(kPos) / 127.0f : said.pos < 0 ? 0.0f : said.pos > 1 ? 1.0f : said.pos;
  o->frames = s >= 0 ? x.tabs->slot[s].frames : own ? looks::kFrames : 0;
  if (!o->frames) return o->ncols = 0, table_shown = -1, true;
  o->ncols = WGV_COLS;
  static_assert(looks::kCols == WGV_COLS && looks::kStack == WGV_STACK, "table_looks.cpp's");
  const float* mem = s >= 0 ? x.tabs->slot[s].mem : nullptr;
  const auto frame = [&](float pos, float* y) {
    const int n = mem ? o->frames : looks::kStack;   // (a built-in table: the nine there are)
    const float p = pos * (float)(n - 1);
    const int f = (int)p, g = f + 1 < n ? f + 1 : f;
    if (mem) return column(mem + (size_t)f * core::wt::kFrameFloats, mem + (size_t)g * core::wt::kFrameFloats, p - (float)f, y);
    for (int k = 0; k < WGV_COLS; ++k) y[k] = ((float)looks::kLook[e->id][f][k] + (float)(looks::kLook[e->id][g][k] - looks::kLook[e->id][f][k]) * (p - (float)f)) / 127.0f;
  };
  const uint64_t stamp = mem ? x.tabs->slot[s].made : 1;
  if (c != table_shown || stamp != table_stamp) {   // the stack only when it is another table
    if (at < WGV_STACK) return frame((float)at / (WGV_STACK - 1), o->stack[at]), ++at, false;
    table_shown = c, table_stamp = stamp;
  }
  if (!own || !said.drawn || said.table != e->id) return frame(o->pos, o->cur), true;
  static_assert(look::kWtTouch == WGV_COLS, "look.h's");
  for (int k = 0; k < WGV_COLS; ++k) o->cur[k] = said.c[k] * look::kWtScale;
  return true;
}
void grains(sidecar_wg_view_t* o, int c) {   // upstream's core::gr::viz(), of what the track's voices said
  static const char* const kCycle[8] = {"8BAR", "4BAR", "2BAR", "1BAR", "1/2", "1/4", "1/8", "1/16"};
  constexpr int kFreeze = 120;               // upstream's kHoldFreeze
  const int hold = knob(kHold), anim = knob(kAnim);
  o->live = c > 0 && x.lists->e[pools::kSamples][c].type == pools::kInput, o->frozen = hold >= kFreeze;
  o->head = knob(kPos) / 127.0f, o->anim = anim / 127.0f, o->n = o->ncols = 0;
  if (int k = machine.first_cloud(); k >= 0) {
    const words::Cloud& f = machine.cloud[k].c;
    o->live = (f.flags & look::kGrLive) != 0, o->frozen = (f.flags & look::kGrFrozen) != 0;
    for (int i = k; i < machine.insts; ++i)  // the head: of a note that sounds, if any does
      if (machine.cloud[i].any && machine.cloud[i].c.n) { k = i; break; }
    o->head = machine.cloud[k].c.head;
    for (int i = 0; i < machine.insts; ++i) {
      const auto& v = machine.cloud[i];
      for (int g = 0; v.any && g < v.c.n && o->n < WGV_GRAINS; ++g, ++o->n)
        o->gpos[o->n] = v.c.g[g].at / 65535.0f, o->gamp[o->n] = v.c.g[g].amp / 255.0f, o->grev[o->n] = v.c.g[g].rev;
    }
    for (int i = 0; i < machine.insts && !o->ncols; ++i) {
      const auto& v = machine.cloud[i];
      if (!v.any || !v.outlined) continue;
      static_assert(look::kGrTouch == WGV_COLS, "look.h's");
      o->ncols = WGV_COLS;
      for (int x = 0; x < WGV_COLS; ++x) o->wmn[x] = v.o[x][0] / 32768.0f, o->wmx[x] = v.o[x][1] / 32768.0f;
    }
  }
  memset(o->hold_text, 0, sizeof o->hold_text), memset(o->anim_text, 0, sizeof o->anim_text);
  if (o->frozen) sniprintf(o->hold_text, sizeof o->hold_text, "FRZ");
  else sniprintf(o->hold_text, sizeof o->hold_text, "%d", hold * 99 / (kFreeze - 1));
  sniprintf(o->anim_text, sizeof o->anim_text, "%s", anim < 1 ? "OFF" : kCycle[anim / 16]);
}
}  // namespace

namespace touch_lists {
void begin(const touch::Parts& p) {
  x = p, stage = at = 0, asked = 0, table_shown = -1, table_stamp = 0, of = Ask{}, now_ = {WGV_NONE, -1, -1};
}
void again() { stage = at = 0; }
void step(uint64_t now, bool on) {
  lists_page::touch_browses(on && of.browser && shown_list() >= 0 ? shown_list() : -1);
  if (on && (!asked || now - asked >= kRoomUs)) asked = now, x.vs->pool_stats();
}
bool fill(sidecar_wg_view_t* o, const Ask& a, bool playing) {
  constexpr int kRows = 16, kSome = 64, kKeys = 128;
  if (!(a == of)) of = a, again();
  const auto next = [](int s) { stage = s, at = 0; };
  enum { kHead, kRowsIn, kUnused, kCounts, kKeysIn, kBrowser, kPicture };
  const int l = shown_list();
  switch (stage) {
    case kHead: {
      const int was = o->kind;
      now_ = find(of.voice, of.selected), listen();
      const int c = now_.kind == WGV_NONE ? -1 : row_picked(0);
      o->kind = now_.kind, o->track = now_.track, o->voice = now_.track < 0 ? 0 : recmsg::kVoiceOfTrack[now_.track];
      memset(o->name, 0, sizeof o->name);
      if (c > 0) txt::copy(o->name, sizeof o->name, x.lists->e[list_of(o->kind)][c].name);
      if (o->kind != was) o->ncols = o->n = o->frames = o->live = o->frozen = o->ms_ready = o->ms_nz = 0, table_shown = -1;
      return next(shown_list() < 0 ? kPicture : kRowsIn), false;
    }
    case kRowsIn:
      bank_rows(o, l, of.bank < 0 || of.bank > 7 ? 0 : of.bank, at, kRows);
      if ((at += kRows) < WGV_ROWS) return false;
      if (of.unused) o->nunused = 0;
      return next(of.unused ? kUnused : kCounts), false;
    case kUnused:
      for (const int to = at + kSome; at < to; ++at)
        if (pools::has_file(x.lists->e[l][at]) && !x.lists->in_use(l, at)) o->unused[o->nunused++] = (short)at;
      return at < kCodes ? false : (next(kCounts), false);
    case kCounts:
      o->count[at] = x.lists->count(at);
      if (++at < WGV_LISTS) return false;
      return next(of.browser ? kKeysIn : kPicture), false;
    case kKeysIn:
      keys(l, at, kKeys);
      if ((at += kKeys) < kCodes) return false;
      return next(kBrowser), false;
    case kBrowser:
      if (browser(o, l)) next(kPicture);
      return false;
    default: break;
  }
  const int c = o->kind == WGV_NONE ? -1 : row_picked(0);
  o->tbl_file = o->kind == WGV_WAVETABLE && *core::wt::entry_path(c);   // (its EDIT opens the file in SAMPLE EDIT)
  if (o->kind == WGV_WAVETABLE && !table(o, c)) return false;
  if (o->kind == WGV_MULTISAMPLE && !touch::zones(*x.ins, o, c, &at)) return false;
  if (o->kind == WGV_MULTISAMPLE) machine.keys(o->ms_keys);
  if (o->kind == WGV_GRANULAR) grains(o, c);
  // the rest of the list, and what the voice plays of it
  o->list = l, o->bank = of.bank < 0 || of.bank > 7 ? 0 : of.bank;
  o->sel = o->sel_b = -1, o->mix0 = 0;
  memset(o->note, 0, sizeof o->note), memset(o->name_b, 0, sizeof o->name_b);
  if (!of.unused) o->nunused = 0;
  if (l >= 0) {
    const auto& L = x.lists->l[l];
    o->locked = L.locked, o->playing = playing;
    memset(o->lock_why, 0, sizeof o->lock_why), memset(o->warn, 0, sizeof o->warn);
    if (L.locked && L.why) txt::copy(o->lock_why, sizeof o->lock_why, L.why);
    txt::copy(o->warn, sizeof o->warn, pools::kUnusedWarning);
    const voices::Ram& m = x.vs->ram;
    o->ram_known = m.budget_kb > 0, o->ram_mb = m.used_kb >> 10, o->ram_budget_mb = m.budget_kb >> 10;
    o->ram_pct = m.budget_kb ? (int)((uint64_t)m.used_kb * 100 / m.budget_kb) : 0;
    if (list_of(o->kind) == l) {
      o->sel = c;
      if (c > 0) touch_lists::note(l, c, o->note, sizeof o->note);
    }
    if (o->kind == WGV_WAVETABLE) {
      const int b = row_picked(kTableB), warp = knob(kWarp) * 9 / 128;   // (../wavetable/wt_svc.cpp: 3 FM, 8 RM)
      if (list_of(o->kind) == l) o->sel_b = b;
      if (o->sel_b >= 0) txt::copy(o->name_b, sizeof o->name_b, pools::row_of(b) ? x.lists->e[pools::kTables][b].name : "OFF");
      o->mix0 = !(knob(kMix) > 0 || warp == 3 || warp == 8);
    }
  }
  return again(), true;
}
bool pick(const char* a) {
  static const struct { const char* w; uint8_t kind, p; } kWords[] = {
      {"gr=pick:", WGV_GRANULAR, 0}, {"wt=pick:", WGV_WAVETABLE, 0}, {"wt=pickb:", WGV_WAVETABLE, kTableB}, {"msamp=pick:", WGV_MULTISAMPLE, 0}};
  for (const auto& w : kWords) {
    if (!txt::starts(a, w.w)) continue;
    a += strlen(w.w);
    int c;
    const char* end;
    const int v = a[0] - '0';
    if (v < 0 || v > 7 || a[1] != ':' || !pools::parse_row(a + 2, &c, &end) || *end) return exb_log("pick:V:ROW"), true;
    const Machine m = now_.track >= 0 && now_.kind == w.kind && recmsg::kVoiceOfTrack[now_.track] == v ? now_ : on_voice(v);
    if (m.kind != w.kind) return exb_log("pick: the voice has another machine"), true;
    const uint32_t to = (uint32_t)pools::row_of(c) << 7 | (uint32_t)pools::bank_of(c) << 4;
    const uint8_t t[6] = {'P', 'W', (uint8_t)m.track, w.p, (uint8_t)(to & 127), (uint8_t)(to >> 7)};
    return exb_tell(t, sizeof t), true;
  }
  return txt::starts(a, "gr=") || txt::starts(a, "wt=") || txt::starts(a, "msamp=");
}
}  // namespace touch_lists
