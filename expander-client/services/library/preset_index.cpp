// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/preset_index.cpp - see preset_index.h.
#include "preset_index.h"

#include <string.h>

#include "juno_patches.h"

namespace presets {
namespace {
constexpr int kPath = 121;                        // the runtime's, with the end
constexpr int kBite = 8, kScanBite = 4096, kSortBite = 256;
constexpr uint64_t kSettle = 2000000, kAgain = 20000;
constexpr int kTries = 100;
constexpr int kBankFile = kBankBytes + 8;

int cmp_nocase(const char* a, const char* b) {
  while (*a && txt::lower((uint8_t)*a) == txt::lower((uint8_t)*b)) ++a, ++b;
  return txt::lower((uint8_t)*a) - txt::lower((uint8_t)*b);
}
void strip_syx(char* s) {
  if (txt::ends_nocase(s, ".syx")) s[strlen(s) - 4] = 0;
}
bool below(const char* path, const char* folder) {   // it, or something in it
  size_t n = 0;
  for (; folder[n]; ++n)
    if (txt::lower((uint8_t)path[n]) != txt::lower((uint8_t)folder[n])) return false;
  return !path[n] || path[n] == '/';
}
}  // namespace

void Scan::take(const uint8_t* d, int bytes) {
  for (int i = 0; i < bytes; ++i) {
    const uint8_t c = d[i];
    if (c == 0xF0) {
      len = 0;
    } else if (len < 0) {
      continue;
    } else if (c == 0xF7) {
      if (len == 22 && msg[0] == 0x41 && (msg[1] == 0x30 || msg[1] == 0x31)) {
        if (n < kFilePatches) code[n] = msg[1] == 0x30 ? msg[3] & 0x7F : 0x80, memcpy(b[n], msg + 4, kJunoBytes);
        ++n;
      }
      len = -1;
    } else if (c & 0x80) {
      len = -1;
    } else {
      if (len < 22) msg[len] = c;
      ++len;
    }
  }
}

void CardIndex::init() {
  memset(static_cast<void*>(this), 0, sizeof *this);
  gen = 1;
}
void CardIndex::start(uint64_t now) {
  if (!on) on = dirty = true, walk_at = now;
}
void CardIndex::changed(const char* p, uint64_t now) {
  if (on && (below(p, "/shared/JUNO") || below(p, "/shared/DX7") || txt::same_nocase(p, "/shared"))) dirty = true, walk_at = now + kSettle;
}
bool CardIndex::path(int x, char out[kPath]) const {
  const char* p = text + f[x].path;
  if (strlen(p) + 7 >= (size_t)kPath) return false;
  memcpy(out, "/shared", 7), memcpy(out + 7, p, strlen(p) + 1);
  return true;
}
int CardIndex::bank_of(const uint8_t m[16]) const {
  for (int x = 0; ready && x < nf; ++x)
    if (f[x].md5 && !memcmp(md5(x), m, 16)) return x;
  return -1;
}

// ---- what is put into it
uint32_t CardIndex::put(const void* s, uint32_t n) {   // 0: no room
  if (nt_k[k] + n > kTextOf[k] || nt + n > kTextBytes) return full[k] = true, 0;
  const uint32_t to = nt;
  memcpy(text + to, s, n);
  nt += n, nt_k[k] += n;
  return to;
}
int CardIndex::folder(const char* name, const char* path, int up, int kind) {
  if (nf_k[kind] >= kFoldersOf[kind]) return full[kind] = true, -1;
  const uint32_t t = put(name), p = put(path);
  if (!t || !p) return -1;
  Folder& x = f[nf];
  memset(&x, 0, sizeof x);
  x.text = t, x.path = p, x.up = (int16_t)up, x.kind = (uint8_t)kind, x.depth = (uint8_t)(up < 0 ? 0 : f[up].depth + 1);
  ++nf_k[kind];
  return nf++;
}
CardIndex::Item* CardIndex::add(Type t, uint32_t name, uint32_t data) {
  if (ni_k[k] >= kItemsOf[k] || !name) return full[k] = true, nullptr;
  ++ni_k[k];
  Item& x = it[ni++];
  x.type = t, x.text = name, x.data = data;
  return &x;
}
void CardIndex::built_in(Item* x) {
  const int kind = f[at_f].kind, n = kind == kJuno ? kFactory : kRom, d = folder(text + x->text, "", at_f, kind);
  x->type = kHidden;
  if (d < 0) return;
  f[d].filled = 1, f[d].first = (uint16_t)ni;
  for (int e = 0; e < n; ++e) {
    char s[kFmName];
    if (kind == kFm) voice_name(rom_voice(e) + 118, s);
    if (!add(kind == kFm ? kRomVoice : kFactoryPatch, put(kind == kFm ? s : juno::kPatches[e].name), (uint32_t)e)) break;
    ++f[d].n;
  }
  x->type = kDir, x->data = (uint32_t)d, x->text = f[d].text;
}
bool CardIndex::full_path(const Item& x, char out[kPath]) const {   // of a folder's entry
  const char *a = text + f[at_f].path, *b = text + x.text;
  const size_t n = strlen(a), m = strlen(b);
  if (7 + n + 1 + m >= (size_t)kPath) return false;
  memcpy(out, "/shared", 7), memcpy(out + 7, a, n), out[7 + n] = '/', memcpy(out + 8 + n, b, m + 1);
  return true;
}
void CardIndex::juno_file(Item* x) {
  char nm[128], p[kPath];
  txt::copy(nm, sizeof nm, text + x->text), strip_syx(nm);
  x->type = kHidden;
  const int n = scan.n < kFilePatches ? scan.n : kFilePatches;
  if (n == 1) {
    char s[kName];
    txt::copy(s, sizeof s, nm);
    const uint32_t t = put(s), d = put(scan.b[0], kJunoBytes);
    if (t && d) x->type = kPatch, x->text = t, x->data = d;
  } else if (n > 1 && full_path(*x, p)) {
    const int d = folder(nm, p + 7, at_f, kJuno);
    if (d < 0) return;
    f[d].filled = 1, f[d].first = (uint16_t)ni;
    for (int i = 0; i < n; ++i) {
      char s[kName];
      const uint8_t c = scan.code[i];
      txt::Out o(s, sizeof s);
      if (c < 128) o.ch(c < 64 ? 'A' : 'B').num((c & 63u) / 8 + 1).num(c % 8u + 1);
      else o.ch('#').num((uint32_t)i + 1);
      o.ch(' ').raw(nm);
      const uint32_t t = put(s), b = put(scan.b[i], kJunoBytes);
      if (!t || !b || !add(kPatch, t, b)) break;
      ++f[d].n;
    }
    x->type = kDir, x->data = (uint32_t)d, x->text = f[d].text;
  }
}
void CardIndex::dx7_file(Item* x) {
  const uint8_t* d = file;
  const int offset = got == kBankFile ? 6 : 0;
  char nm[128], p[kPath];
  txt::copy(nm, sizeof nm, text + x->text), strip_syx(nm);
  x->type = kHidden;
  if (got != kBankBytes && (got != kBankFile || d[0] != 0xF0 || d[1] != 0x43 || d[2] & 0xF0 || d[3] != 0x09 || d[4] != 0x20 || d[5])) return;
  if (!full_path(*x, p)) return;
  const int to = folder(nm, p + 7, at_f, kFm);
  if (to < 0) return;
  uint8_t sum[16];
  md5_of(d + offset, kBankBytes, sum);
  const uint32_t m = put(sum, 16);
  if (!m) return;
  f[to].filled = 1, f[to].first = (uint16_t)ni, f[to].md5 = m, f[to].offset = (uint16_t)offset;
  for (int v = 0; v < kBank; ++v) {
    char s[kFmName];
    voice_name(d + offset + kFmBytes * v + 118, s);
    if (!add(kVoice, put(s), (uint32_t)v)) break;
    ++f[to].n;
  }
  x->type = kDir, x->data = (uint32_t)to, x->text = f[to].text;
}

// ---- the walk: a folder's entries, then each of them, then their order
void CardIndex::walk() {
  ready = dirty = false;
  ni = nf = 0, nt = 1;                            // (0: no room)
  for (int i = 0; i < kKinds; ++i) ni_k[i] = nf_k[i] = 0, nt_k[i] = 0, full[i] = false;
  k = kJuno, folder("JUNO", "/JUNO", -1, kJuno);
  k = kFm, folder("DX7", "/DX7", -1, kFm);
  at_f = 0, tries = 0, retry_at = 0, phase = kOpen;
}
bool CardIndex::done(const struct exb_event& e) {
  if (job <= 0 || e.a != (uint32_t)job) return false;
  job = 0, code = (int)e.b, got = e.b ? 0 : (int)e.n;
  return true;
}
void CardIndex::ask(uint64_t now, int j, Phase then, Phase refused) {
  if (j > 0) return (void)(job = j, phase = then, tries = 0);
  if (++tries < kTries) return (void)(retry_at = now + kAgain);   // (too many jobs)
  tries = 0, got = 0, code = EXB_DONE_FAILED, phase = refused;
}
void CardIndex::list_step() {
  Folder& F = f[at_f];
  for (int b = 0; b < kBite && page_at < got; ++b) {
    const struct exb_file& e = page[page_at++];
    if (e.name[0] == '.' || strlen(e.name) == sizeof e.name - 1) continue;   // (or a name that was cut)
    if (e.dir ? F.depth < 8 : txt::ends_nocase(e.name, ".syx")) F.n += add(e.dir ? kDir : kFile, put(e.name), ~0u) != nullptr;
  }
  if (page_at < got) return;
  if (got < (int)(sizeof page / sizeof page[0])) at = F.first, phase = kFiles;
  else from = page[got - 1].at + 1, phase = kMore;
}
void CardIndex::item_step(uint64_t now) {
  Folder& F = f[at_f];
  char p[kPath];
  for (int b = 0; b < kBite; ++b) {
    if (at >= F.first + F.n) return pack();
    Item* x = &it[at];
    if (x->type == kBuiltin) return built_in(x), (void)++at;
    if (!full_path(*x, p)) {                      // (longer than the runtime takes)
      x->type = kHidden;
    } else if (x->type == kDir) {
      const int d = folder(text + x->text, p + 7, at_f, F.kind);
      if (d < 0) x->type = kHidden;
      else x->data = (uint32_t)d;
    } else {
      return ask(now, exb_file_read(p, 0, file, F.kind == kJuno ? kSyxMost : kBankFile + 1), kReading, kReading);
    }
    ++at;
  }
}
void CardIndex::pack() {                          // what was no preset goes; then the order
  Folder& F = f[at_f];
  int n = 0;
  for (int i = 0; i < F.n; ++i)
    if (it[F.first + i].type != kHidden) it[F.first + n++] = it[F.first + i];
  F.n = (uint16_t)n;
  skip = at_f <= kFm && n ? 1 : 0;                // the built-ins stay first
  gap = (n - skip) / 2, sort_i = gap, phase = kSort;
}
bool CardIndex::before(const Item& a, const Item& b) const {   // folders first, then by name
  if ((a.type == kDir) != (b.type == kDir)) return a.type == kDir;
  return cmp_nocase(text + a.text, text + b.text) < 0;
}
bool CardIndex::sort() {                          // upstream's shell sort, so many moves a step. True: done
  Item* a = it + f[at_f].first + skip;
  const int n = f[at_f].n - skip;
  for (int moves = 0; gap > 0; gap /= 2, sort_i = gap)
    for (; sort_i < n; ++sort_i) {
      if (moves++ >= kSortBite) return false;
      const Item t = a[sort_i];
      int j = sort_i;
      for (; j >= gap && before(t, a[j - gap]); j -= gap, ++moves) a[j] = a[j - gap];
      a[j] = t;
    }
  return true;
}
void CardIndex::step(uint64_t now, bool hold) {
  if (phase == kIdle) {
    if (dirty && !hold && now >= walk_at) walk();
    return;
  }
  if (job > 0 || now < retry_at) return;
  if (phase == kOpen) {
    while (at_f < nf && f[at_f].filled) ++at_f;
    if (at_f >= nf) {
      phase = kIdle, ready = true, ++gen;
      char t[159];
      txt::Out o(t, sizeof t);
      o.raw("presets: ").num((uint32_t)nf).raw(" folders, ").num((uint32_t)ni).raw(" presets on the card and built in");
      return exb_log(o.raw(full[kJuno] ? ", JUNO FULL" : "").raw(full[kFm] ? ", FM FULL" : "").b);
    }
    Folder& F = f[at_f];
    k = F.kind;
    F.first = (uint16_t)ni, from = 0, phase = kMore;
    if (at_f <= kFm) F.n += add(kBuiltin, put(at_f == kJuno ? "FACTORY" : "ROM"), 0) != nullptr;
  }
  if (phase == kMore) {
    char p[kPath];
    path(at_f, p), page_at = 0;
    return ask(now, exb_file_list(p, from, page, sizeof page / sizeof page[0]), kList, kList);
  }
  if (phase == kList) return list_step();
  if (phase == kFiles) return item_step(now);
  if (phase == kReading) {
    if (f[at_f].kind == kFm) return dx7_file(&it[at++]), (void)(phase = kFiles);
    scan.start(), scanned = 0, phase = kScanning;
  }
  if (phase == kScanning) {
    const int n = got - scanned < kScanBite ? got - scanned : kScanBite;
    scan.take(file + scanned, n);
    if ((scanned += n) >= got) juno_file(&it[at++]), phase = kFiles;
    return;
  }
  if (phase == kSort && sort()) ++at_f, phase = kOpen;
}
uint32_t CardIndex::due(uint64_t now, bool hold) const {
  uint64_t t = retry_at;
  if (phase == kIdle) {
    if (!dirty || hold) return ~0u;
    t = walk_at;
  } else if (job > 0) {
    return ~0u;
  }
  return t > now ? (uint32_t)(t - now) : 0;
}

}  // namespace presets
