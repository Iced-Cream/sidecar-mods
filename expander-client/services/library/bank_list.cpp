// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/bank_list.cpp - see bank_list.h.
#include "bank_list.h"

#include "../../upstream/core/lib/srclib.h"
#include "../common/rec_msg.h"
#include "../common/requests.h"
#include "granular/granular.h"
#include "lib/pools.h"
#include "machines.h"
#include "presets/preset_index.h"
#include "src_page.h"
#include "status_page.h"
#include "ui/extra.h"
#include "ui/remote.h"
#include "wavetable/wavetable.h"

namespace {
constexpr uint8_t kYes = 0x44;
constexpr int kTblb = 12;
constexpr uint32_t kAgain = 2000, kWaits = 3000000, kGrainNote = 900000, kTableNote = 700000, kTail = 400000, kLook = 20000;   // us

touch::Parts x;
bool owes;                                       // the mod is to be told whether the files are open
uint8_t files[4];

// ---- a row heard: the track's voice has it as P1, and plays it once it is there
struct {
  enum : uint8_t { kNone, kWait, kNote, kFade } st;
  int inst, list, code;
  uint32_t length;
  uint64_t at;                                   // kWait: given up; else when that ends
} row;
bool param(int v) { return v < 0 || exb_send(row.inst, EXB_EV_PARAM, 0, v, nullptr, 0, 0) == 0; }
void hush() {                                    // its note ends, and its P1 is the box's again
  if (row.st == row.kNone) return;
  if (row.st == row.kNote) exb_send(row.inst, EXB_EV_RELEASE, 60, 0, nullptr, 0, 0);
  param(exb_param_value(row.inst, 0));
  row.st = row.kNone;
}
void hear(int list, int code, uint32_t length) {
  const core::ui::BankListState s = core::ui::src_bank_state();
  hush();
  if (!s.on) return;
  row.inst = touch_voice::inst_of(s.track, s.machine), row.list = list, row.code = code, row.length = length;
  if (row.inst < 0 || !param(::pools::row_of(code) << 7 | core::srclib::lo_of(code))) return;
  exb_select(row.inst);                          // (a machine not played since it was chosen rests: it would not ask for the row)
  row.st = row.kWait, row.at = exb_now() + kWaits;
}
bool there() { return !::pools::has_file(x.lists->e[row.list][row.code]) || core::pools::resident(row.list, row.code); }
void row_step(uint64_t now) {
  if (row.st == row.kWait && there()) {
    if (exb_send(row.inst, EXB_EV_TRIG, 60, 100, nullptr, 0, 0) == 0) row.st = row.kNote, row.at = now + row.length;
  } else if (row.st == row.kNote && now >= row.at) {
    if (exb_send(row.inst, EXB_EV_RELEASE, 60, 0, nullptr, 0, 0) == 0) row.st = row.kFade, row.at = now + kTail;
  }
  if (row.st != row.kNone && now >= row.at) hush();
}

presets::CardIndex& ix() { return x.pre->card; }
const presets::CardIndex::Item* item(int folder, int r) { return ix().item(folder, r); }
}  // namespace

// ---- what upstream's list asks
namespace core {
namespace gr {
void preview(int, int e) { hear(::pools::kSamples, e, kGrainNote); }
}  // namespace gr
namespace wt {
void preview(int, int e) { hear(::pools::kTables, e, kTableNote); }
}  // namespace wt

namespace ui {
void to_rytm(const uint8_t* m, int n) {          // upstream's 4A 01 track, on: the only one the list sends
  if (n != 9) return;
  const uint8_t to[4] = {'P', 'B', m[6], m[7]};
  memcpy(files, to, sizeof to);
  owes = exb_tell(files, sizeof files) != 0;
}
}  // namespace ui

namespace presets {
static_assert(kIxJuno == ::presets::kJuno && kIxFm == ::presets::kFm, "one numbering");
bool full(int kind) { return ix().full[kind]; }
bool ready() { return ix().ready; }
uint32_t gen() { return ix().gen; }
int count(int folder) { return ix().count(folder); }
const char* name(int folder, int r) {
  const ::presets::CardIndex::Item* i = item(folder, r);
  return i ? ix().name(*i) : "";
}
bool is_dir(int folder, int r) {
  const ::presets::CardIndex::Item* i = item(folder, r);
  return i && i->type == ::presets::CardIndex::kDir;
}
int child(int folder, int r) { return is_dir(folder, r) ? (int)item(folder, r)->data : folder; }
int parent(int folder) { return folder < 0 || folder >= ix().nf ? -1 : ix().f[folder].up; }
int row_in_parent(int folder) {
  const int up = parent(folder);
  for (int r = 0; r < count(up); ++r)
    if (is_dir(up, r) && (int)item(up, r)->data == folder) return r;
  return 0;
}
const char* folder_name(int folder) { return folder < 0 || folder >= ix().nf ? "" : ix().text + ix().f[folder].text; }
int rows(int kind) { return x.pre->lists.rows(kind); }
bool built_ins(int kind) { return x.pre->lists.built_in(kind); }
const char* row_name(int kind, int r, char* b, int cap) {
  char n[::presets::kShown];
  x.pre->lists.row_name(kind, r, n);
  return txt::copy(b, (size_t)cap, n), b;
}
int add(int kind, int folder, int r, bool* was_there, int at) { return x.pre->list_add(kind, folder, r, at, was_there); }
bool add_poll(int* slot, bool* was_there) { return x.pre->list_added(slot, was_there); }
}  // namespace presets
}  // namespace core

namespace bank_list {
using namespace core::ui;
void begin(const touch::Parts& p) {
  x = p, owes = false, row.st = row.kNone;
  leave();
}
void leave() {
  const BankListState s = src_bank_state();
  if (s.on) src_bank_list(s.track, 0, s.machine, 0, 0, 2);
  owes = false;
  hush();
}
bool browses(int list) {
  const BankListState s = src_bank_state();
  if (!s.on || !s.browse) return false;
  return list == (s.machine == core::kWaveMachine ? ::pools::kTables : s.machine == core::kMultiMachine ? ::pools::kInstr
                  : s.machine == core::kJuno || s.machine == core::kFm ? -1 : (int)::pools::kSamples);
}
bool msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (who != rows::kFromMod || n < 4 || d[0] != 'P' || d[1] != 'B') return false;
  const BankListState s = src_bank_state();
  src_page::redraw();
  if (d[2] == 0 && n >= 9) {
    if (d[3] >= req::kTracks || d[5] > 15) return true;
    leave();
    const int t = d[3], vi = recmsg::kVoiceOfTrack[t], m = status_page::code_of(d[4]);
    const int code = core::srclib::code_of14((d[6] & 127) << 7 | (d[7] & 127));
    src_bank_list(t, vi, m, code, 1, 0, d[5]);
    if (d[8]) src_bank_list(t, vi, m, code, 3, 6);
  } else if (d[2] == 1) {
    hush();                                      // (before the row goes out: that one is to stay)
    if (s.on) src_bank_list(s.track, 0, s.machine, 0, 0, d[3] ? 1 : 2);
  } else if (d[2] == 2 && n >= 6) {
    if (d[3] == 0 || d[3] == 7) src_bank_enc(d[3] ? 7 : s.param == kTblb ? 4 : 0, (int)d[4] - 64, d[5] != 0);
  } else if (d[2] == 3 && n >= 5) {
    // FUNC + YES on a row is the way to the files: upstream's 0026 has a word of its own for it
    if (d[3] == kYes && d[4] == 2 && !s.browse) src_bank_list(s.track, 0, s.machine, 0, 3, 0);
    else src_bank_key(d[3], d[4]);
  }
  return true;
}
// FILL's page has the last quick load of a track as its FROM and TO (../play/pool_rows.cpp)
static struct Batch {
  int kind, first, last;
} batches[req::kTracks];
static uint16_t batch_news;
static void batch_step() {
  const BankListState s = src_bank_state();
  for (int kind = 0; s.on && s.track >= 0 && s.track < req::kTracks && kind < ::pools::kLists; ++kind) {
    Batch& b = batches[s.track];
    int first, last;
    if (!fill_batch(s.track, kind, &first, &last) || (b.kind == kind + 1 && b.first == first && b.last == last)) continue;
    b = {kind + 1, first, last}, batch_news |= (uint16_t)(1u << s.track);
  }
  int play, count;
  if (!batch_news || exb_part(req::kPlay, -1, &play, &count) != 0) return;
  const int t = __builtin_ctz(batch_news);
  uint8_t m[8] = {'P', 'Q', (uint8_t)t, (uint8_t)(batches[t].kind - 1)};
  rows::put14(m + 4, (uint32_t)batches[t].first), rows::put14(m + 6, (uint32_t)batches[t].last);
  if (exb_send(play, EXB_EV_MSG, 0, 0, m, sizeof m, 0) == 0) batch_news &= (uint16_t)(batch_news - 1);
}
void step(uint64_t now) {
  batch_step();
  if (owes) owes = exb_tell(files, sizeof files) != 0;
  row_step(now);
}
uint32_t due(uint64_t now) {
  if (owes || batch_news) return kAgain;
  if (row.st == row.kNone) return ~0u;
  if (now >= row.at) return kAgain;
  const uint32_t left = (uint32_t)(row.at - now);
  return row.st == row.kWait && left > kLook ? kLook : left;
}
}  // namespace bank_list
