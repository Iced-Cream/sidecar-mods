// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/box_browser.cpp - see box_browser.h.
#include "box_browser.h"

#include "../common/sample_rows.h"

namespace box_browser {
namespace {
constexpr char kRoot[] = "/shared/Samples";
constexpr int kBite = 256, kPuts = 24;          // a step: names looked at, and put in their place
constexpr uint32_t kPieceUs = 20000;            // between two pieces: the box's inbox holds 2 KB and is read 20 times a second at worst
constexpr int kHead = 18, kFixed = 9;           // a piece's, an entry's bytes before its name
constexpr uint32_t kJunoSize = 24, kVoiceSize = 128;   // what upstream gives a patch and a voice

void put16(uint8_t* o, uint32_t v) { o[0] = (uint8_t)v, o[1] = (uint8_t)(v >> 8); }
void put32(uint8_t* o, uint32_t v) { put16(o, v), put16(o + 2, v >> 16); }
uint32_t get16(const uint8_t* d) { return d[0] | (uint32_t)d[1] << 8; }
uint32_t get32(const uint8_t* d) { return get16(d) | get16(d + 2) << 16; }
uint16_t check_of(const char* s) {
  const uint32_t h = card::key_of(s);
  return (uint16_t)(h ^ h >> 16);
}
const char* name_of(const char* path) { return txt::last(path, '/') + 1; }
bool inside(const char* folder, const char* path) {   // in the folder itself, not further down
  const size_t n = strlen(folder);
  return txt::starts_nocase(path, folder) && path[n] == '/' && path[n + 1] && !txt::find(path + n + 1, '/');
}
bool sample(const char* path) { return txt::ends_nocase(path, ".wav") || txt::ends_nocase(path, ".aif") || txt::ends_nocase(path, ".aiff"); }
bool preset(const presets::CardIndex::Item& i) { return i.type == presets::CardIndex::kPatch || i.type == presets::CardIndex::kVoice; }
bool cards(const presets::CardIndex& c, const presets::CardIndex::Item& i) {   // not a built-in, nor the folder of them
  if (i.type != presets::CardIndex::kDir) return preset(i);
  const presets::CardIndex::Item* const in = c.item((int)i.data, 0);
  return !in || (in->type != presets::CardIndex::kFactoryPatch && in->type != presets::CardIndex::kRomVoice);
}
}  // namespace

void Browser::init(card::Index* i, pools::Pools* l, presets::Presets* p) {
  idx = i, lists = l, pre = p;
  memset(path, 0, sizeof path);
  memcpy(path[0], kRoot, sizeof kRoot);
  st = kIdle, n = sent = n_loads = at_load = 0, reading = false, send_at = load_at = 0;
}
bool Browser::settled() const { return idx->whole && idx->phase != card::kWalking && pre->card.ready; }   // (a walk writes the folders again)

// By its path, so that a folder most likely has the same number with the next instance: the browser may stand in it
int Browser::number(const char* p) {
  if (strlen(p) >= sizeof path[0]) return -1;
  if (txt::same_nocase(p, kRoot)) return 0;
  uint32_t at = card::key_of(p) % (kNumbers - 1);
  for (int k = 0; k < kNumbers - 1; ++k, at = (at + 1) % (kNumbers - 1)) {
    char* const x = path[at + 1];
    if (!x[0]) return memcpy(x, p, strlen(p) + 1), (int)at + 1;
    if (txt::same_nocase(x, p)) return (int)at + 1;
  }
  return -1;
}
int Browser::preset_folder(const char* p) const {   // of the presets' index, -1 none
  char x[card::kPath];
  for (int f = 0; f < pre->card.nf; ++f)
    if (pre->card.path(f, x) && txt::same_nocase(x, p)) return f;
  return -1;
}
uint16_t Browser::up(const char* p) {
  char x[card::kPath];
  const char* const cut = txt::last(p, '/');
  txt::copy(x, sizeof x, p, (size_t)(cut - p));
  const int k = txt::same_nocase(p, kRoot) ? -1 : txt::same_nocase(x, "/shared") ? 0 : number(x);
  up_key = k < 0 ? 0 : card::key_of(path[k]);
  return k < 0 ? kNo : (uint16_t)k;
}
// The folder asked for gets its path under the asker's number: another instance may have given that number (box_browser.h).
// The path that had it can lose it: who stands there asks with its key too, and a load has its file's check
void Browser::find() {
  char* const here = path[folder];
  if (!folder || (here[0] && (!key || card::key_of(here) == key))) return;
  for (int i = 0; key && i < idx->folders; ++i) {
    const char* const p = idx->folder[i];
    if (card::key_of(p) == key && txt::starts_nocase(p, kRoot) && p[sizeof kRoot - 1] == '/' && strlen(p) < sizeof path[0])
      return (void)memcpy(here, p, strlen(p) + 1);
  }
  char x[card::kPath];
  for (int f = 0; key && f < pre->card.nf; ++f)
    if (pre->card.path(f, x) && card::key_of(x) == key && strlen(x) < sizeof path[0]) return (void)memcpy(here, x, strlen(x) + 1);
  memcpy(here, kRoot, sizeof kRoot);
}

bool Browser::msg(uint16_t who, const uint8_t* d, uint32_t len) {
  if (who != rows::kFromMod || len < 2 || d[0] != 'P' || (d[1] != 'D' && d[1] != 'L')) return false;
  if (d[1] == 'D' && len >= 12) {
    const uint16_t f = (uint16_t)get16(d + 2);
    has = get32(d + 4);
    key = get32(d + 8);
    if (st == kIdle || f != folder) folder = f, st = kWait;   // (asked again meanwhile: it is on its way)
  } else if (d[1] == 'L' && len >= 8) {
    if (n_loads == kLoads) return exb_log("pool: LOAD TO PROJ: too many at once"), true;
    load[(at_load + n_loads++) % kLoads] = {(uint16_t)get16(d + 2), (uint16_t)get16(d + 4), (uint16_t)get16(d + 6)};
  }
  return true;
}

// ---- a listing
void Browser::add(uint16_t id, uint16_t check, uint32_t size, const char* name, bool wav) {
  if (n == kMost) return;
  Entry& x = e[n++];
  int k = 0;
  for (; name[k] && k < kName - 1; ++k) x.name[k] = name[k] >= 32 && name[k] < 127 ? name[k] : '?';
  x.name[k] = 0;
  if (wav && txt::ends_nocase(x.name, ".wav")) x.name[k - 4] = 0;
  x.id = id, x.check = check, x.size = size;
}
void Browser::add_folder(const char* p, const char* name) {
  const int k = number(p);
  if (k > 0) add((uint16_t)(kFolder | k), 0, card::key_of(p), name, false);
}
void Browser::put(uint16_t x) {                 // folders first, then by name
  int lo = 0, hi = n;
  while (lo < hi) {
    const int m = (lo + hi) / 2;
    const bool before = (found[m] ^ x) & kFolder ? (found[m] & kFolder) != 0 : card::cmp_nocase(name_of(path_of(found[m])), name_of(path_of(x))) <= 0;
    if (before) lo = m + 1;
    else hi = m;
  }
  if (lo == kMost) return;
  if (n < kMost) ++n;
  memmove(found + lo + 1, found + lo, (size_t)(n - 1 - lo) * sizeof *found);
  found[lo] = x;
}
void Browser::preset_list(int f) {              // (the index has them in order, folders first)
  const presets::CardIndex& c = pre->card;
  char p[card::kPath];
  for (int r = 0; r < c.count(f); ++r) {
    const presets::CardIndex::Item& i = *c.item(f, r);
    if (i.type == presets::CardIndex::kDir && cards(c, i) && c.path((int)i.data, p)) add_folder(p, c.name(i));
    if (preset(i)) add((uint16_t)r, check_of(c.name(i)), i.type == presets::CardIndex::kVoice ? kVoiceSize : kJunoSize, c.name(i), false);
  }
}
void Browser::make() {
  if (folder >= kNumbers) return n = 0, parent = 0, up_key = 0, made();   // no number of ours
  if (looked < 0) find();
  const char* const here = path[folder];
  const bool first = txt::same_nocase(here, kRoot);
  if (looked < 0) {
    gen = idx->gen, looked = 0, n = 0, parent = up(here);
    if (const int f = preset_folder(here); f >= 0) return preset_list(f), made();
  }
  if (gen != idx->gen) return (void)(looked = -1);   // (files came or went)
  for (int b = 0, puts = 0; b < kBite && puts < kPuts; ++b, ++looked) {
    if (looked < idx->folders) {
      if (inside(here, idx->folder[looked])) put((uint16_t)(kFolder | looked)), ++puts;
      continue;
    }
    const int i = looked - idx->folders;
    if (i < idx->files) {
      if (idx->f[i].flags & card::kLive && inside(here, idx->f[i].path) && sample(idx->f[i].path)) put((uint16_t)i), ++puts;
      continue;
    }
    const int all = n;
    n = 0;
    for (int f = 0; first && f < pre->card.nf; ++f) {
      bool any = false;
      for (int r = 0; pre->card.f[f].up < 0 && r < pre->card.count(f) && !any; ++r)
        any = cards(pre->card, *pre->card.item(f, r));
      char p[card::kPath];
      if (any && pre->card.path(f, p)) add_folder(p, name_of(p));
    }
    for (int k = 0; k < all; ++k) {
      const char* const p = path_of(found[k]);
      if (found[k] & kFolder) { add_folder(p, name_of(p)); continue; }
      const uint64_t size = idx->f[found[k]].size;   // (~0: no walk has seen it yet)
      add(found[k], check_of(p), size == ~0ull ? 0 : size > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)size, name_of(p), true);
    }
    return made();
  }
}
void Browser::made() {
  sum = 2166136261u;
  const auto more = [this](uint32_t v) { sum = (sum ^ v) * 16777619u; };
  more(parent), more(up_key);
  for (int i = 0; i < n; ++i) {
    more(e[i].id), more(e[i].check), more(e[i].size);
    for (const char* s = e[i].name; *s; ++s) more((uint8_t)*s);
    more(0x100);
  }
  if (!sum) sum = 1;
  st = kSend, sent = 0;
}
void Browser::send(uint64_t now) {
  uint8_t m[kPiece];
  const bool same = has == sum && !sent;
  m[0] = 'P', m[1] = 'D', put16(m + 2, folder), put32(m + 4, sum), put16(m + 8, same ? kNo : (uint32_t)n), put16(m + 10, parent), put16(m + 12, (uint32_t)sent), put32(m + 14, up_key);
  int k = kHead, i = sent;
  for (; !same && i < n; ++i) {
    const int z = (int)strlen(e[i].name);
    if (k + kFixed + z > kPiece) break;
    put16(m + k, e[i].id), put16(m + k + 2, e[i].check), put32(m + k + 4, e[i].size), m[k + 8] = (uint8_t)z;
    memcpy(m + k + kFixed, e[i].name, (size_t)z), k += kFixed + z;
  }
  send_at = now + kPieceUs;
  if (exb_tell(m, k) != 0) return;               // no room now
  sent = i;
  if (same || sent == n) st = kIdle;
}

// ---- LOAD TO PROJ
void Browser::load_one(uint64_t now, bool playing) {
  char t[card::kPath + 64], x[96];
  txt::Out o(t, sizeof t), r(x, sizeof x);
  const Load l = load[at_load];
  const char* const here = l.folder < kNumbers ? path[l.folder] : "";
  const char* what = "";
  if (const int f = here[0] ? preset_folder(here) : -1; f >= 0) {
    const presets::CardIndex::Item* i = pre->card.item(f, l.id);
    if (i && preset(*i) && check_of(pre->card.name(*i)) == l.check) {
      const int got = reading ? pre->load_end(&r) : pre->load(f, l.id, &r);
      reading = got == 0;
      if (got < 0) load_at = now + 2000;
      if (got <= 0) return;
      what = pre->card.name(*i);
    }
  } else if (here[0] && l.id < idx->files && idx->f[l.id].flags & card::kLive && inside(here, idx->f[l.id].path) && check_of(idx->f[l.id].path) == l.check) {
    int out = -1;
    what = idx->f[l.id].path;
    r.raw(pools::result_text(lists->add_file(pools::kSamples, 0, what, &out, playing)));
  }
  reading = false;
  if (!r.n) r.raw("not on the card now");
  exb_log(o.raw("pool: LOAD TO PROJ ").raw(what).raw(": ").raw(x).b);
  at_load = (at_load + 1) % kLoads, --n_loads;
}

void Browser::step(uint64_t now, bool playing) {
  if (st == kWait && settled()) st = kMake, looked = -1;
  if (st == kMake && !settled()) st = kWait;
  if (st == kMake) make();
  if (st == kSend && now >= send_at) send(now);
  if (can_load() && now >= load_at) load_one(now, playing);
}
uint32_t Browser::due(uint64_t now) const {
  if ((st == kWait && settled()) || st == kMake) return 0;
  const auto until = [now](uint64_t t) { return now >= t ? 0u : (uint32_t)(t - now); };
  const uint32_t a = can_load() && !reading ? until(load_at) : ~0u, b = st == kSend ? until(send_at) : ~0u;
  return a < b ? a : b;
}
}  // namespace box_browser
