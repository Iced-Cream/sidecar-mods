// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/pools.cpp - see pools.h.
//
// The records (scope 0, the project). All numbers little endian.
//   0x100 + list                 the project has a list of its own: 'P' 'L' version min; none: the template
//   0x103                        the used set: 'P' 'U' version min, then a row seen playing each: u16 list << 10 | code,
//                                u16 times
//   0x104                        what is always in RAM, none when nothing is: 'P' 'A' version min, then u16 list << 10 | code each,
//                                row 0 of bank A: the whole list
//   0x110 + list * 16 + half     half a bank, half = bank * 2 + (row >= 64), none when it is empty:
//                                'P' 'R' version min, u8 rows, then a row each: u8 row, u8 type, u8 id, u8 channels,
//                                u32 frames (an instrument's: its samples), u32 rate, u8 name length, name, u8 path length, path,
//                                u64 size, u8 1 with a sha256, that (no name: the path's own; the last three from
//                                version 2 on, and only for files)
// `version` is what wrote it, `min` the oldest reader's version that may take it.
#include "pools.h"

#include "exb.h"

namespace pools {

using namespace txt;

namespace {
constexpr uint8_t kVersion = 2;
constexpr int kKeyList = 0x100, kKeyUsed = 0x103, kKeyRam = 0x104, kKeyHalf = 0x110;
constexpr int kPerList = 1 + kHalves, kLoads = kLists * kPerList + 1;
constexpr uint32_t kHeadBit = 1u << kHalves;
constexpr uint64_t kUsedDelay = 1000000, kRetry = 1000000;
constexpr int kMaxFails = 3;
constexpr int kTellRows = 4;   // a step: rows that "list" puts in the log

const char* const kTags[kLists] = {"smp", "wt", "inst"};
const char* const kInputNames[kInputs] = {"IN", "MAIN", "BD", "SD", "RS-CP", "BT", "LT", "MT-HT", "CH-OH", "CY-CB"};
const char* const kSmpBuiltins[] = {"PAD", "BELLS"};
const char* const kWtBuiltins[] = {"BASIC", "PWM", "VOCAL", "ORGAN", "FM", "SYNC"};
const char* const kNewer = "made by a newer Sidecar. Not loaded, not changed.";
const char* const kDamaged = "a record this Sidecar cannot read. Not loaded, not changed.";

int builtins(int l) { return l == kSamples ? 2 : l == kTables ? 6 : 0; }
bool takes(int l, int type, int id) {
  switch (type) {
    case kSample: return l != kInstr;
    case kInput: return l == kSamples && id >= 0 && id < kInputs;
    case kBuiltin: return id >= 0 && id < builtins(l);
    case kInstrument: return l == kInstr;
    default: return false;
  }
}
}  // namespace
const char* special_name(int l, int type, int id) {
  return type == kInput ? kInputNames[id] : l == kSamples ? kSmpBuiltins[id] : kWtBuiltins[id];
}
int specials(int l, int type) { return type == kInput ? (l == kSamples ? kInputs : 0) : builtins(l); }
int special_of(int l, int type, const char* name) {
  for (int i = 0; i < specials(l, type); ++i)
    if (same(name, special_name(l, type, i))) return i;
  return -1;
}
namespace {
const char* base(const char* path) {
  const char* s = last(path, '/');
  return s ? s + 1 : path;
}
void name_of(const char* path, char* out) {
  const char* b = base(path);
  const char* dot = last(b, '.');
  copy(out, kName, b, dot && dot != b ? (size_t)(dot - b) : strlen(b));
}
int path_check(int l, const char* p) {   // kOk, or upstream's word for it
  if (p[0] != '/') return kErrPath;
  const char* b = base(p);
  const bool fits = b[0] && b[0] != '.' &&
                    (l == kInstr ? ends_nocase(b, ".sfz") || ends_nocase(b, ".elmulti")
                                 : ends_nocase(b, ".wav") || ends_nocase(b, ".aif") || ends_nocase(b, ".aiff"));
  if (!fits) return kErrType;
  return starts(p, "/shared/") && strlen(p) < (size_t)kPath ? kOk : kErrPath;
}
// 0.5.3's folders are in the shared folder here (D10): "/Samples/kick.wav" is "/shared/Samples/kick.wav". Upstream's page
// puts "/Samples/" before what a row shows when it is replaced, so also before another folder's path
constexpr int kLine = 176;   // room for upstream's longest path, 159, and ":force": told what it is, not cut
struct OnCard {
  char full[kLine];
  const char* p;
  explicit OnCard(const char* path) : p(path) {
    if (starts(p, "/Samples//")) p += 9;
    if (p[0] != '/' || starts(p, "/shared/")) return;
    copy(full, sizeof full, "/shared");
    copy(full + 7, sizeof full - 7, p);
    p = full;
  }
};
using card::key_of;
uint32_t sum_of(const uint8_t* s) {
  const uint32_t v = (uint32_t)s[0] | (uint32_t)s[1] << 8 | (uint32_t)s[2] << 16 | (uint32_t)s[3] << 24;
  return v ? v : 1;
}
void clear(Entry& e, int c) {
  memset(&e, 0, sizeof e);
  e.type = row_of(c) ? kEmpty : kOff;
}
Entry special(int l, int type, int id) {
  Entry e;
  memset(&e, 0, sizeof e);
  e.type = (uint8_t)type, e.id = (uint8_t)id;
  copy(e.name, kName, special_name(l, type, id));
  return e;
}
Entry template_entry(int l, int c) {   // upstream's template_of
  const int b = bank_of(c), r = row_of(c) - 1;
  if (l == kSamples && b == 7 && r >= 0 && r < kInputs) return special(l, kInput, r);
  if (l == kSamples && b == 7 && r >= kInputs && r < kInputs + builtins(l)) return special(l, kBuiltin, r - kInputs);
  if (l == kTables && b == 0 && r >= 0 && r < builtins(l)) return special(l, kBuiltin, r);
  Entry e;
  clear(e, c);
  return e;
}
void w32(uint8_t* d, uint32_t v) { d[0] = (uint8_t)v, d[1] = (uint8_t)(v >> 8), d[2] = (uint8_t)(v >> 16), d[3] = (uint8_t)(v >> 24); }
uint32_t r32(const uint8_t* d) { return d[0] | (uint32_t)d[1] << 8 | (uint32_t)d[2] << 16 | (uint32_t)d[3] << 24; }
// a record's head: null good, else why not
const char* head(const uint8_t* d, int n, char what) {
  if (n < 4 || d[0] != 'P' || d[1] != what) return kDamaged;
  return d[3] > kVersion ? kNewer : nullptr;
}
void put_head(uint8_t* d, char what) { d[0] = 'P', d[1] = (uint8_t)what, d[2] = d[3] = kVersion; }
}  // namespace

const char* tag(int l) { return kTags[l]; }
int list_of(const char* t) {
  for (int l = 0; l < kLists; ++l)
    if (same(t, kTags[l])) return l;
  return -1;
}
void row_text(int c, char out[5]) {
  const int r = row_of(c);
  out[0] = (char)('A' + bank_of(c)), out[1] = (char)('0' + r / 100), out[2] = (char)('0' + r / 10 % 10);
  out[3] = (char)('0' + r % 10), out[4] = 0;
}
static int bank_at(const char* s) { return *s >= 'A' && *s <= 'H' ? *s - 'A' : *s >= 'a' && *s <= 'h' ? *s - 'a' : -1; }
bool parse_row(const char* s, int* c, const char** end) {
  const int b = bank_at(s);
  if (b < 0) return false;
  int r = 0, d = 0;
  for (++s; *s >= '0' && *s <= '9' && d < 4; ++s, ++d) r = r * 10 + (*s - '0');
  if (!d || d > 3 || r > 127) return false;
  *c = code(b, r), *end = s;
  return true;
}
const char* result_text(int r) {
  switch (r) {
    case kOk: return "SET";
    case kExisting: return "IN POOL";
    case kErrOff: return "000 IS OFF";
    case kErrBuiltin: return "BUILT-IN";
    case kErrType: return "NOT FOR THIS POOL";
    case kErrFull: return "BANK FULL";
    case kErrLocked: return "POOL LOCKED";
    case kErrPath: return "NO SUCH FILE";
    case kErrRow: return "NO SUCH ROW";
    case kErrUsed: return "IN USE: REPLACE?";
    case kErrPlaying: return "PLAYING: STOP FIRST";
    case kErrEmpty: return "EMPTY";
    case kPending: return "READING";
    case kErrBusy: return "BUSY";
    default: return "?";
  }
}
const char* state_text(const Entry& e) {
  switch (e.type) {
    case kOff: return "OFF";
    case kEmpty: return "EMPTY";
    case kInput: return "INPUT";
    case kBuiltin: return "BUILT-IN";
    default: return card::state_text(e.st);
  }
}

// ---- the records
void Pools::init() {
  memset(this, 0, sizeof *this);
  for (int i = 0; i < kLists; ++i)
    for (int c = 0; c < kCodes; ++c) clear(e[i][c], c);
}
void Pools::reload() {   // what was not written is the other project's, or older than what the records say
  ++loads, load = 0, wait = false, used_dirty = ram_dirty = false, tell_end = 0;
  for (auto& x : l) x.dirty = 0, x.soft = 0, x.fails = 0, x.undo = false, x.locked = false, x.why = "";
}
void Pools::put(int i, int c, const Entry& n) {
  Entry& x = e[i][c];
  const bool other = x.type != n.type || x.id != n.id || !same(x.path, n.path) || (x.has_sha && n.has_sha && memcmp(x.sha, n.sha, 32));
  if (!other && same(x.name, n.name) && x.has_sha == n.has_sha) return;
  ram_dirty |= load < 0 && x.ram != n.ram;
  x = n;
  key[i][c] = has_file(n) ? key_of(n.path) : 0;
  sum[i][c] = has_file(n) && n.has_sha ? sum_of(n.sha) : 0;
  changed |= 1u << i;
  if (other) moved(ctx, i, c);
}
void Pools::lock(int i, const char* why) {   // nothing of it plays
  l[i].locked = true, l[i].why = why, changed |= 1u << i;
  Entry none;
  for (int c = 0; c < kCodes; ++c) clear(none, c), put(i, c, none);
}
// The record of a half into the list: the rows it does not name are empty
bool Pools::read(int i, int half, const uint8_t* d, int n) {
  int at = 5, row = half & 1 ? 64 : 0;
  const int end = row + 64, bank = half >> 1, more = n && d[2] > 1 ? 9 : 0;
  Entry x;
  for (int k = n ? d[4] : 0; k; --k) {
    if (n - at < 14) return false;
    const uint8_t* h = d + at;
    const int r = h[0], name = h[12];
    if (r < row || r >= end || !r || !takes(i, h[1], h[2]) || name >= kName || n - at < 14 + name) return false;
    const int path = h[13 + name];
    if (path >= kPath || n - at < 14 + name + path) return false;
    memset(&x, 0, sizeof x);
    x.type = h[1], x.id = h[2], x.ch = h[3], x.frames = r32(h + 4), x.rate = r32(h + 8);
    copy(x.name, kName, (const char*)h + 13, (size_t)name);
    copy(x.path, kPath, (const char*)h + 14 + name, (size_t)path);
    const uint8_t* t = h + 14 + name + path;
    int tail = has_file(x) ? more : 0;
    if (tail) {
      if (n - at < 14 + name + path + tail) return false;
      x.size = r32(t) | (uint64_t)r32(t + 4) << 32, x.has_sha = t[8];
      if (x.has_sha) tail += 32;
      if (n - at < 14 + name + path + tail) return false;
      if (x.has_sha) memcpy(x.sha, t + 9, 32);
    }
    if (!has_file(x)) x = special(i, x.type, x.id);
    else if (path_check(i, x.path) != kOk) return false;
    else if (!name) name_of(x.path, x.name);
    Entry none;
    for (; row < r; ++row) clear(none, row), put(i, code(bank, row), none);
    put(i, code(bank, row++), x);
    at += 14 + name + path + tail;
  }
  Entry none;
  for (; row < end; ++row) clear(none, row), put(i, code(bank, row), none);
  return at == n || !n;
}
int Pools::write(int i, int half, uint8_t* d) const {   // its length, 0 empty
  int n = 5, rows = 0;
  const int first = half & 1 ? 64 : 1, end = half & 1 ? 128 : 64;
  char own[kName];
  put_head(d, 'R');
  for (int r = first; r < end; ++r) {
    const Entry& x = e[i][code(half >> 1, r)];
    if (x.type == kEmpty) continue;
    name_of(x.path, own);
    const int name = !has_file(x) || same(own, x.name) ? 0 : (int)strlen(x.name), path = (int)strlen(x.path);
    uint8_t* h = d + n;
    h[0] = (uint8_t)r, h[1] = x.type, h[2] = x.id, h[3] = x.ch, w32(h + 4, x.frames), w32(h + 8, x.rate);
    h[12] = (uint8_t)name, memcpy(h + 13, x.name, (size_t)name);
    h[13 + name] = (uint8_t)path, memcpy(h + 14 + name, x.path, (size_t)path);
    n += 14 + name + path, ++rows;
    if (!has_file(x)) continue;
    w32(d + n, (uint32_t)x.size), w32(d + n + 4, (uint32_t)(x.size >> 32)), d[n + 8] = x.has_sha, n += 9;
    if (x.has_sha) memcpy(d + n, x.sha, 32), n += 32;
  }
  d[4] = (uint8_t)rows;
  return rows ? n : 0;
}
static_assert(5 + 64 * (14 + kName - 1 + kPath - 1 + 41) <= kRecord, "a full half fits its record");
static_assert(4 + 4 * kLists * (kCodes - kBanks) <= kRecord, "the used set fits its record");

void Pools::mark(int i, int c) {
  auto& x = l[i];
  if (!x.own) {   // the template becomes the project's own list
    x.own = true, x.dirty = kHeadBit;
    for (int k = 0; k < kCodes; ++k)
      if (row_of(k) && e[i][k].type != kEmpty) x.dirty |= 1u << (bank_of(k) * 2 + (row_of(k) >= 64));
  }
  x.dirty |= 1u << (bank_of(c) * 2 + (row_of(c) >= 64));
  x.fails = 0;
}
bool Pools::load_one() {   // false: the records are not in yet, EXB_EV_PROJECT will say
  const int i = load / kPerList, k = load % kPerList - 1;
  const bool set = load == kLoads - 1;
  const int n = exb_rec_get(0, set ? kKeyUsed : k < 0 ? kKeyList + i : kKeyHalf + i * kHalves + k, buf, kRecord);
  if (n == -2) return wait = true, false;
  if (set) {
    memset(used, 0, sizeof used);
    changed |= (1u << kLists) - 1;
    if (n > 4 && !head(buf, n, 'U'))   // (losing it costs little: it fills again as rows play)
      for (int at = 4; at + 4 <= n; at += 4) {
        const int w = buf[at] | buf[at + 1] << 8, li = w >> 10;
        if (li < kLists) used[li][w & 1023] = (uint16_t)(buf[at + 2] | buf[at + 3] << 8);
      }
    load_ram();
    if (take_old(ctx, nullptr)) return load = kLoads, true;
    load = -1, at_row = 0;
    return true;
  }
  if (k < 0) {
    l[i].own = n > 0;
    const char* why = n > 0 ? head(buf, n, 'L') : nullptr;
    if (why) lock(i, why);
    if (n <= 0)
      for (int c = 0; c < kCodes; ++c) put(i, c, template_entry(i, c));
    load += n > 0 && !why ? 1 : kPerList;
    return true;
  }
  const char* why = n <= 0 ? nullptr : n < 5 ? kDamaged : head(buf, n, 'R');
  if (!why && !read(i, k, buf, n > 0 ? n : 0)) why = kDamaged;
  if (why) lock(i, why), load += kPerList - 1 - k;
  else ++load;
  return true;
}
void Pools::load_ram() {
  for (int i = 0; i < kLists; ++i) {
    l[i].ram_all = false;
    for (Entry& x : e[i]) x.ram = false;
  }
  const int n = exb_rec_get(0, kKeyRam, buf, kRecord);
  if (n <= 4 || head(buf, n, 'A')) return;   // (as the used set: losing it costs little)
  for (int at = 4; at + 2 <= n; at += 2) {
    const int w = buf[at] | buf[at + 1] << 8, i = w >> 10, c = w & 1023;
    if (i >= kLists) continue;
    if (c) e[i][c].ram = true;
    else l[i].ram_all = true;
  }
}
void Pools::save_ram(uint64_t now) {
  int n = 4;
  put_head(buf, 'A');
  for (int i = 0; i < kLists; ++i)
    for (int c = 0; c < kCodes; ++c)
      if (c ? e[i][c].ram : l[i].ram_all) buf[n++] = (uint8_t)c, buf[n++] = (uint8_t)(i << 2 | c >> 8);
  if (exb_rec_put(0, kKeyRam, buf, n > 4 ? n : 0) == 0) ram_dirty = false;
  else used_at = now;
}
void Pools::set_ram(int i, int c, bool on) {
  bool& x = c < 0 ? l[i].ram_all : e[i][c].ram;
  if (x == on) return;
  x = on, ram_dirty = true, used_at = exb_now(), changed |= 1u << i;
}
void Pools::old_wait() { load = kLoads; }
void Pools::old_done() { load = -1, at_row = 0, changed |= (1u << kLists) - 1; }
bool Pools::old_row(int i, int c, const Entry& n) {
  Entry x = n;
  if (has_file(x)) {
    if (path_check(i, x.path) != kOk) return false;
    if (!x.name[0]) name_of(x.path, x.name);
  } else if (x.type != kEmpty) x = special(i, x.type, x.id);
  return put(i, c, x), true;
}
void Pools::old_taken(int i) {
  l[i].own = true, l[i].dirty = kHeadBit | (kHeadBit - 1), l[i].fails = 0;
  at_row = 0;
}
bool Pools::save_one(uint64_t now) {   // true: wrote one, or was refused
  for (int i = 0; i < kLists; ++i) {
    auto& x = l[i];
    if (!x.dirty || x.fails >= kMaxFails) continue;
    int k = 0;
    while (!(x.dirty >> k & 1)) ++k;   // the halves first, then that there is a list
    int n = 4;
    if (k < kHalves) n = write(i, k, buf);
    else put_head(buf, 'L');
    if (exb_rec_put(0, k < kHalves ? kKeyHalf + i * kHalves + k : kKeyList + i, buf, n) == 0) {
      x.dirty &= ~(1u << k), x.fails = 0;
    } else {
      retry_at = now + kRetry;
      if (++x.fails >= kMaxFails) exb_log("LIBRARY: a pool list has no room on the card: its last edits are not kept");
    }
    return true;
  }
  return false;
}
void Pools::save_used(uint64_t now) {
  int n = 4;
  put_head(buf, 'U');
  for (int i = 0; i < kLists; ++i)
    for (int c = 0; c < kCodes; ++c)
      if (used[i][c]) {
        const int w = i << 10 | c;
        buf[n] = (uint8_t)w, buf[n + 1] = (uint8_t)(w >> 8), buf[n + 2] = (uint8_t)used[i][c];
        buf[n + 3] = (uint8_t)(used[i][c] >> 8), n += 4;
      }
  if (exb_rec_put(0, kKeyUsed, buf, n) == 0) used_dirty = false;
  else used_at = now;
}
void Pools::step(uint64_t now, bool playing) {
  if (load >= 0) {
    if (!wait && load < kLoads) load_one();
    return;
  }
  if (tell_at < tell_end) tell_rows();
  if (!playing)
    for (auto& x : l) x.dirty |= x.soft, x.soft = 0;
  if (now >= retry_at && save_one(now)) return;
  if (at_row >= 0 || gen != idx->gen) return resolve_some();
  if ((used_dirty || ram_dirty) && !playing && now - used_at >= kUsedDelay) used_dirty ? save_used(now) : save_ram(now);
}
uint32_t Pools::due(uint64_t now, bool playing) const {
  if (load >= 0) return wait || load >= kLoads ? ~0u : 0;
  if (at_row >= 0 || gen != idx->gen || tell_at < tell_end) return 0;
  uint64_t at = ~0ull;
  for (const auto& x : l)
    if (x.dirty && x.fails < kMaxFails) at = retry_at;
  if ((used_dirty || ram_dirty) && !playing && used_at + kUsedDelay < at) at = used_at + kUsedDelay;
  return at == ~0ull ? ~0u : at <= now ? 0 : (uint32_t)(at - now);
}

// ---- what is in them
int Pools::count(int i) const {
  int n = 0;
  for (int c = 0; c < kCodes; ++c) n += e[i][c].type > kOff;
  return n;
}
int Pools::first_free(int i, int bank) const {
  for (int r = 1; r < kRows; ++r)
    if (e[i][code(bank, r)].type == kEmpty) return code(bank, r);
  return -1;
}
int Pools::find(int i, const char* path) const {
  const uint32_t k = key_of(path);
  for (int c = 0; c < kCodes; ++c)
    if (key[i][c] == k && same_nocase(e[i][c].path, path)) return c;
  return -1;
}
void Pools::seen(int i, int c, uint64_t now) {
  if (load >= 0 || e[i][c].type <= kOff) return;
  uint16_t& k = used[i][c];
  if (!k) used_dirty = true, used_at = now, changed |= 1u << i;   // (a count alone is written with the next new row)
  if (k < 0xFFFF) ++k;
}
void Pools::info(int i, int c, uint32_t frames, uint32_t rate, int ch) {
  Entry& x = e[i][c];
  if (has_file(x)) x.frames = frames, x.rate = rate, x.ch = (uint8_t)ch;   // (kept with the half's next edit)
}

// ---- what the card's index says of them (upstream's resolve_ref)
int Pools::same_content(int i, const char* path) const {   // the row with the file's content, under whatever name
  const int c = find(i, path), h = idx->find(path);
  if (c >= 0 || h < 0 || !idx->hashed(h)) return c;
  const uint8_t* sha = idx->f[h].sha;
  const uint32_t k = sum_of(sha);
  for (int r = 0; r < kCodes; ++r)
    if (sum[i][r] == k && !memcmp(e[i][r].sha, sha, 32)) return r;
  return -1;
}
bool Pools::resolve(int i, int c) {   // true: a file there is
  Entry& x = e[i][c];
  if (!has_file(x)) return false;
  int h = idx->find(x.path);
  const uint32_t bit = 1u << (bank_of(c) * 2 + (row_of(c) >= 64));
  if (h >= 0 && !x.has_sha) {
    const card::File& f = idx->f[h];
    if (idx->hashed(h)) memcpy(x.sha, f.sha, 32), x.has_sha = true, sum[i][c] = sum_of(f.sha), l[i].soft |= bit;
  }
  if (h >= 0) idx->hash_soon(h);
  const uint8_t was = x.st;
  x.st = idx->resolve(x.has_sha ? x.sha : nullptr, x.size, x.path, &h);
  if (x.st == card::kMoved) copy(x.path, kPath, idx->f[h].path), key[i][c] = key_of(x.path), l[i].soft |= bit;
  const uint64_t size = h < 0 || x.st == card::kChanged ? ~0ull : idx->f[h].size;
  if (size != ~0ull && size != x.size) x.size = size, l[i].soft |= bit, changed |= 1u << i;
  if (x.st == was) return true;
  changed |= 1u << i;
  if (x.st == card::kMoved || was == card::kMissing) refound(ctx, i, c);
  return true;
}
void Pools::resolve_some() {
  if (at_row < 0) at_row = 0;
  if (!at_row) gen = idx->gen;   // (what changes from here on is another round)
  for (int files = 0, k = 0; files < 8 && k < 256; ++k) {
    files += resolve(at_row / kCodes, at_row % kCodes);
    if (++at_row == kLists * kCodes) return (void)(at_row = -1);
  }
}

// ---- edits, upstream's checks in its order
int Pools::check(int i, int c) const {
  if (c < 0 || c >= kCodes) return kErrRow;
  if (!row_of(c)) return kErrOff;
  return l[i].locked || load >= 0 ? kErrLocked : kOk;
}
int Pools::guard(int i, int c, int confirm, bool playing) const {
  if (e[i][c].type == kEmpty || !in_use(i, c)) return kOk;
  if (playing && confirm < kForced) return kErrPlaying;
  return confirm < kConfirmed ? kErrUsed : kOk;
}
void Pools::keep_undo(int i, int c) { l[i].undo = true, l[i].undo_code = (int16_t)c, l[i].undo_e = e[i][c]; }
int Pools::set_file(int i, int c, const char* path, int* out, int confirm, bool playing) {
  int r = check(i, c);
  if (r != kOk) return r;
  const int p = path_check(i, path);
  if (p == kErrType || path[0] != '/') return p;
  if (e[i][c].type == kInput || e[i][c].type == kBuiltin) return kErrBuiltin;
  if (p != kOk) return p;
  if (i != kInstr) return place(i, c, path, 0, out, confirm, playing);
  r = guard(i, c, confirm, playing);
  return r != kOk ? r : read_sfz(ctx, c, 0, path, confirm, false) ? kPending : kErrBusy;
}
int Pools::place(int i, int c, const char* path, int samples, int* out, int confirm, bool playing) {
  if (idx->sure() && idx->find(path) < 0) return kErrPath;
  const int there = same_content(i, path);
  if (there >= 0) return *out = there, kExisting;
  if (e[i][c].type == kInput || e[i][c].type == kBuiltin) return kErrBuiltin;
  const int r = guard(i, c, confirm, playing);
  if (r != kOk) return r;
  if (e[i][c].type != kEmpty) keep_undo(i, c);
  Entry n;
  memset(&n, 0, sizeof n);
  n.type = i == kInstr ? kInstrument : kSample;
  n.frames = (uint32_t)samples;
  copy(n.path, kPath, path);
  name_of(path, n.name);
  put(i, c, n);
  resolve(i, c);
  mark(i, c);
  return *out = c, kOk;
}
int Pools::add_file(int i, int bank, const char* path, int* out, bool playing) {
  if (l[i].locked || load >= 0) return kErrLocked;
  const int p = path_check(i, path);
  if (p != kOk) return p;
  if (i == kInstr) return read_sfz(ctx, -1, bank, path, kAsk, false) ? kPending : kErrBusy;
  if (idx->sure() && idx->find(path) < 0) return kErrPath;
  const int there = same_content(i, path);
  if (there >= 0) return *out = there, kExisting;
  const int c = first_free(i, bank);
  return c < 0 ? (int)kErrFull : set_file(i, c, path, out, kAsk, playing);
}
int Pools::add_take(int i, const char* path, int* out, bool playing) {   // the bank shown, or the next with room
  int r = kErrFull;
  if (i == kInstr) {
    if (l[i].locked || load >= 0) return kErrLocked;
    r = path_check(i, path);
    return r != kOk ? r : read_sfz(ctx, -1, l[i].shown, path, kAsk, true) ? kPending : kErrBusy;
  }
  for (int k = 0; k < kBanks && r == kErrFull; ++k) r = add_file(i, (l[i].shown + k) % kBanks, path, out, playing);
  return r;
}
void Pools::read_done(int c, int bank, const char* path, int confirm, bool take, bool playing, bool good, int regions,
                      int samples, const char* why) {   // upstream's sfz_done
  char t[160];
  Out o(t, sizeof t);
  o.raw("pools: ").raw(path + 7).raw(": ");   // (past "/shared", as upstream names it)
  if (!good) return exb_log(o.raw("not an instrument this reads (").raw(why).ch(')').b);
  int r = kOk, out = -1;
  if (l[kInstr].locked || load >= 0) r = kErrLocked;
  else if (c < 0) {
    if (same_content(kInstr, path) >= 0) r = kExisting;
    for (int k = 0; r == kOk && c < 0 && k < (take ? kBanks : 1); ++k) c = first_free(kInstr, (bank + k) % kBanks);
    if (r == kOk && c < 0) r = kErrFull;
  }
  if (r == kOk) r = place(kInstr, c, path, samples, &out, confirm, playing);
  o.num((uint32_t)regions).raw(" regions, ").num((uint32_t)samples).raw(" samples (").raw(result_text(r)).ch(')');
  exb_log(t);
}
void Pools::members(int i, int c, int n) {
  Entry& x = e[i][c];
  if (x.type != kInstrument || x.frames == (uint32_t)n) return;
  x.frames = (uint32_t)n, changed |= 1u << i;
  l[i].soft |= 1u << (bank_of(c) * 2 + (row_of(c) >= 64));
}
int Pools::set_special(int i, int c, int type, int id, int confirm, bool playing) {
  int r = check(i, c);
  if (r != kOk) return r;
  if (!takes(i, type, id)) return kErrType;
  if (e[i][c].type == kInput || e[i][c].type == kBuiltin) return kErrBuiltin;
  r = guard(i, c, confirm, playing);
  if (r != kOk) return r;
  if (e[i][c].type != kEmpty) keep_undo(i, c);
  put(i, c, special(i, type, id));
  mark(i, c);
  return kOk;
}
int Pools::unload(int i, int c, int confirm, bool playing) {
  int r = check(i, c);
  if (r != kOk) return r;
  if (e[i][c].type == kEmpty) return kErrEmpty;
  r = guard(i, c, confirm, playing);
  if (r != kOk) return r;
  keep_undo(i, c);
  Entry none;
  clear(none, c);
  put(i, c, none);
  mark(i, c);
  return kOk;
}
int Pools::accept(int i, int c) {
  Entry& x = e[i][c];
  const int h = has_file(x) && x.st == card::kChanged && check(i, c) == kOk ? idx->find(x.path) : -1;
  if (h < 0 || !idx->hashed(h)) return x.st;
  Entry n = x;
  memcpy(n.sha, idx->f[h].sha, 32), n.size = 0, n.frames = n.rate = 0, n.ch = 0;
  put(i, c, n);
  resolve(i, c);
  mark(i, c);
  return x.st;
}
bool Pools::undo(int i) {
  auto& x = l[i];
  if (!x.undo || x.locked || load >= 0) return false;
  if (has_file(x.undo_e)) {   // not when the file went into another row since
    const int there = same_content(i, x.undo_e.path);
    if (there >= 0 && there != x.undo_code) return false;
  }
  x.undo = false;
  put(i, x.undo_code, x.undo_e);
  resolve(i, x.undo_code);
  mark(i, x.undo_code);
  return true;
}

// ---- the console's words (upstream pools::command) and the web's bank (status_json, bank_json)
bool Pools::command(const char* p, bool playing, Out* o) {
  if (!starts(p, "pool") || (p[4] && p[4] != '=')) return false;
  const char* a = p[4] ? p + 5 : "";
  o->raw("pool: ");
  if (starts(a, "import:")) {
    const bool on = load < 0 && !playing && take_old(ctx, a + 7);
    return o->raw("import ").raw(a + 7).raw(on ? ": READING" : playing ? ": PLAYING: STOP FIRST" : ": nothing to take: no such key, or no list is the template"), true;
  }
  if (!*a || same(a, "status")) {
    o->raw(ready() ? "samples " : "(loading) samples ").num((uint32_t)count(kSamples)).raw(", wavetables ");
    o->num((uint32_t)count(kTables)).raw(", instruments ").num((uint32_t)count(kInstr));
    for (int i = 0; i < kLists; ++i)
      if (l[i].locked) o->raw("; LOCKED: ").raw(kTags[i]).raw(": ").raw(l[i].why);
    return true;
  }
  int i = -1;
  const char* r = find_after(a, &i);
  if (!r) return o->raw("pool=smp|wt|inst:set|replace|add|take|clear|unload|fill|accept|input|builtin|assign|ram|list|unused|shown|undo"), true;
  const char* k = kTags[i];
  auto res = [&](int c, int rr, const char* what) {
    char row[5] = "-";
    if (c >= 0) row_text(c, row);
    o->raw(k).ch(' ').raw(row).ch(' ').raw(what).raw(": ").raw(result_text(rr));
    return true;
  };
  int c = -1, out = -1;
  const char* q = txt::find(r, ':');
  q = q ? q + 1 : "";
  const char* end;
  if (starts(r, "set:") || starts(r, "replace:")) {
    if (!parse_row(q, &c, &end) || *end != ':') return o->raw("a row A000..H127"), true;
    char path[kLine];
    copy(path, sizeof path, end + 1);
    int conf = kAsk;
    if (ends_nocase(path, ":yes")) path[strlen(path) - 4] = 0, conf = kConfirmed;
    else if (ends_nocase(path, ":force")) path[strlen(path) - 6] = 0, conf = kForced;
    const int rr = set_file(i, c, OnCard(path).p, &out, conf, playing);
    return res(rr == kExisting ? out : c, rr, path);
  }
  if (starts(r, "add:")) {
    const int b = bank_at(q);
    if (b < 0 || q[1] != ':') return o->raw("a bank A..H"), true;
    const int rr = add_file(i, b, OnCard(q + 2).p, &out, playing);
    return res(out, rr, q + 2);
  }
  if (starts(r, "take:")) {
    const int rr = add_take(i, OnCard(q).p, &out, playing);
    return res(out, rr, q);
  }
  if (starts(r, "clear:") || starts(r, "unload:")) {
    int done = 0, refused = 0, why = kOk;
    while (parse_row(q, &c, &end)) {
      const bool force = starts(end, ":force"), yes = starts(end, ":yes");   // (":force": upstream has none here)
      const int rr = unload(i, c, force ? kForced : yes ? kConfirmed : kAsk, playing);
      if (rr == kOk) ++done;
      else ++refused, why = rr;
      q = end + (force ? 6 : yes ? 4 : 0);
      if (*q++ != ',') break;
    }
    o->raw(k).raw(": ").num((uint32_t)done).raw(" unloaded");
    if (refused) o->raw(", refused: ").raw(result_text(why));
    return true;
  }
  if (starts(r, "input:") || starts(r, "builtin:")) {
    if (!parse_row(q, &c, &end) || *end != ':') return o->raw("a row A000..H127"), true;
    const int type = r[0] == 'i' ? kInput : kBuiltin, id = special_of(i, type, end + 1);
    return res(c, id < 0 ? (int)kErrType : set_special(i, c, type, id, kAsk, playing), end + 1);
  }
  if (starts(r, "accept:")) {
    if (!parse_row(q, &c, &end)) return o->raw("accept:ROW"), true;
    const char* st = card::state_text(accept(i, c));
    return res(c, kOk, st);
  }
  if (same(r, "unused")) {
    uint32_t n = 0;
    for (c = 0; c < kCodes; ++c) n += has_file(e[i][c]) && !in_use(i, c);
    o->raw(k).raw(": ").num(n).raw(" unused (").raw(kUnusedWarning).raw("):");
    for (c = 0; c < kCodes && o->n < o->cap - 8; ++c)
      if (has_file(e[i][c]) && !in_use(i, c)) {
        char row[5];
        row_text(c, row);
        o->ch(' ').raw(row);
      }
    return true;
  }
  if (starts(r, "shown:")) {
    if (bank_at(q) >= 0) l[i].shown = (uint8_t)bank_at(q);
    o->raw(k).raw(": bank ").ch((char)('A' + l[i].shown)).raw(" shown");
    return true;
  }
  if (same(r, "undo")) return o->raw(k).raw(undo(i) ? ": undone" : ": nothing to undo"), true;
  if (starts(r, "fill:")) {
    const int b = bank_at(r + 5);
    if (b < 0 || r[6] != ':') return o->raw("a bank A..H"), true;
    const bool on = fill(ctx, i, b, OnCard(r + 7).p);
    return o->raw(k).raw(" bank ").ch((char)('A' + b)).raw(on ? ": filling from " : ": cannot fill from ").raw(r + 7), true;
  }
  if (starts(r, "ram:")) {
    const bool all = starts(q, "all");
    if (all) end = q + 3;
    const bool row = all || parse_row(q, &c, &end), on = row && (same(end, ":on") || same(end, ":1"));
    if (!on && !(row && (same(end, ":off") || same(end, ":0")))) return o->raw("ram:ROW|all:on|off"), true;
    const char* what = on ? "always in RAM" : "streamed as the budget allows";
    const int rr = all ? l[i].locked || load >= 0 ? (int)kErrLocked : (int)kOk : check(i, c);
    if (rr != kOk) return all ? (o->raw(k).raw(": ").raw(result_text(rr)), true) : res(c, rr, what);
    set_ram(i, all ? -1 : c, on);
    return all ? (o->raw(k).raw(": every row ").raw(what), true) : res(c, kOk, what);
  }
  if (same(r, "list") || starts(r, "list:")) {   // (the rows follow the answer, some a step; upstream's come before it)
    const int b = bank_at(q);
    if (*q && (b < 0 || q[1])) return o->raw("list:BANK, A..H"), true;
    tell_list = i, tell_at = *q ? code(b, 0) : 0, tell_end = *q ? tell_at + kRows : kCodes;
    uint32_t n = 0;
    for (c = tell_at; c < tell_end; ++c) n += row_of(c) && e[i][c].type != kEmpty;
    return o->raw(k).raw(": ").num(n).raw(" rows (the list in the log)"), true;
  }
  o->raw(k).raw(": set|replace|add|take|clear|unload|fill|accept|input|builtin|assign|ram|list|unused|shown|undo");
  return true;
}
void Pools::tell_rows() {
  for (int n = 0, k = 0; tell_at < tell_end && n < kTellRows && k < kRows; ++tell_at, ++k) {
    const Entry& x = e[tell_list][tell_at];
    if (x.type == kEmpty || !row_of(tell_at)) continue;
    char row[5], t[40 + kName + kPath];
    row_text(tell_at, row);
    Out o(t, sizeof t);
    o.raw("pool: ").raw(kTags[tell_list]).ch(' ').raw(row).ch(' ').raw(state_text(x)).ch(' ').raw(x.name);
    if (has_file(x)) o.ch(' ').raw(x.path + 7);   // (past "/shared", as upstream names it)
    exb_log(t), ++n;
  }
}
const char* Pools::find_after(const char* a, int* list) {   // past "smp:", null when it is none of them
  for (int i = 0; i < kLists; ++i)
    if (starts(a, kTags[i]) && a[strlen(kTags[i])] == ':') return *list = i, a + strlen(kTags[i]) + 1;
  return nullptr;
}
void Pools::status_json(Out* o) const {
  o->raw("{\"ready\":").raw(ready() ? "true" : "false");
  for (int i = 0; i < kLists; ++i) {
    o->raw(",\"").raw(kTags[i]).raw("\":{\"n\":").num((uint32_t)count(i)).raw(",\"locked\":").raw(l[i].locked ? "true" : "false");
    o->raw(",\"ro\":false,\"why\":").json(l[i].locked ? l[i].why : "").ch('}');
  }
  o->ch('}');
}
void Pools::bank_head(int i, int bank, Out* o) const {
  o->raw("{\"list\":\"").raw(kTags[i]).raw("\",\"bank\":").num((uint32_t)bank).raw(",\"locked\":").raw(l[i].locked ? "true" : "false");
  o->raw(",\"ro\":false,\"count\":").num((uint32_t)count(i)).raw(",\"rows\":[");
}
void Pools::bank_rows(int i, int bank, int from, int end, const char* (*path)(const char*), bool* first, Out* o) const {
  static const char* const kTypes[] = {"", "", "sample", "input", "builtin", "instrument"};
  for (int r = from < 1 ? 1 : from; r < end; ++r) {
    const int c = code(bank, r);
    const Entry& x = e[i][c];
    if (x.type == kEmpty) continue;
    if (!*first) o->ch(',');
    *first = false;
    o->ch('[').num((uint32_t)r).raw(",\"").raw(kTypes[x.type]).raw("\",").json(x.name).raw(",\"").raw(state_text(x)).raw("\",");
    o->json(path(x.path)).ch(',').num(used[i][c]).ch(',').num((uint32_t)users(ctx, i, c)).ch(',').num64(x.size).ch(',').num(x.type == kInstrument ? x.frames : 0).ch(',').num(x.ch).raw(always_ram(i, c) ? ",1]" : ",0]");
  }
}
void Pools::unused_json(int i, int from, int end, bool* first, Out* o) const {
  for (int c = from; c < end; ++c)
    if (has_file(e[i][c]) && !in_use(i, c)) {
      if (!*first) o->ch(',');
      *first = false, o->num((uint32_t)c);
    }
}

}  // namespace pools
