// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/slicefile.cpp - see slicefile.h. Upstream's sources are included, so that its reader's parts can be
// called on a piece of a text.
#include "slicefile.h"

#include <stddef.h>

extern "C" int sniprintf(char* out, size_t cap, const char* f, ...);   // ../play/libc.cpp

#include "../../upstream/core/chop/slicemap.cpp"

namespace core {
namespace chop {
namespace {

constexpr uint32_t kPiece = 768;           // characters a step, then up to the next line that starts a header
constexpr int kWrites = 3;                 // slices written a step

// Where a piece from `at` on may end: before a '<' that starts a line, outside a comment. Upstream's scan() ends the
// region it is in there, whether the text goes on or not
uint32_t piece_end(const char* t, uint32_t n, uint32_t at) {
  for (uint32_t i = at; i < n; ++i) {
    if (t[i] == '/' && i + 1 < n && t[i + 1] == '*') {
      for (i += 2; i + 1 < n && !(t[i] == '*' && t[i + 1] == '/');) ++i;
      ++i;
    } else if (t[i] == '<' && i - at >= kPiece && t[i - 1] == '\n') {
      return i;
    }
  }
  return n;
}
bool starts(const char* t, uint32_t n, const char* with) {
  const uint32_t k = (uint32_t)strlen(with);
  return n >= k && !memcmp(t, with, k);
}
}  // namespace

int file_version(const char* t, uint32_t n, uint16_t* mr, uint32_t* body) {   // version_of(), without the search for a region
  if (starts(t, n, "// sidecar slicemap ")) return version_of(t, n < 256 ? n : 256, mr, body);
  *mr = 1, *body = 0;
  return starts(t, n, "// sidecar ") ? 0 : 1;
}
void parse_open(void* mem, Map* m, const char* dir) {
  static_assert(sizeof(Parse) <= slicefile::kParse, "slicefile::kParse");
  Parse* p = static_cast<Parse*>(mem);
  memset(static_cast<void*>(p), 0, sizeof *p);
  p->m = m, p->dir = dir, p->key = -1;
}
bool parse_piece(void* mem, const char* t, uint32_t n, uint32_t* at) {
  const uint32_t end = piece_end(t, n, *at), from = *at;
  *at = end;
  Parse* p = static_cast<Parse*>(mem);
  if (memchr(t + from, 0, end - from)) return p->fail_with("a NUL byte (binary data)");
  return scan(t + from, (int)(end - from), p);
}
const char* parse_why(const void* mem) {
  const Parse* p = static_cast<const Parse*>(mem);
  return p->why[0] ? p->why : "damaged";
}
bool parse_close(void* mem, char* why, int cap) {   // the end of upstream's read()
  Parse* p = static_cast<Parse*>(mem);
  Map* m = p->m;
  if (!m->n) return say(why, cap, "no slices");
  if (!m->sample[0] && p->gsample[0]) sniprintf(m->sample, sizeof m->sample, "%s", p->gsample);
  if (m->frames)
    for (int k = 0; k < m->n; ++k) {
      Slice& s = m->s[k];
      if (s.alt >= 0) continue;
      if (s.start >= m->frames) return say(why, cap, "a slice past the sample's end");
      if (s.end > m->frames) s.end = m->frames;
    }
  return true;
}
bool parse_head(const char* t, uint32_t n, uint8_t* sha, bool* has, char* path, int cap) {
  *has = false, path[0] = 0;
  for (uint32_t i = 0; i < n; ++i) {
    if (i && t[i - 1] != ' ' && t[i - 1] != '\n' && t[i - 1] != '\t' && t[i - 1] != '>') continue;
    if (starts(t + i, n - i, "sc_sha=") && n - i >= 7 + 64 && sha_of(t + i + 7, 64, sha)) *has = true;
    if (!starts(t + i, n - i, "sample=")) continue;
    const int v = (int)i + 7, e = runon_end(t, v, (int)n);
    if (e >= (int)n || e - v >= cap) return *has;   // (cut off)
    for (int k = v; k < e; ++k) path[k - v] = t[k] == '\\' ? '/' : t[k];
    path[e - v] = 0;
    return true;
  }
  return *has;
}

}  // namespace chop
}  // namespace core

namespace slicefile {
using namespace core::chop;
namespace {
enum : uint8_t { kFirst, kFirstText, kUpgrade, kSecond, kSecondText, kEnd };
}

// ---- writing: upstream's write() of a map with one slice at a time. Its line starts "<region> key=36"
void Save::start(const Map& m) { one = m, one.n = 1, k = n = 0; }
int Save::step(const Map& m, char* out) {
  char b[2 * kPathLen + 1024];
  for (int c = 0; c < kWrites && k < m.n; ++c, ++k) {
    one.s[0] = m.s[k];
    const int len = write(one, b, sizeof b);
    if (len <= 0) return -1;
    int at = len - 1;                      // past the last line's end, back to its start
    while (at > 0 && b[at - 1] != '\n') --at;
    static const char kStart[] = "<region> key=";
    constexpr int kKey = sizeof kStart - 1;
    if (memcmp(b + at, kStart, (size_t)kKey)) return -1;
    char key[8];
    sniprintf(key, sizeof key, "%d", kKeyBase + k);
    const int head = k ? 0 : at, nk = (int)strlen(key), rest = at + kKey + 2;   // ("36")
    if (n + head + kKey + nk + len - rest >= kText) return -1;
    memcpy(out + n, b, (size_t)head), n += head;
    memcpy(out + n, kStart, (size_t)kKey), n += kKey;
    memcpy(out + n, key, (size_t)nk), n += nk;
    memcpy(out + n, b + rest, (size_t)(len - rest)), n += len - rest;
  }
  out[n] = 0;
  return k < m.n ? 1 : m.n ? 0 : -1;
}

// ---- reading
void Load::start(const char* t, uint32_t n, const char* folder, Map* map, char* scratch) {
  text = t, len = n, m = map, up = scratch, st = kFirst, upgraded = again = false, why[0] = 0;
  sniprintf(dir, sizeof dir, "%s", folder);
}
int Load::bad(const char* w) {
  if (w != why) sniprintf(why, sizeof why, "%s", w);
  return st = kEnd, -1;
}
bool Load::open(const char* t, uint32_t n, const char* folder) {
  uint16_t mr = 0;
  version = file_version(t, n, &mr, &at);
  if (!version || (version > kVersion && mr > kVersion)) return bad(version ? "a newer version" : "not a slice map"), false;
  text = t, len = n;
  map_clear(m);
  parse_open(mem, m, folder);
  return true;
}
int Load::more() {
  if (at < len) return parse_piece(mem, text, len, &at) ? 1 : bad(parse_why(mem));
  return parse_close(mem, why, sizeof why) ? 0 : bad(why);
}
// A map whose first slice has a sample of its own, which 0.5.3 writes and then does not read: it takes that sample for the
// map's, and the others' for a wrong one. Read once more with the map's own, which its head has
bool Load::retry() {
  uint8_t sha[32];
  char path[kPathLen];
  if (again || upgraded || strcmp(why, "a region of another sample") || !head(text, len, sha, path, sizeof path) || path[0] != '/') return false;
  if (!open(text, len, dir)) return false;
  sniprintf(m->sample, sizeof m->sample, "%s", path);
  return again = true;
}
int Load::step() {
  switch (st) {
    case kFirst:
      if (!open(text, len, dir)) return -1;
      upgraded = version == 1;
      if (upgraded) parse_open(mem, m, "");   // (its paths take the folder when they are read again)
      return st = kFirstText, 1;
    case kFirstText: {
      const int r = more();
      if (r < 0 && retry()) return st = kFirstText, 1;
      if (r || !upgraded) return r;
      save.start(*m);
      return st = kUpgrade, 1;
    }
    case kUpgrade: {
      const int r = save.step(*m, up);
      if (r < 0) return bad("too big");
      if (!r) st = kSecond;
      return 1;
    }
    case kSecond: return open(up, (uint32_t)save.n, dir) ? (st = kSecondText, 1) : -1;
    case kSecondText: return more();
    default: return -1;
  }
}

int head(const char* t, uint32_t n, uint8_t sha[32], char* path, int cap) {
  bool has;
  return parse_head(t, n, sha, &has, path, cap) ? has ? 2 : 1 : 0;
}

// ---- GRID: upstream's grid(), its snaps done before
uint32_t reach(uint32_t rate) { return kSnapFrames * (rate ? rate : 48000) / 48000; }
void grid_points(uint32_t frames, int* n, uint32_t* at) {
  *n = clampi(*n, 1, kMaxSlices);
  if ((uint32_t)*n * kMinSlice > frames) *n = (int)(frames / kMinSlice) > 0 ? (int)(frames / kMinSlice) : 1;
  for (int k = 0; k < *n; ++k) at[k] = (uint32_t)((uint64_t)frames * (uint32_t)k / (uint32_t)*n);
}
void grid(Map* m, int n, const uint32_t* at) {
  if (!m->frames) return;
  uint32_t st[kMaxSlices + 1];
  memcpy(st, at, sizeof(uint32_t) * (size_t)n);
  st[n] = m->frames;
  m->n = 0, m->nalt = 0;
  for (int k = 0; k < n; ++k)
    if (st[k + 1] >= st[k] + kMinSlice || k == n - 1) slice_defaults(&m->s[m->n++], st[k], st[k + 1]);
  if (m->n > 1 && m->s[m->n - 1].end - m->s[m->n - 1].start < kMinSlice) m->n--;
  for (int k = 0; k + 1 < m->n; ++k) m->s[k].end = m->s[k + 1].start;
  if (m->n) m->s[m->n - 1].end = m->frames;
}

}  // namespace slicefile
