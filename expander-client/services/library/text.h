// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/text.h - the little text work the library control service does: compare, copy, append.
#pragma once
#include <stdint.h>
#include <string.h>

namespace txt {

inline int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
inline bool same(const char* a, const char* b) {
  while (*a && *a == *b) ++a, ++b;
  return *a == *b;
}
inline bool same_nocase(const char* a, const char* b) {
  while (*a && lower((uint8_t)*a) == lower((uint8_t)*b)) ++a, ++b;
  return lower((uint8_t)*a) == lower((uint8_t)*b);
}
inline bool starts(const char* s, const char* with) {
  while (*with)
    if (*s++ != *with++) return false;
  return true;
}
inline bool starts_nocase(const char* s, const char* with) {
  while (*with)
    if (lower((uint8_t)*s++) != lower((uint8_t)*with++)) return false;
  return true;
}
inline bool ends_nocase(const char* s, const char* with) {   // and something before it
  const size_t n = strlen(s), k = strlen(with);
  return n > k && same_nocase(s + n - k, with);
}
inline const char* find(const char* s, char c) {
  for (; *s; ++s)
    if (*s == c) return s;
  return nullptr;
}
inline const char* last(const char* s, char c) {
  const char* at = nullptr;
  for (; *s; ++s)
    if (*s == c) at = s;
  return at;
}
inline void copy(char* to, size_t cap, const char* s, size_t n) {   // cut to fit
  if (n > cap - 1) n = cap - 1;
  memcpy(to, s, n);
  to[n] = 0;
}
inline void copy(char* to, size_t cap, const char* s) { copy(to, cap, s, strlen(s)); }

// Appends to b, which stays ended; what does not fit is left out and said
struct Out {
  char* b;
  int cap, n = 0;
  bool full = false;
  Out(char* buf, int size) : b(buf), cap(size) { b[0] = 0; }
  Out& raw(const char* s) {
    for (; *s; ++s) ch(*s);
    return *this;
  }
  Out& ch(char c) {
    if (n + 1 >= cap) return full = true, *this;
    b[n++] = c, b[n] = 0;
    return *this;
  }
  Out& num(uint32_t v) { return num64(v); }
  Out& num64(uint64_t v) {
    char d[20];
    int k = 0;
    do d[k++] = (char)('0' + v % 10), v /= 10;
    while (v);
    while (k) ch(d[--k]);
    return *this;
  }
  Out& json(const char* s) {   // quoted, as upstream's json_str
    ch('"');
    for (; *s; ++s) {
      if (*s == '"' || *s == '\\') ch('\\');
      ch((uint8_t)*s < 0x20 ? ' ' : *s);
    }
    return ch('"');
  }
  void back(int to) { n = to, b[n] = 0, full = false; }
};

}  // namespace txt
