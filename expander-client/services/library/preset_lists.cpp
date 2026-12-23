// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/preset_lists.cpp - see preset_lists.h. A record: 'P', 'J' or 'F', its version, the oldest version that may
// read it, the list's rows, the record's first row, how many are in it, then a row each: 0 for an empty one, else 1 (3: with its
// bytes), its name's length and name, JUNO's 18 bytes, or FM's MD5, voice and (3) 128 bytes.
#include "preset_lists.h"

#include <string.h>

#include "juno_patches.h"
#include "../../upstream/core/presets/md5.h"
#include "plaits/resources.h"

namespace presets {
namespace {
constexpr uint8_t kVersion = 1;
constexpr int kKey[Lists::kLoads] = {0x140, 0x150, 0x151};
constexpr int kHalf = 64, kRecHead = 7;
constexpr uint64_t kRetry = 1000000;
constexpr int kMaxFails = 3;
const char* const kNewer = "made by a newer Sidecar";
const char* const kDamaged = "it cannot be read";
const char* const kNames[kKinds] = {"JUNO", "FM"};
static_assert(kRecHead + kRows * (2 + kName + kJunoBytes) <= 16383, "JUNO's rows fit a record");
static_assert(kRecHead + kHalf * (2 + kFmName + 17 + kFmBytes) <= 16383, "and so does a half of FM's");

int kind_of(int i) { return i ? kFm : kJuno; }
int first_of(int i) { return i == 2 ? kHalf : 0; }
int end_of(int i) { return i == 1 ? kHalf : kRows; }
void copy_name(char* d, const char* s, int cap) {   // printable (upstream's copy_name)
  int k = 0;
  for (; s && s[k] && k < cap - 1; ++k) d[k] = s[k] >= 0x20 && s[k] <= 0x7E ? s[k] : '_';
  d[k] = 0;
}
}  // namespace

void voice_name(const uint8_t* v, char out[kFmName]) {
  int n = 0;
  for (int i = 0; i < 10; ++i) {
    const char c = v[i] & 0x7F;
    out[n++] = c >= 0x20 && c <= 0x7E ? c : '_';
  }
  while (n && out[n - 1] == ' ') --n;
  out[n] = 0;
}
const uint8_t* rom_voice(int e) {
  static const uint8_t* const banks[kRomBanks] = {plaits::syx_bank_0, plaits::syx_bank_1, plaits::syx_bank_2};
  return banks[e / kBank] + kFmBytes * (e % kBank);
}
void md5_of(const uint8_t* d, int n, uint8_t out[16]) {
  md5::Md5 m;
  m.update(d, (size_t)n);
  m.final(out);
}

void Lists::init() {
  memset(static_cast<void*>(this), 0, sizeof *this);
  for (int k = 0; k < kRomBanks; ++k) md5_of(rom_voice(k * kBank), kBankBytes, rom_md5[k]);
  reload();
}
void Lists::reload() { load = 0, wait = false; }
void Lists::lock(int k, const char* why) {
  List& x = l[k];
  x.locked = why, x.own = true, x.n = 0, x.dirty = 0;
  char t[159];
  txt::Out o(t, sizeof t);
  exb_log(o.raw("presets: the project's ").raw(kNames[k]).raw(" list is not used and not changed: ").raw(why).b);
}
void Lists::imported() {
  load = -1;
  for (int k = 0; k < kKinds; ++k) {
    const uint8_t d = l[k].dirty;                 // (only what was taken over is written, and the project's own then)
    const bool own = l[k].own;
    trim(k), touch(k), l[k].dirty = d, l[k].own = own;
  }
}
void Lists::touch(int k) {
  List& x = l[k];
  const uint32_t r = (uint32_t)exb_now() | 1;     // (a service made again does not begin with the one before's)
  x.rev = r == x.rev ? r + 2 : r;
  x.dirty = k == kJuno ? 1 : 6, x.fails = 0, x.own = true;
  changed |= 1u << k;
}
void Lists::trim(int k) {
  while (l[k].n && !l[k].row[l[k].n - 1].used) --l[k].n;
}

// ---- the records
void Lists::read(int i, const uint8_t* d, int n) {
  const int k = kind_of(i), bytes = bytes_of(k), cap = k == kJuno ? kName : kFmName;
  List& x = l[k];
  if (n < kRecHead || d[0] != 'P' || d[1] != "JF"[k]) return lock(k, kDamaged);
  if (d[3] > kVersion) return lock(k, kNewer);
  if (d[4] > kRows || d[5] != first_of(i) || d[5] + d[6] > end_of(i) || (i == 2 && d[4] != x.n)) return lock(k, kDamaged);
  x.own = true, x.n = d[4];
  int at = kRecHead;
  for (int s = d[5]; s < d[5] + d[6]; ++s) {
    Row& r = x.row[s];
    memset(&r, 0, sizeof r);
    if (at >= n) return lock(k, kDamaged);
    const uint8_t f = d[at++];
    if (!f) continue;
    const int len = at < n ? d[at++] : 0, more = k == kJuno ? bytes : 17 + (f & 2 ? bytes : 0);
    if (len >= cap || at + len + more > n) return lock(k, kDamaged);
    r.used = true, r.have = k == kJuno || f & 2;
    memcpy(r.name, d + at, (size_t)len), at += len;
    if (k == kFm) memcpy(r.md5, d + at, 16), r.voice = d[at + 16] & 31, at += 17;
    if (r.have) memcpy(r.b, d + at, (size_t)bytes), at += bytes;
  }
}
int Lists::write(int i) {
  const int k = kind_of(i), bytes = bytes_of(k), first = first_of(i), end = l[k].n < end_of(i) ? l[k].n : end_of(i);
  uint8_t* d = buf;
  d[0] = 'P', d[1] = (uint8_t)"JF"[k], d[2] = d[3] = kVersion, d[4] = (uint8_t)l[k].n, d[5] = (uint8_t)first;
  d[6] = (uint8_t)(end > first ? end - first : 0);
  int at = kRecHead;
  for (int s = first; s < end; ++s) {
    const Row& r = l[k].row[s];
    d[at++] = !r.used ? 0 : r.have ? 3 : 1;
    if (!r.used) continue;
    const int len = (int)strlen(r.name);
    d[at++] = (uint8_t)len, memcpy(d + at, r.name, (size_t)len), at += len;
    if (k == kFm) memcpy(d + at, r.md5, 16), d[at + 16] = r.voice, at += 17;
    if (r.have) memcpy(d + at, r.b, (size_t)bytes), at += bytes;
  }
  return at;
}
void Lists::step(uint64_t now) {
  if (load >= 0) {
    if (wait || load == kLoads) return;
    const int k = kind_of(load);
    if (load != 2) l[k].locked = nullptr, l[k].own = false, l[k].n = 0, l[k].dirty = l[k].fails = 0;
    const int n = exb_rec_get(0, kKey[load], buf, sizeof buf);
    if (n == -2) return (void)(wait = true);
    if (n > (int)sizeof buf) lock(k, kDamaged);
    else if (n > 0 && !l[k].locked && (load != 2 || l[k].own)) read(load, buf, n);
    else if (load == 2 && l[k].n > kHalf) lock(k, kDamaged);
    ++load;
    return;
  }
  if (now < retry_at) return;
  for (int i = kLoads - 1; i >= 0; --i) {         // (FM's second half first: the first says how many rows there are)
    List& x = l[kind_of(i)];
    if (!(x.dirty >> i & 1) || x.fails >= kMaxFails) continue;
    if (exb_rec_put(0, kKey[i], buf, write(i)) == 0) {
      x.dirty &= (uint8_t)~(1u << i), x.fails = 0;
    } else {
      retry_at = now + kRetry;
      if (++x.fails >= kMaxFails) exb_log("presets: a list has no room on the card: its last edits are not kept");
    }
    return;
  }
}
uint32_t Lists::due(uint64_t now) const {
  if (load >= 0) return wait || load == kLoads ? ~0u : 0;
  for (const List& x : l)
    if (x.dirty && x.fails < kMaxFails) return retry_at > now ? (uint32_t)(retry_at - now) : 0;
  return ~0u;
}

// ---- the edits
int Lists::used(int k) const {
  int n = 0;
  for (int s = 0; s < l[k].n; ++s) n += l[k].row[s].used;
  return n;
}
static int first_free(const Lists::List& x) {
  int s = 0;
  while (s < x.n && x.row[s].used) ++s;
  return s;
}
void Lists::set_juno(int s, const uint8_t* b, const char* name) {
  if (s < 0 || s >= kRows) return;
  List& x = l[kJuno];
  for (; x.n <= s; ++x.n) x.row[x.n].used = false;
  Row& r = x.row[s];
  memset(&r, 0, sizeof r);
  r.used = r.have = true, memcpy(r.b, b, kJunoBytes), copy_name(r.name, name, kName);
  touch(kJuno);
}
int Lists::put_juno(const uint8_t* b, const char* name, bool* was) {
  const List& x = l[kJuno];
  for (int s = 0; s < x.n; ++s)
    if (x.row[s].used && !memcmp(x.row[s].b, b, kJunoBytes)) return *was = true, s;
  const int s = first_free(x);
  if (s >= kRows) return -1;
  return set_juno(s, b, name), s;
}
int Lists::put_fm(const uint8_t* md5, int voice, const char* name, const uint8_t* b, int at, bool* was) {
  List& x = l[kFm];
  for (int s = 0; s < x.n; ++s) {
    Row& r = x.row[s];
    if (!r.used || r.voice != voice || memcmp(r.md5, md5, 16)) continue;
    if (!r.have) memcpy(r.b, b, kFmBytes), r.have = true, touch(kFm);
    return *was = true, s;
  }
  const int s = at < 0 ? first_free(x) : at;
  if (s >= kRows) return -1;
  for (; x.n <= s; ++x.n) x.row[x.n].used = false;
  Row& r = x.row[s];
  memset(&r, 0, sizeof r);
  r.used = r.have = true, r.voice = (uint8_t)voice;
  memcpy(r.md5, md5, 16), memcpy(r.b, b, kFmBytes), txt::copy(r.name, kFmName, name);
  return touch(kFm), s;
}
int Lists::put_rom(int e, int at, bool* was) {
  char name[kFmName];
  voice_name(rom_voice(e) + 118, name);
  return put_fm(rom_md5[e / kBank], e % kBank, name, rom_voice(e), at, was);
}
bool Lists::clear(int k, int s) {
  if (s < 0 || s >= l[k].n) return false;
  l[k].row[s].used = l[k].row[s].have = false;
  return trim(k), touch(k), true;
}
bool Lists::rename(int k, int s, const char* name) {
  if (s < 0 || s >= l[k].n || !l[k].row[s].used) return false;
  copy_name(l[k].row[s].name, name, k == kJuno ? kName : kFmName);
  return touch(k), true;
}
bool Lists::swap(int k, int a, int b) {
  if (a < 0 || b < 0 || a >= kRows || b >= kRows || a == b) return false;
  List& x = l[k];
  for (; x.n <= (a > b ? a : b); ++x.n) x.row[x.n].used = x.row[x.n].have = false;
  const Row t = x.row[a];
  x.row[a] = x.row[b], x.row[b] = t;
  return trim(k), touch(k), true;
}
void Lists::seed(int k) {
  List& x = l[k];
  if (x.n) return;
  const int n = k == kJuno ? kRows : kRom;
  for (int s = 0; s < n; ++s) {
    Row& r = x.row[s];
    memset(&r, 0, sizeof r);
    r.used = r.have = true;
    if (k == kJuno) {
      memcpy(r.b, juno::kPatches[s].b, kJunoBytes), copy_name(r.name, juno::kPatches[s].name, kName);
    } else {
      memcpy(r.b, rom_voice(s), kFmBytes), memcpy(r.md5, rom_md5[s / kBank], 16), r.voice = (uint8_t)(s % kBank);
      voice_name(r.b + 118, r.name);
    }
  }
  x.n = n;
  touch(k);
}

// ---- what PAT picks from
void Lists::row_name(int k, int s, char out[kShown]) const {
  out[0] = 0;
  if (s < 0 || s >= rows(k)) return;
  if (!built_in(k)) txt::copy(out, kShown, l[k].row[s].used ? l[k].row[s].name : "(empty)");
  else if (k == kJuno) txt::copy(out, kShown, juno::kPatches[s].name);
  else voice_name(rom_voice(s) + 118, out);
}
const uint8_t* Lists::pick(int pat, const char** name) const {
  static const uint8_t kQuiet[kJunoBytes] = {0};
  const List& x = l[kJuno];
  if (!x.n || (pat == 127 && x.n == kRows && x.row[126].used && !memcmp(x.row[126].b, juno::kPatches[126].b, kJunoBytes)))
    return *name = juno::kPatches[pat & 127].name, juno::kPatches[pat & 127].b;
  const Row& r = x.row[pat >= x.n ? x.n - 1 : pat];
  *name = r.used ? r.name : "(empty)";
  return r.used ? r.b : kQuiet;
}
bool Lists::wants(const uint8_t md5[16]) const {
  for (int s = 0; s < l[kFm].n; ++s)
    if (l[kFm].row[s].used && !l[kFm].row[s].have && !memcmp(l[kFm].row[s].md5, md5, 16)) return true;
  return false;
}
void Lists::found(int s, const uint8_t* b) {
  Row& r = l[kFm].row[s];
  memcpy(r.b, b, kFmBytes), r.have = true;
  touch(kFm);
}

}  // namespace presets
