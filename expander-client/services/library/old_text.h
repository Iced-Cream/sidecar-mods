// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/old_text.h - the text of Sidecar 0.5.3's pool files, a line at a time: samples.pool.txt,
// wavetables.pool.txt, instruments.pool.txt and pool-used.txt of a project, and projects.txt, which says what key a
// project's files are under. Reads and refuses what sidecar-firmware ace19d7 core/lib/pools_fmt.cpp, ref.cpp,
// core/fmt/fmt.cpp (text_header) and core/bundle/projects.cpp do. Checked against them: ../../tests/library/check_old.py.
//
//   #sidecar samplepool 1            (wtpool, instpool, poolused)
//   A010 sample <sha256|-> <size> <path>[TAB<name>[TAB<frames> <channels> <rate>]]
//   H001 input IN
//   H011 builtin PAD
//   B003 instrument <sha256|-> <size> <path>[TAB<name>]
//    m <sha256|-> <size> <path>      (an instrument's sample, in its .sfz's order)
//   smp A010 3                       (pool-used.txt: seen playing 3 times. "ram smp A010", "ram smp *": always in RAM)
#pragma once
#include "pools.h"

namespace old {

constexpr int kLine = 400, kUsedLine = 64, kHint = 160, kKey = 24;   // with the end

struct Line {
  bool member;
  int code;                // a member's: its instrument's
  uint8_t type, id, ch;
  bool has_sha;
  uint32_t frames, rate;
  uint64_t size;
  uint8_t sha[32];
  char name[pools::kName];
  char hint[kHint];        // its path, from the card's root on
};

inline bool digit(char c) { return c >= '0' && c <= '9'; }
inline bool number(const char** p, uint32_t max, uint32_t* v) {
  const char* q = *p;
  uint64_t x = 0;
  if (!digit(*q)) return false;
  for (; digit(*q); ++q)
    if ((x = x * 10 + (uint64_t)(*q - '0')) > max) return false;
  return *v = (uint32_t)x, *p = q, true;
}
inline bool hex32(const char* s, uint8_t* out) {
  for (int i = 0; i < 64; ++i) {
    const int c = txt::lower((uint8_t)s[i]), v = digit((char)c) ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
    if (v < 0) return false;
    out[i / 2] = (uint8_t)(i & 1 ? out[i / 2] | v : v << 4);
  }
  return true;
}
// "<sha256|-> <size> <path>", up to a tab or the end: past it, null when it is none
inline const char* reference(const char* p, Line* o) {
  o->has_sha = *p != '-';
  if (o->has_sha && !hex32(p, o->sha)) return nullptr;
  p += o->has_sha ? 64 : 1;
  if (*p++ != ' ' || !digit(*p)) return nullptr;
  int digits = 0;
  for (o->size = 0; digit(*p); ++p) {
    if (++digits > 19) return nullptr;
    o->size = o->size * 10 + (uint64_t)(*p - '0');
  }
  if (*p++ != ' ' || *p != '/') return nullptr;
  size_t n = 0;
  while (p[n] && p[n] != '\t') ++n;
  if (n >= (size_t)kHint) return nullptr;
  txt::copy(o->hint, sizeof o->hint, p, n);
  return p + n;
}

// A file's first line: null when this may read it, else why not. (A newer one says what the oldest reader is.)
inline const char* header(const char* s, const char* format) {
  const char* const damaged = "not a list file";
  if (!txt::starts(s, "#sidecar ")) return damaged;
  s += 9;
  const size_t n = strlen(format);
  if (!txt::starts(s, format) || s[n] != ' ') return damaged;
  s += n + 1;
  uint32_t v, min = 0;
  if (!number(&s, 65535, &v)) return damaged;
  if (*s && (!txt::starts(s, " min=") || (s += 5, !number(&s, 65535, &min)) || *s)) return damaged;
  return v > 1 && (min ? min : v) > 1 ? "made by a newer Sidecar" : nullptr;
}

// A list's lines after the first, in order
struct List {
  int list, last;          // the row before, -1 none
  bool inst;               // ... was an instrument: its samples may follow
  void start(int l) { list = l, last = -1, inst = false; }
  // 1 a line with something in it, 0 without, -1 not this format: upstream refuses the whole file. s: without its end
  int read(const char* s, Line* o) {
    memset(o, 0, sizeof *o);
    if (!*s || *s == '#') return 0;
    if (*s == ' ') {
      if (list != pools::kInstr || !inst || s[1] != 'm' || s[2] != ' ') return -1;
      const char* end = reference(s + 3, o);
      if (!end || *end) return -1;
      o->member = true, o->code = last, o->type = pools::kSample;
      return 1;
    }
    if (!pools::parse_row(s, &o->code, &s) || *s++ != ' ' || !pools::row_of(o->code) || o->code <= last) return -1;
    last = o->code;
    static const char* const kWords[] = {"sample ", "input ", "builtin ", "instrument "};
    int t = -1;
    for (int k = 0; k < 4 && t < 0; ++k)
      if (txt::starts(s, kWords[k])) t = pools::kSample + k, s += strlen(kWords[k]);
    if (t < 0) return -1;
    o->type = (uint8_t)t, inst = t == pools::kInstrument;
    if (t == pools::kInput || t == pools::kBuiltin) {
      const int id = pools::special_of(list, t, s);
      return o->id = (uint8_t)id, id < 0 ? -1 : 1;
    }
    if (inst != (list == pools::kInstr)) return -1;
    if (!(s = reference(s, o))) return -1;
    if (*s) {              // a tab: its name, and what a loader found in it
      const char* tab = txt::find(++s, '\t');
      const size_t n = tab ? (size_t)(tab - s) : strlen(s);
      if (n >= sizeof o->name) return -1;
      txt::copy(o->name, sizeof o->name, s, n);
      if (tab) {
        uint32_t ch;
        s = tab + 1;
        if (!number(&s, ~0u, &o->frames) || *s++ != ' ' || !number(&s, 255, &ch) || *s++ != ' ' || !number(&s, 10000000, &o->rate) || *s)
          return -1;
        o->ch = (uint8_t)ch;
      }
    }
    if (inst) {
      const char* b = txt::last(o->hint, '/') + 1;
      if (*b == '.' || !(txt::ends_nocase(b, ".sfz") || txt::ends_nocase(b, ".elmulti"))) return -1;
    }
    return 1;
  }
};

// pool-used.txt's: 1 a row's count, 2 a row always in RAM, 3 a list, 0 nothing, -1 not this format
inline int used(const char* s, int* list, int* code, uint32_t* count) {
  if (!*s || *s == '#') return 0;
  const char* sp = txt::find(s, ' ');
  char tag[8];
  if (!sp || sp == s || sp - s >= (int)sizeof tag) return -1;
  txt::copy(tag, sizeof tag, s, (size_t)(sp - s));
  if (txt::same(tag, "ram")) {
    const char* row = txt::find(s = sp + 1, ' ');
    if (!row || row - s >= (int)sizeof tag) return -1;
    txt::copy(tag, sizeof tag, s, (size_t)(row - s)), ++row;
    if ((*list = pools::list_of(tag)) < 0) return -1;
    return txt::same(row, "*") ? 3 : pools::parse_row(row, code, &s) && !*s ? 2 : -1;
  }
  *list = pools::list_of(tag), s = sp + 1;
  return *list >= 0 && pools::parse_row(s, code, &s) && *s++ == ' ' && number(&s, ~0u, count) && !*s ? 1 : -1;
}

// The key a project of this name had before 0.5.3 knew the Rytm's slots: a card of that time still has its files there
inline void key_of_name(const char* name, char out[kKey]) {
  size_t n = 0;
  for (; *name && n < (size_t)kKey - 1; ++name) {
    const char c = *name, l = (char)txt::lower((uint8_t)c);
    out[n++] = digit(c) || (l >= 'a' && l <= 'z') || c == '-' || c == '_' || c == ' ' || c == '.' ? c : '_';
  }
  while (n && (out[n - 1] == ' ' || out[n - 1] == '.')) --n;
  out[n] = 0;
  if (!n) txt::copy(out, kKey, "_default");
}
inline bool slot_key(const char* k) {   // "@005", the Rytm's project slot; "@000" is what was in none
  return k[0] == '@' && digit(k[1]) && digit(k[2]) && digit(k[3]) && !k[4] && (k[1] - '0') * 100 + (k[2] - '0') * 10 + k[3] - '0' <= 128;
}
inline bool is_key(const char* k) {
  char same[kKey];
  return slot_key(k) || (strlen(k) < (size_t)kKey && (key_of_name(k, same), txt::same(k, same)));
}
// A line of projects.txt, "key TAB the Rytm's name TAB counter TAB date TAB flags": false: none
inline bool project(const char* s, char key[kKey], char name[kKey]) {
  char* const outs[2] = {key, name};
  for (char* out : outs) {
    const char* tab = txt::find(s, '\t');
    if (!tab) return false;
    txt::copy(out, kKey, s, (size_t)(tab - s)), s = tab + 1;
  }
  return key[0] && is_key(key);
}

}  // namespace old
