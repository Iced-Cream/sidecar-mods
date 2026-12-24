// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/lists_page.cpp - see lists_page.h.
#include "lists_page.h"

#include <string.h>

// Upstream's file, with the port's lists behind it (shim/lib/pools.h)
#define CORE_POLY 1
#include "../../upstream/core/ui/page_pool.cpp"

namespace {
::pools::Pools* lists;
card::Index* idx;
voices::Voices* vs;
const tables::Tables* tabs;
const inst::Instruments* ins;
uint64_t asked;                              // when BOX POOL was last asked for its room

const ::pools::Entry& entry(int l, int c) { return lists->e[l][c]; }

// ---- the browser: a folder for each list, and the entries of the one that shows
constexpr char kShared[] = "/shared";
constexpr int kRoot = sizeof kShared - 1, kMost = 1024, kBite = 256, kPuts = 24;   // a step: names looked at, and put in their place
constexpr uint16_t kFolder = 0x8000;         // an entry: a folder's place in the index, or a file's
static_assert(card::kFiles <= kFolder && card::kFolders <= kFolder);

char cwd_[3][core::srclib::kPath];           // "" the root, "/Samples/Kicks", or a virtual folder
uint16_t found[2][kMost];                    // the list that shows, and the one being made
int n_found[2], shows;
int of = -1;                                 // the list (0..2) they are for, -1 none yet
bool ready_, making;                         // the one that shows is whole; another is being made
uint32_t gen;                                // the index's as that began
int looked;                                  // how far it is: the folders, then the files

int virtuals(int k) { return k == core::pools::kSamples ? 2 : k == core::pools::kTables ? 1 : 0; }
const char* virtual_name(int k, int i) { return k == core::pools::kSamples && !i ? "@INPUTS" : "@BUILT-IN"; }
int virtual_type(int k) { return cwd_[k][0] != '@' ? 0 : cwd_[k][1] == 'I' ? ::pools::kInput : ::pools::kBuiltin; }
const char* path_of(uint16_t e) { return e & kFolder ? idx->folder[e & ~kFolder] : idx->f[e].path; }
const char* name_of(uint16_t e) { return txt::last(path_of(e), '/') + 1; }

bool hidden(const char* name) {              // the root's folders that are nobody's samples (upstream's kHidden)
  static const char* const kNames[] = {"Plugins", "PRESETS", "JUNO", "DX7", "System Volume Information", "overlays", "LOST.DIR",
                                       "$RECYCLE.BIN", "Recordings.tmp", "Bundles"};
  for (const char* n : kNames)
    if (txt::same_nocase(n, name)) return true;
  return false;
}
bool takes(int k, const char* path) {
  return k == core::pools::kInstr ? txt::ends_nocase(path, ".sfz") || txt::ends_nocase(path, ".elmulti")
                                  : txt::ends_nocase(path, ".wav") || txt::ends_nocase(path, ".aif") || txt::ends_nocase(path, ".aiff");
}
bool inside(int k, const char* path) {       // in the folder itself, not further down
  const size_t n = strlen(cwd_[k]);
  return strlen(path) > kRoot + n + 1 && !memcmp(path + kRoot, cwd_[k], n) && path[kRoot + n] == '/' && !txt::find(path + kRoot + n + 1, '/');
}
bool folder_there(const char* path) {        // "/Samples"
  for (int i = 0; i < idx->folders; ++i)
    if (txt::same(idx->folder[i] + kRoot, path)) return true;
  return false;
}
void put(uint16_t e) {                       // folders first, then by name
  uint16_t* const to = found[!shows];
  int& n = n_found[!shows];
  int lo = 0, hi = n;
  while (lo < hi) {
    const int m = (lo + hi) / 2;
    const bool before = (to[m] ^ e) & kFolder ? (to[m] & kFolder) != 0 : card::cmp_nocase(name_of(to[m]), name_of(e)) <= 0;
    if (before) lo = m + 1;
    else hi = m;
  }
  if (lo == kMost) return;
  if (n < kMost) ++n;
  memmove(to + lo + 1, to + lo, (size_t)(n - 1 - lo) * sizeof *to);
  to[lo] = e;
}
void list(int k, bool anew) {                // anew: what shows is another folder's
  of = k, making = virtual_type(k) == 0, looked = 0, n_found[!shows] = 0;
  if (anew) ready_ = false, n_found[shows] = 0;
}
void make() {
  if (!looked) {
    gen = idx->gen;
    if (cwd_[of][0] && !folder_there(cwd_[of])) cwd_[of][0] = 0, ready_ = false, n_found[shows] = 0;   // it went: the root
  }
  for (int b = 0, puts = 0; b < kBite && puts < kPuts; ++b, ++looked) {
    if (looked < idx->folders) {
      const char* p = idx->folder[looked];
      if (inside(of, p) && (cwd_[of][0] || !hidden(p + kRoot + 1))) put((uint16_t)(kFolder | looked)), ++puts;
      continue;
    }
    const int i = looked - idx->folders;
    if (i >= idx->files) {
      making = false, ready_ = true, shows = !shows;
      return pages::changed();
    }
    if (idx->f[i].flags & card::kLive && inside(of, idx->f[i].path) && takes(of, idx->f[i].path)) put((uint16_t)i), ++puts;
  }
}
bool settled() { return idx->whole && idx->phase != card::kWalking; }   // (a walk writes the folders again)
bool browsing() {
  const pages::Page* p = pages::shown();
  return of >= 0 && p == &lists_page::kPage && core::ui::pool_page_browsing();
}
}  // namespace

namespace core {
namespace pools {
const char* project() {
  static char key[12];
  sniprintf(key, sizeof key, "%lu", (unsigned long)lists->loads);
  return key;
}
const Entry& at(int l, int c) {
  static Entry e;
  const ::pools::Entry& x = entry(l, c);
  e = {x.type, x.st, x.ch, x.name, {x.size}};
  if (!x.size && has_file(e)) {
    const int i = idx->find(x.path);
    if (i >= 0 && idx->f[i].size != ~0ull) e.ref.size = idx->f[i].size;
  }
  return e;
}
Ram ram() {
  const uint64_t all = vs->ram.budget_kb, used = vs->ram.used_kb;
  return {all << 10, used << 10, 0, (uint8_t)(all ? used * 100 / all : 0)};
}
bool resident(int l, int c) {
  if (l == kSamples) return ::pools::row_of(c) && vs->row[voices::row_of(c)].st == voices::kReady;
  if (l == kTables) return tabs->resident(c) >= 0;
  const int s = ins->set_of(c);
  return s >= 0 && ins->set[s].st == inst::Set::kReady;
}
bool in_use(int l, int c) { return lists->in_use(l, c); }
bool playing() {
  struct exb_clock c;
  exb_clock(&c);
  return c.state == EXB_PLAY;
}
namespace {
int result(int r) { return r == ::pools::kPending ? (int)kPending : r == ::pools::kOk ? (int)kOk : r == ::pools::kExisting ? (int)kExisting : 100 + r; }
}  // namespace
const char* result_text(int r) { return ::pools::result_text(r >= 100 ? r - 100 : r == kPending ? (int)::pools::kPending : r); }
int unload(int l, int c, int confirm) { return result(lists->unload(l, c, confirm, playing())); }
int set_file(int l, int c, const char* path, int* out, int confirm) { return result(lists->set_file(l, c, path, out, confirm, playing())); }
int set_special(int l, int c, int type, int id, int confirm) { return result(lists->set_special(l, c, type, id, confirm, playing())); }
bool undo(int l) { return lists->undo(l); }
int select_unused(int l, int16_t* out, int max) {
  int n = 0;
  for (int c = 0; c < kCodes && n < max; ++c)
    if (::pools::has_file(entry(l, c)) && !lists->in_use(l, c)) out[n++] = (int16_t)c;
  return n;
}
void shown(int l, int bank) { lists->l[l].shown = (uint8_t)bank; }
int shown_bank(int l) { return lists->l[l].shown; }
}  // namespace pools

namespace srclib {
const char* cwd(int k) { return cwd_[k]; }
bool cd(int k, const char* path) {
  if (path[0] && path[0] != '@' && !folder_there(path)) return false;
  sniprintf(cwd_[k], sizeof cwd_[k], "%s", path);
  return list(k, true), true;
}
void open(int k) { list(k, true); }
void up(int k) {
  char* cut = cwd_[k][0] == '@' ? cwd_[k] : const_cast<char*>(txt::last(cwd_[k], '/'));
  if (cut) *cut = 0;
  list(k, true);
}
bool listing_done(int k) { return virtual_type(k) || (of == k && ready_); }
int count(int k) {
  if (const int t = virtual_type(k)) return ::pools::specials(k, t);
  return (cwd_[k][0] ? 0 : virtuals(k)) + (of == k ? n_found[shows] : 0);
}
bool item(int k, int i, const char** name, bool* dir, uint32_t* size) {
  if (i < 0 || i >= count(k)) return false;
  if (size) *size = 0;
  if (const int t = virtual_type(k)) return *name = ::pools::special_name(k, t, i), *dir = false, true;
  const int v = cwd_[k][0] ? 0 : virtuals(k);
  if (i < v) return *name = virtual_name(k, i), *dir = true, true;
  const uint16_t e = found[shows][i - v];
  return *name = name_of(e), *dir = (e & kFolder) != 0, true;
}
bool item_path(int k, int i, char* out, int cap) {   // a folder's as cd() takes it, a file's as the lists do
  const char* name;
  bool dir;
  if (!item(k, i, &name, &dir, nullptr)) return false;
  if (name[0] == '@' && !cwd_[k][0] && i < virtuals(k)) return sniprintf(out, (size_t)cap, "%s", name) < cap;
  if (virtual_type(k)) return sniprintf(out, (size_t)cap, "%s/%s", cwd_[k], name) < cap;
  return sniprintf(out, (size_t)cap, "%s%s/%s", dir ? "" : kShared, cwd_[k], name) < cap;
}
bool special(int k, const char* path, int* type, int* id) {
  if (path[0] != '@') return false;
  *type = virtual_type(k), *id = ::pools::special_of(k, *type, txt::last(path, '/') + 1);
  return true;
}
}  // namespace srclib

namespace ui {
namespace {
void no_edit() {                             // (EDIT is the last of the actions)
  if (P.act == kEdit) P.act = kUndo;
}
void enc(int e, int delta, bool f) { pool_enc(e, delta, f), no_edit(); }
const ExtraPage kPort = {"POOL", pool_shown, pool_draw, enc, pool_key, 0x0F, false, nullptr, nullptr, nullptr, false, nullptr, nullptr, true};
}  // namespace
}  // namespace ui
}  // namespace core

namespace lists_page {
void begin(::pools::Pools* l, card::Index* i, voices::Voices* v, const tables::Tables* t, const inst::Instruments* n) {
  lists = l, idx = i, vs = v, tabs = t, ins = n;
  asked = 0, of = -1, shows = 0, ready_ = making = false, n_found[0] = n_found[1] = 0;
  memset(cwd_, 0, sizeof cwd_);
  core::ui::pool_page_reset();
}
bool busy() { return browsing() && settled() && making; }
void step() {
  if (!browsing() || !settled()) return;
  if (making) return make();
  if (ready_ && gen != idx->gen && !virtual_type(of)) list(of, false);   // (what shows stays until the new one is whole)
}
namespace {
void each(uint64_t now) {
  if (now - asked >= 2000000 || !asked) asked = now, vs->pool_stats();
}
}  // namespace
const pages::Page kPage = {&core::ui::kPort, 13, 200000, nullptr, nullptr, each};
}  // namespace lists_page
