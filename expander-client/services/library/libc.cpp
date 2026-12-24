// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/libc.cpp - the C library functions upstream's .sfz reader, slot resolver and SAMPLE page call that none of blob/exb.h,
// ../common/svc.cpp and ../play/libc.cpp has: the blob's own (hidden) copies.
#include <stddef.h>
#include <stdint.h>

extern "C" {
size_t strlen(const char*);
void* memcpy(void*, const void*, size_t);
int strncmp(const char*, const char*, size_t);   // ../play/libc.cpp
char* strcpy(char* to, const char* s) {
  memcpy(to, s, strlen(s) + 1);
  return to;
}
char* strstr(const char* s, const char* what) {
  const size_t n = strlen(what);
  for (; *s; ++s)
    if (!strncmp(s, what, n)) return const_cast<char*>(s);
  return nullptr;
}
char* strrchr(const char* s, int c) {
  const char* last = nullptr;
  do
    if (*s == (char)c) last = s;
  while (*s++);
  return const_cast<char*>(last);
}
size_t strnlen(const char* s, size_t most) {
  size_t n = 0;
  while (n < most && s[n]) ++n;
  return n;
}
int strcasecmp(const char* a, const char* b) {
  const auto low = [](char c) { return c >= 'A' && c <= 'Z' ? c + 32 : (int)(uint8_t)c; };
  while (*a && low(*a) == low(*b)) ++a, ++b;
  return low(*a) - low(*b);
}
}
