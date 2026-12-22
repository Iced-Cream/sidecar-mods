// SPDX-License-Identifier: GPL-3.0-or-later
// tests/display/zlib.h - what shot.c takes from zlib to write its pictures, which this run does not (SHOT_NOFRAMES).
#pragma once
#include <stdint.h>
typedef unsigned long uLong, uLongf;
static inline uLong compressBound(uLong n) { return n; }
static inline int compress2(unsigned char* to, uLongf* n, const unsigned char* from, uLong m, int level) {
  return (void)to, (void)n, (void)from, (void)m, (void)level, -1;
}
static inline uLong crc32(uLong c, const unsigned char* d, unsigned n) { return (void)d, (void)n, c; }
#define Z_OK 0
