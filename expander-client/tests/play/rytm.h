// SPDX-License-Identifier: GPL-3.0-or-later
// tests/play/rytm.h - a small stand-in for the Rytm's OS, for run_play.c and oracle.cpp: what FILL and SONG ask it and
// write to it, as stock SysEx and channel messages. The program that includes it has `frame`, the time in 48 kHz frames;
// it hands over what falls due (answers, xq) and does the commands in `todo`.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The Rytm's own OS, as far as FILL talks to it: eight patterns as stock dumps, answered and taken by number. It keeps its
// lock slots in an order of its own and says two DIRTYs for a dump it took, as upstream measured.
#define REC 13101
#define DUMP 14988
#define SLOTS 0x2091
static uint8_t pat[8][REC];
static struct { int64_t at; int n; } answers[32];   // to give: pattern n, or -1 a DIRTY
static int nanswers, rytm_quiet, rytm_refuse, rytm_deaf, rytm_garble, rytm_late = 10, rytm_garblekit, rytm_at, rytm_bits;
static void later(int ms, int n) {
  if (nanswers < 32) answers[nanswers].at = frame + ms * 48, answers[nanswers++].n = n;
}
static void set_up_patterns(void) {
  for (int p = 0; p < 8; ++p) {
    for (int i = 0; i < REC; ++i) pat[p][i] = (uint8_t)(i * 37 + (i >> 5) + p);
    pat[p][0] = pat[p][1] = pat[p][2] = 0, pat[p][3] = 5;
    for (int t = 0; t < 13; ++t) memset(pat[p] + 4 + t * 641, 0, 112), memset(pat[p] + 4 + t * 641 + 0xB0, 0xFF, 64);
    for (int s = 0; s < 72; ++s) memset(pat[p] + SLOTS + s * 66, 0, 66), memset(pat[p] + SLOTS + s * 66, 0xFF, 2);
    uint8_t* tail = pat[p] + REC - 12;
    tail[0] = 0, tail[1] = 16, tail[6] = 0;            // 16 steps, all tracks alike
  }
}
static void dump_of(int n, uint8_t* m) {
  static const uint8_t head[9] = {0xF0, 0, 0x20, 0x3C, 7, 0, 0x54, 1, 1};
  memset(m, 0, DUMP), memcpy(m, head, 9), m[9] = (uint8_t)n;
  for (int k = 0; k < REC; ++k) {
    int g = 10 + k / 7 * 8, j = k % 7;
    m[g + 1 + j] = pat[n][k] & 127, m[g] |= (uint8_t)(pat[n][k] >> 7 << (6 - j));
  }
  int sum = 0;
  for (int i = 10; i < DUMP - 5; ++i) sum += m[i];
  m[DUMP - 5] = sum >> 7 & 127, m[DUMP - 4] = sum & 127, m[DUMP - 3] = (DUMP - 10) >> 7, m[DUMP - 2] = (DUMP - 10) & 127, m[DUMP - 1] = 0xF7;
}
static int slot_order(const void* a, const void* b) {
  const uint8_t *x = (const uint8_t*)a, *y = (const uint8_t*)b;
  int d = (x[0] == 0xFF) - (y[0] == 0xFF);
  return d ? d : x[1] != y[1] ? y[1] - x[1] : y[0] - x[0];
}
static void take_dump(const uint8_t* m) {
  int n = m[9] & 7, sum = 0;
  for (int i = 10; i < DUMP - 5; ++i) sum += m[i];
  if (((sum >> 7 & 127) != m[DUMP - 5]) || (sum & 127) != m[DUMP - 4]) { printf("%lld bad dump\n", (long long)frame); return; }
  if (rytm_deaf) return;
  uint8_t* r = pat[n];
  for (int k = 0; k < REC; ++k) r[k] = (uint8_t)(m[10 + k / 7 * 8 + 1 + k % 7] | (m[10 + k / 7 * 8] >> (6 - k % 7) & 1) << 7);
  uint8_t pairs[72][132];                              // a lock with its fine half after it moves as one
  int np = 0, w = 0;
  for (int s = 0; s < 72; ++s) {
    const uint8_t* q = r + SLOTS + s * 66;
    if (q[0] == 0xFF || q[0] == 0x80) continue;
    memcpy(pairs[np], q, 66);
    if (s < 71 && q[66] == 0x80) memcpy(pairs[np] + 66, q + 66, 66);
    else memset(pairs[np] + 66, 0, 66);
    ++np;
  }
  qsort(pairs, (size_t)np, 132, slot_order);
  for (int i = 0; i < np; ++i) {
    memcpy(r + SLOTS + w++ * 66, pairs[i], 66);
    if (pairs[i][66] == 0x80) memcpy(r + SLOTS + w++ * 66, pairs[i] + 66, 66);
  }
  for (; w < 72; ++w) memset(r + SLOTS + w * 66, 0, 66), memset(r + SLOTS + w * 66, 0xFF, 2);
  if (rytm_garble) r[4 + 5 * 641 + 0x100] ^= 1, --rytm_garble;
  later(5, -1), later(30, -1);
}
// ... and as far as SONG does: the working buffers (the 0x5A kind of dump, the payload as it is). Each pattern has its own
// working pattern and the kit that names; a PC selects a pattern, while it plays at the next bar.
enum { XKIT = 2988, XPAT = 14978, XSET = 1204, XGLOB = 92 };
static uint8_t xkit[8][XKIT], xpat[8][XPAT], xset[XSET], xglob[XGLOB];
static int xnow, xnext = -1, xmutes, xanswers, playing, box_stop;
static struct { int64_t at; int id; } xq[16];
static void fill_x(uint8_t* p, int n, int seed) {
  for (int i = 0; i < n; ++i) p[i] = (uint8_t)((i * 31 + seed * 17 + (i >> 7)) & 127);
}
static void set_global(int good) {
  uint8_t u[80] = {0};
  for (int t = 0; t < 13; ++t) u[12 + t] = (uint8_t)t;
  u[11] = 13, u[27] = 14, u[32] = !good, u[34] = u[35] = u[36] = u[37] = u[38] = 1, u[44] = u[46] = (uint8_t)good;
  memset(xglob, 0, sizeof xglob);
  for (int k = 0; k < 80; ++k) xglob[k / 7 * 8 + 1 + k % 7] = u[k] & 127, xglob[k / 7 * 8] |= (uint8_t)(u[k] >> 7 << (6 - k % 7));
}
static void set_up_song(void) {
  for (int p = 0; p < 8; ++p) fill_x(xkit[p], XKIT, p), fill_x(xpat[p], XPAT, 40 + p), xpat[p][0] = (uint8_t)p;
  fill_x(xset, XSET, 90), set_global(1);
}
static uint8_t* xbuf(int id, int* n) {
  switch (id) {
    case 0x58: return *n = XKIT, xkit[xpat[xnow][0] & 7];
    case 0x5A: return *n = XPAT, xpat[xnow];
    case 0x5C: return *n = XSET, xset;
    case 0x5D: return *n = XGLOB, xglob;
    default: return 0;
  }
}
static int x_dump(int id, uint8_t* m) {
  int n, sum = 0;
  uint8_t* p = xbuf(id, &n);
  const uint8_t head[10] = {0xF0, 0, 0x20, 0x3C, 7, 0, (uint8_t)id, 1, 1, 0};
  memcpy(m, head, 10), memcpy(m + 10, p, (size_t)n);
  for (int i = 0; i < n; ++i) sum += p[i];
  n += 10;
  m[n] = sum >> 7 & 127, m[n + 1] = sum & 127, m[n + 2] = (uint8_t)((n - 5) >> 7), m[n + 3] = (n - 5) & 127, m[n + 4] = 0xF7;
  return n + 5;
}
// core-ar2 in it: what it takes gets records of its own, whose numbers are in a stored kit: 12 bits a sound, 9 the kit's
static int xgiven;
static uint8_t* kit_bit(uint8_t* p, int b, int* mask) {      // bit b of the kit in its payload, 7 bytes in 8
  int k = b / 8, j = b % 8;
  *mask = j ? 1 << (7 - j) : 1 << (6 - k % 7);
  return p + k / 7 * 8 + (j ? 1 + k % 7 : 0);
}
static void kit_number(uint8_t* p, int at, int w, int v) {
  for (int i = 0; i < w; ++i) {
    int m;
    uint8_t* q = kit_bit(p, at * 8 + i, &m);
    *q = (uint8_t)(v >> (w - 1 - i) & 1 ? *q | m : *q & ~m);
  }
}
static void renumber(uint8_t* p, int given) {
  for (int t = 0; t < 12; ++t) kit_number(p, 46 + 162 * t + 0x70, 12, given ? given * 409 + t * 37 : 0);
  kit_number(p, 0x7C6 + 0x50, 9, given ? given * 41 : 0);
}
static uint32_t sum_of(const uint8_t* p, int n) {
  uint32_t h = 2166136261u;
  for (int i = 0; i < n; ++i) h = (h ^ p[i]) * 16777619u;
  return h;
}
static void x_state(void) {
  long long f = (long long)frame;
  uint8_t k[8][XKIT];                                // a kit's sum is without its records' numbers
  for (int p = 0; p < 8; ++p) memcpy(k[p], xkit[p], XKIT), renumber(k[p], 0);
  for (int p = 0; p < 8; ++p) printf("%lld is pattern%d %08x\n%lld is kit%d %08x\n", f, p, sum_of(xpat[p], XPAT), f, p, sum_of(k[p], XKIT));
  printf("%lld is settings %08x\n%lld is now %d\n%lld is mutes %x\n", f, sum_of(xset, XSET), f, xnow, f, xmutes);
}
static struct { char s[64]; } todo[32];              // commands the Rytm does itself, at the next pass
static int ntodo;
static int x_midi(const uint8_t* m, int n) {         // 1: it was for these
  if (n == 1 || (m[0] & 0x80 && m[0] < 0xF0)) {
    printf("%lld box", (long long)frame);
    for (int i = 0; i < n; ++i) printf(" %02x", m[i]);
    printf("\n");
    if (m[0] == 0xFC) box_stop = 1;
    if (m[0] == 0xCD && m[1] < 8 && !rytm_deaf) {
      if (playing) xnext = m[1];
      else xnow = m[1];
      if (ntodo < 32) snprintf(todo[ntodo++].s, 64, "pattern %d %d", xnow, playing ? xnext : 127);
    }
    if ((m[0] & 0xF0) == 0xB0 && m[1] == 94 && (m[0] & 15) < 12) {
      int bit = 1 << (m[0] & 15);
      xmutes = m[2] ? xmutes | bit : xmutes & ~bit;
      if (ntodo < 32) snprintf(todo[ntodo++].s, 64, "05 %x %x", xmutes & 127, xmutes >> 7);
    }
    return 1;
  }
  if (n < 15 || m[0] != 0xF0 || m[1]) return 0;
  if (n == 15 && (m[6] == 0x68 || m[6] == 0x6A || m[6] == 0x6C || m[6] == 0x6D)) {
    if (!rytm_quiet && xanswers < 16) xq[xanswers].at = frame + rytm_late * 48, xq[xanswers++].id = m[6] - 0x10;
    return printf("%lld ask x%02x\n", (long long)frame, m[6]), 1;
  }
  int len;
  uint8_t* p = xbuf(m[6], &len);
  if (!p) return 0;
  if (n != len + 15) return printf("%lld bad dump x%02x %d\n", (long long)frame, m[6], n), 1;
  if (!rytm_deaf) {
    memcpy(p, m + 10, (size_t)len);
    if (m[6] == 0x58) renumber(p, ++xgiven);
  }
  if (rytm_garblekit && m[6] == 0x58) p[rytm_at] ^= (uint8_t)rytm_bits, --rytm_garblekit;
  if (rytm_garble) p[100] ^= 1, --rytm_garble;
  return printf("%lld set %02x %08x\n", (long long)frame, m[6], sum_of(m + 10, len)), 1;
}
static int box_midi(const void* d, int n) {
  const uint8_t* m = (const uint8_t*)d;
  if (rytm_refuse) return --rytm_refuse, -1;
  if (x_midi(m, n)) return 0;
  if (n > 6 && m[0] == 0xF0 && m[6] == 0x64) printf("%lld ask %d\n", (long long)frame, m[9]);
  else if (n == DUMP && m[0] == 0xF0 && m[6] == 0x54) printf("%lld write %d\n", (long long)frame, m[9]), take_dump(m);
  else printf("%lld bad box midi %d bytes\n", (long long)frame, n);
  if (n < 20 && m[6] == 0x64 && !rytm_quiet) later(rytm_late, m[9] & 7);
  return 0;
}
static void show_pattern(int p) {                      // its locks and velocities, and the sum of all else in it
  uint32_t rest = 0;
  for (int i = 0; i < REC; ++i) {
    int t = (i - 4) / 641, o = (i - 4) % 641;
    if (i >= SLOTS && i < SLOTS + 72 * 66) continue;
    if (i >= 4 && t < 13 && o >= 0xB0 && o < 0xF0) {
      if (pat[p][i] != 0xFF) printf("%lld vel %d %d %d\n", (long long)frame, t + 1, o - 0xB0 + 1, pat[p][i]);
    } else rest = rest * 31 + pat[p][i];
  }
  for (int s = 0; s < 72; ++s) {
    const uint8_t* q = pat[p] + SLOTS + s * 66;
    if (q[0] == 0xFF || q[0] == 0x80) continue;
    int fine = s < 71 && q[66] == 0x80;
    printf("%lld lock %d %d", (long long)frame, q[1] + 1, q[0] + 1);
    for (int i = 0; i < 64; ++i)
      if (q[2 + i] != 0xFF) fine ? printf(" %d:%d.%d", i + 1, q[2 + i], q[68 + i]) : printf(" %d:%d", i + 1, q[2 + i]);
    printf("\n");
  }
  printf("%lld rest %08x\n", (long long)frame, rest);
}
static void rytm_command(const char* s) {             // a case's `rytm ...`, without that word
  int p = 0, q = 0, v = 0, w = 0;
  char w1[16] = "";
  int o = 0, st;
  sscanf(s, "%15s %d%n", w1, &p, &o);
  if (!strcmp(w1, "state")) x_state();
  else if (!strcmp(w1, "global")) set_global(p);
  else if (!strcmp(w1, "own")) sscanf(s + o, "%d", &q), fill_x(xkit[p], XKIT, q), fill_x(xpat[p], XPAT, q + 1), xpat[p][0] = (uint8_t)p;
  else if (!strcmp(w1, "links")) sscanf(s + o, "%d", &q), xpat[p][0] = (uint8_t)q;
  else if (!strcmp(w1, "at")) xnow = p, snprintf(todo[ntodo++].s, 64, "pattern %d 127", p);
  else if (!strcmp(w1, "trigs"))                      // rytm trigs PATTERN TRACK STEP ...
    for (s += o, sscanf(s, "%d%n", &q, &o), s += o; sscanf(s, "%d%n", &st, &o) == 1; s += o)
      pat[p][4 + (q - 1) * 641 + ((st - 1) * 14 + 13) / 8] |= (uint8_t)(1 << (7 - ((st - 1) * 14 + 13) % 8));
  else if (!strcmp(w1, "vel")) sscanf(s + o, "%d %d %d", &q, &v, &w), pat[p][4 + (q - 1) * 641 + 0xB0 + v - 1] = (uint8_t)w, later(1, -1);
  else if (!strcmp(w1, "quiet")) rytm_quiet = p;
  else if (!strcmp(w1, "refuse")) rytm_refuse = p;
  else if (!strcmp(w1, "deaf")) rytm_deaf = p;
  else if (!strcmp(w1, "garble")) rytm_garble = p;
  else if (!strcmp(w1, "garblekit")) rytm_garblekit = p, sscanf(s + o, "%d %d", &rytm_at, &rytm_bits);
  else if (!strcmp(w1, "late")) rytm_late = p;
  else if (!strcmp(w1, "show")) show_pattern(p);
  else if (!strcmp(w1, "gives")) later(1, p);    // a dump nobody here asked for
}
