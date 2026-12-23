// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/libc.cpp - the C library functions the sequencer's sources call that blob/exb.h does not list: the
// blob's own (hidden) copies, as common/svc.cpp has them for the engines.
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

extern "C" {
int strcmp(const char* a, const char* b) {
  while (*a && *a == *b) ++a, ++b;
  return (uint8_t)*a - (uint8_t)*b;
}
int strncmp(const char* a, const char* b, size_t n) {
  for (; n; --n, ++a, ++b) {
    if (*a != *b) return (uint8_t)*a - (uint8_t)*b;
    if (!*a) break;
  }
  return 0;
}
char* strchr(const char* s, int c) {
  for (;; ++s) {
    if (*s == (char)c) return (char*)s;
    if (!*s) return nullptr;
  }
}
void* memchr(const void* s, int c, size_t n) {
  for (const uint8_t* p = (const uint8_t*)s; n; --n, ++p)
    if (*p == (uint8_t)c) return (void*)p;
  return nullptr;
}
int atoi(const char* s) {
  while (*s == ' ' || *s == '\t') ++s;
  bool neg = *s == '-';
  if (*s == '-' || *s == '+') ++s;
  int v = 0;
  for (; *s >= '0' && *s <= '9'; ++s) v = v * 10 + (*s - '0');
  return neg ? -v : v;
}
long strtol(const char* s, char** end, int base) {   // glibc's atoi is an inline strtol(s, 0, 10)
  (void)base;
  const char* q = s;
  while (*q == ' ' || *q == '\t' || *q == '-' || *q == '+') ++q;
  while (*q >= '0' && *q <= '9') ++q;
  if (end) *end = (char*)q;
  const char* p = s;
  while (*p == ' ' || *p == '\t') ++p;
  bool neg = *p == '-';
  if (*p == '-' || *p == '+') ++p;
  long v = 0;
  for (; *p >= '0' && *p <= '9'; ++p) v = v * 10 + (*p - '0');
  return neg ? -v : v;
}
long long llround(double x) { return x < 0 ? -(long long)(0.5 - x) : (long long)(x + 0.5); }

// Integers, strings and characters: %d %u %x %c %s %%, with l and ll, a width, leading zeros and a precision (* takes it
// from the arguments). The length written
// (without the end), at most cap - 1.
int vsniprintf(char* out, size_t cap, const char* f, va_list ap) {
  size_t n = 0;
  auto put = [&](char c) {
    if (n + 1 < cap) out[n++] = c;
  };
  for (; *f; ++f) {
    if (*f != '%') {
      put(*f);
      continue;
    }
    ++f;
    char pad = ' ';
    int width = 0, longs = 0, prec = -1;
    if (*f == '0') pad = '0', ++f;
    for (; *f >= '0' && *f <= '9'; ++f) width = width * 10 + (*f - '0');
    if (*f == '.' && f[1] == '*')
      prec = va_arg(ap, int), f += 2;
    else if (*f == '.')
      for (prec = 0, ++f; *f >= '0' && *f <= '9'; ++f) prec = prec * 10 + (*f - '0');
    for (; *f == 'l'; ++f) ++longs;
    if (*f == 's') {
      const char* s = va_arg(ap, const char*);
      for (s = s ? s : "?"; prec && *s; ++s, --prec) put(*s);   // (-1: no end but the string's)
    } else if (*f == 'c') {
      put((char)va_arg(ap, int));
    } else if (*f == 'd' || *f == 'u' || *f == 'x') {
      unsigned base = *f == 'x' ? 16 : 10;
      uint64_t u;
      bool neg = false;
      if (*f == 'd') {
        int64_t v = longs ? (int64_t)va_arg(ap, long) : (int64_t)va_arg(ap, int);
        neg = v < 0, u = neg ? 0 - (uint64_t)v : (uint64_t)v;
      } else {
        u = longs ? (uint64_t)va_arg(ap, unsigned long) : (uint64_t)va_arg(ap, unsigned);
      }
      char d[24];
      int k = 0;
      do d[k++] = "0123456789abcdef"[u % base], u /= base;
      while (u);
      if (prec == 0 && k == 1 && d[0] == '0') k = 0;   // (%.0d of 0 is nothing)
      if (neg) put('-');
      for (int w = width - (neg ? 1 : 0); w > k; --w) put(pad);
      while (k) put(d[--k]);
    } else {
      put('%');
      if (!*f) break;
      if (*f != '%') put(*f);
    }
  }
  if (cap) out[n] = 0;
  return (int)n;
}
int sniprintf(char* out, size_t cap, const char* f, ...) {
  va_list ap;
  va_start(ap, f);
  int n = vsniprintf(out, cap, f, ap);
  va_end(ap);
  return n;
}
long __isoc23_strtol(const char* s, char** end, int base) { return strtol(s, end, base); }   // glibc 2.38's name for it
int __popcountdi2(long long x) {   // the compiler's, on x86-64 (AArch64 has the instruction)
  int n = 0;
  for (unsigned long long v = (unsigned long long)x; v; v &= v - 1) ++n;
  return n;
}
}  // extern "C"
