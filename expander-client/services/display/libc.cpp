// SPDX-License-Identifier: GPL-3.0-or-later
// services/display/libc.cpp - the C library functions the pages call that blob/exb.h does not list: the blob's own
// (hidden) copies.
#include <stddef.h>
#include <stdint.h>

extern "C" {
size_t strlen(const char* s);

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
char* strcpy(char* to, const char* s) {
  for (char* p = to; (*p++ = *s++);) {
  }
  return to;
}
char* strcat(char* to, const char* s) {
  strcpy(to + strlen(to), s);
  return to;
}
char* strchr(const char* s, int c) {
  for (;; ++s) {
    if (*s == (char)c) return (char*)s;
    if (!*s) return nullptr;
  }
}
char* strstr(const char* s, const char* what) {
  const size_t n = strlen(what);
  for (; *s || !n; ++s)
    if (strncmp(s, what, n) == 0) return (char*)s;
  return nullptr;
}
long strtol(const char* s, char** end, int) {   // (base 10 is all the pages ask for)
  const char* p = s;
  while (*p == ' ' || *p == '\t') ++p;
  const bool neg = *p == '-';
  if (*p == '-' || *p == '+') ++p;
  const char* digits = p;
  long v = 0;
  for (; *p >= '0' && *p <= '9'; ++p) v = v * 10 + (*p - '0');
  if (end) *end = (char*)(p == digits ? s : p);
  return neg ? -v : v;
}
}
