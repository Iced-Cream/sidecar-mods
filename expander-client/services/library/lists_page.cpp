// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/lists_page.cpp - see lists_page.h.
#include "lists_page.h"

#include "bank_list.h"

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

// ---- the browser: a folder for each list and its entries. The Rytm's page and the touchscreen's (touch.h) are in the same
// folder, as upstream's
constexpr char kShared[] = "/shared";
constexpr int kRoot = sizeof kShared - 1, kMost = 1024, kBite = 256, kPuts = 24;   // a step: names looked at, and put in their place
constexpr uint16_t kFolder = 0x8000;         // an entry: a folder's place in the index, or a file's
static_assert(card::kFiles <= kFolder && card::kFolders <= kFolder);

char cwd_[3][core::srclib::kPath];           // "" the root, "/Samples/Kicks", or a virtual folder
struct Entries {
  uint16_t found[2][kMost];                  // the ones that show, and those being made
  int n[2], shows;
  bool ready, making;                        // the ones that show are all; others are being made
  uint32_t gen, view;                        // the index's as that began; changes with what shows
  int looked;                                // how far it is: the folders, then the files
} dir_[3];
int of = -1;                                 // the list (0..2) that the Rytm's page browses, -1 none yet
int touched = -1;                            // and the touchscreen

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
void put(Entries& d, uint16_t e) {           // folders first, then by name
  uint16_t* const to = d.found[!d.shows];
  int& n = d.n[!d.shows];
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
  Entries& d = dir_[k];
  d.making = virtual_type(k) == 0, d.looked = 0, d.n[!d.shows] = 0;
  if (anew) d.ready = false, d.n[d.shows] = 0, ++d.view;
}
void make(int k) {
  Entries& d = dir_[k];
  if (!d.looked) {
    d.gen = idx->gen;
    if (cwd_[k][0] && !folder_there(cwd_[k])) cwd_[k][0] = 0, d.ready = false, d.n[d.shows] = 0, ++d.view;   // it went: the root
  }
  for (int b = 0, puts = 0; b < kBite && puts < kPuts; ++b, ++d.looked) {
    if (d.looked < idx->folders) {
      const char* p = idx->folder[d.looked];
      if (inside(k, p) && (cwd_[k][0] || !hidden(p + kRoot + 1))) put(d, (uint16_t)(kFolder | d.looked)), ++puts;
      continue;
    }
    const int i = d.looked - idx->folders;
    if (i >= idx->files) {
      d.making = false, d.ready = true, d.shows = !d.shows, ++d.view;
      return pages::changed();
    }
    if (idx->f[i].flags & card::kLive && inside(k, idx->f[i].path) && takes(k, idx->f[i].path)) put(d, (uint16_t)i), ++puts;
  }
}
bool settled() { return idx->whole && idx->phase != card::kWalking; }   // (a walk writes the folders again)
bool browsing(int k) {
  return k == touched || bank_list::browses(k) || (k == of && pages::shown() == &lists_page::kPage && core::ui::pool_page_browsing());
}
bool work(int k) {                           // step() has some for it
  Entries& d = dir_[k];
  if (!browsing(k) || !settled()) return false;
  if (!d.making && !virtual_type(k) && (!d.ready || d.gen != idx->gen)) list(k, false);   // (what shows stays until the new one is whole)
  return d.making;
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
  e = {x.type, x.st, x.ch, x.name, x.path, {x.size}};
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
static_assert(100 + ::pools::kErrFull == kErrFull && 100 + ::pools::kErrPath == kErrPath &&
              100 + ::pools::kErrUsed == kErrUsed && 100 + ::pools::kErrPlaying == kErrPlaying, "the shim's");
int result(int r) { return r == ::pools::kPending ? (int)kPending : r == ::pools::kOk ? (int)kOk : r == ::pools::kExisting ? (int)kExisting : 100 + r; }
}  // namespace
const char* result_text(int r) { return ::pools::result_text(r >= 100 ? r - 100 : r == kPending ? (int)::pools::kPending : r); }
int unload(int l, int c, int confirm) { return result(lists->unload(l, c, confirm, playing())); }
int set_file(int l, int c, const char* path, int* out, int confirm) { return result(lists->set_file(l, c, path, out, confirm, playing())); }
int set_special(int l, int c, int type, int id, int confirm) { return result(lists->set_special(l, c, type, id, confirm, playing())); }
int add_file(int l, int bank, const char* path, int* out) { return result(lists->add_file(l, bank, path, out, playing())); }
int add_take(int l, const char* path, int* out) { return result(lists->add_take(l, path, out, playing())); }
void row_text(int c, char out[5]) { ::pools::row_text(c, out); }
bool undo(int l) { return lists->undo(l); }
int select_unused(int l, int16_t* out, int max) {
  int n = 0;
  for (int c = 0; c < kCodes && n < max; ++c)
    if (::pools::has_file(entry(l, c)) && !lists->in_use(l, c)) out[n++] = (int16_t)c;
  return n;
}
void shown(int l, int bank) { lists->l[l].shown = (uint8_t)bank; }
int shown_bank(int l) { return lists->l[l].shown; }
bool locked(int l) { return lists->l[l].locked; }
void seen(int l, int c) { lists->seen(l, c, exb_now()); }
int users(int l, int c) { return lists->users(lists->ctx, l, c); }
int find_hash(int l, const lib::Ref& r) { return lists->find(l, r.path); }
bool pending() { return ins->nedit > 0; }
}  // namespace pools

namespace srclib {
const char* cwd(int k) { return cwd_[k]; }
bool cd(int k, const char* path) {
  if (path[0] && path[0] != '@' && !folder_there(path)) return false;
  sniprintf(cwd_[k], sizeof cwd_[k], "%s", path);
  return list(k, true), true;
}
void open(int k) { of = k, list(k, true); }
void up(int k) {
  char* cut = cwd_[k][0] == '@' ? cwd_[k] : const_cast<char*>(txt::last(cwd_[k], '/'));
  if (cut) *cut = 0;
  list(k, true);
}
bool listing_done(int k) { return virtual_type(k) || dir_[k].ready; }
int count(int k) {
  if (const int t = virtual_type(k)) return ::pools::specials(k, t);
  return (cwd_[k][0] ? 0 : virtuals(k)) + dir_[k].n[dir_[k].shows];
}
bool item(int k, int i, const char** name, bool* dir, uint32_t* size) {
  const char* n;
  bool d;
  if (!name) name = &n;
  if (!dir) dir = &d;                            // (upstream's pages leave out what they don't need)
  if (i < 0 || i >= count(k)) return false;
  if (size) *size = 0;
  if (const int t = virtual_type(k)) return *name = ::pools::special_name(k, t, i), *dir = false, true;
  const int v = cwd_[k][0] ? 0 : virtuals(k);
  if (i < v) return *name = virtual_name(k, i), *dir = true, true;
  const uint16_t e = dir_[k].found[dir_[k].shows][i - v];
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
uint32_t view_gen(int k) { return dir_[k].view; }
bool special(int k, const char* path, int* type, int* id) {
  if (path[0] != '@') return false;
  *type = virtual_type(k), *id = ::pools::special_of(k, *type, txt::last(path, '/') + 1);
  return true;
}
}  // namespace srclib

namespace ui {
namespace {
const ExtraPage kPort = {"POOL", pool_shown, pool_draw, pool_enc, pool_key, 0x0F, false, nullptr, nullptr, nullptr, false, nullptr, nullptr, true};
}  // namespace
}  // namespace ui
}  // namespace core

namespace lists_page {
void begin(::pools::Pools* l, card::Index* i, voices::Voices* v, const tables::Tables* t, const inst::Instruments* n) {
  lists = l, idx = i, vs = v, tabs = t, ins = n;
  asked = 0, of = touched = -1;
  for (Entries& d : dir_) d.n[0] = d.n[1] = d.shows = d.looked = 0, d.ready = d.making = false;
  memset(cwd_, 0, sizeof cwd_);
  core::ui::pool_page_reset();
}
bool busy() { return work(0) || work(1) || work(2); }
void step() {
  for (int k = 0; k < 3; ++k)
    if (work(k)) return make(k);
}
void touch_browses(int k) { touched = k; }
int file_at(int k, int i) {                  // the index's number of an entry's file, -1 a folder or no file
  const Entries& d = dir_[k];
  i -= cwd_[k][0] ? 0 : virtuals(k);
  if (virtual_type(k) || i < 0 || i >= d.n[d.shows] || d.found[d.shows][i] & kFolder) return -1;
  return d.found[d.shows][i];
}

// "browse=gr|wt|ms:cd:PATH|up|root|open:I" and "pool=smp|wt|inst:assign:ROW:I[:yes|:force]", upstream's words
namespace {
int number(const char** p) {
  int n = -1;
  for (; **p >= '0' && **p <= '9' && n < kMost; ++*p) n = (n < 0 ? 0 : n) * 10 + (**p - '0');
  return n;
}
void browse(const char* a, txt::Out* o) {
  static const char* const kTag[] = {"gr:", "wt:", "ms:"};
  static const char* const kOf[] = {"granular", "wavetable", "multisample"};
  int k = 0;
  while (k < 3 && !txt::starts(a, kTag[k])) ++k;
  if (k == 3) return (void)o->raw("browse: browse=gr|wt|ms:cd:PATH|up|root|open:I");
  a += 3;
  using namespace core::srclib;
  o->raw("browse: ").raw(kOf[k]);
  if (txt::starts(a, "cd:")) {
    if (!cd(k, a + 3)) return (void)o->raw(": no folder '").raw(a + 3).ch('\'');
  } else if (txt::same(a, "up")) up(k);
  else if (txt::same(a, "root")) cd(k, "");
  else if (txt::starts(a, "open:")) {
    a += 5;
    const int i = number(&a);
    const char* name;
    char path[kPath];
    bool dir = false;
    if (*a || !item(k, i, &name, &dir, nullptr) || !dir || !item_path(k, i, path, sizeof path) || !cd(k, path)) return (void)o->raw(": not a folder");
  } else return (void)o->raw(": cd:PATH|up|root|open:I");
  o->raw(" browses '").raw(cwd_[k]).ch('\'');
}
}  // namespace
bool command(const char* line, bool playing, txt::Out* o) {
  if (txt::starts(line, "browse=")) return browse(line + 7, o), true;
  if (!txt::starts(line, "pool=")) return false;
  static const char* const kTag[] = {"smp:assign:", "wt:assign:", "inst:assign:"};
  int l = 0, c = -1;
  while (l < 3 && !txt::starts(line + 5, kTag[l])) ++l;
  if (l == 3) return false;
  const char *a = line + 5 + strlen(kTag[l]), *e;
  o->raw("pool: ");
  if (!::pools::parse_row(a, &c, &e) || *e != ':') return o->raw("assign:ROW:ITEM"), true;
  const int i = number(&++e);
  const int sure = txt::same(e, ":yes") ? ::pools::kConfirmed : txt::same(e, ":force") ? ::pools::kForced : ::pools::kAsk;
  using namespace core::srclib;
  char path[kPath], row[5];
  const char* name;
  bool dir = false;
  int type = 0, id = 0, at = c, r = ::pools::kErrPath;
  if (item(l, i, &name, &dir, nullptr) && !dir && item_path(l, i, path, sizeof path))
    r = special(l, path, &type, &id) ? lists->set_special(l, c, type, id, sure, playing) : lists->set_file(l, c, path, &at, sure, playing);
  ::pools::row_text(r == ::pools::kExisting ? at : c, row);
  return o->raw(l == 0 ? "smp " : l == 1 ? "wt " : "inst ").raw(row).raw(" item: ").raw(::pools::result_text(r)), true;
}
namespace {
void each(uint64_t now) {
  if (now - asked >= 2000000 || !asked) asked = now, vs->pool_stats();
}
}  // namespace
const pages::Page kPage = {&core::ui::kPort, 13, 200000, nullptr, nullptr, each};
}  // namespace lists_page
