// SPDX-License-Identifier: GPL-3.0-or-later
// tests/play/run_play.c - runs the Play control service over a case, the way the expander runtime does: the runtime's
// own loader (expander-runtime runtime/exb_read.c, exb_load.c), a step a millisecond (48 frames), and this program's
// imports: a box that plays, records in memory, render instances that only write down what they are sent.
//   run_play PLAY.exb CASE > LOG
//   options: --block N (the box's block, default 12), --late N:US (step N of each hundred comes US microseconds late),
//   --slow US (each exb_now takes that long: a step runs out of time),
//   --time F (the steps' times to stderr, times F: how much slower the Pi is; the service's own clock runs with it and
//   sends are only counted), --over US (with --time: each step over that)
//   --card DIR (the card is that folder; without it every card job fails)
// CASE is described in README.md. LOG, a line an event, H the box frame the instance gets it at:
//   H on V NOTE VEL @T.K   a TRIG to instance K of track T (V the voice the track plays on), H off V NOTE @T.K a RELEASE,
//   H param V P VALUE @T.K a PARAM (0..127.99), H tell HEX a message to the mod, H log TEXT,
//   H midi usba|usbc STATUS D1 D2 a message for the USB MIDI ports, H ask N and H write N a pattern dump asked of the
//   Rytm and written to it, H box HEX a channel message or STOP for the Rytm, H set NAME SUM a working buffer written, H
//   job WHAT NAME CODE N a card job's end, after `rytm state` H is WHAT SUM, and after `rytm show N`: H lock T P STEP:VALUE[.FINE] ..., H vel T STEP V, H rest SUM
//   H shot NAME OPEN KEYS LEDS PAGELEDS PICTURE the SEQ page (check_page.py)
#define _GNU_SOURCE
#include <dirent.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>

#include "exb_load.h"
#include "plat.h"
#include "plat_math.h"

#define SYM(f) {#f, (void (*)(void))f},
static const struct plat_sym syms[] = {SYM(memcpy) SYM(memmove) SYM(memset) SYM(memcmp) SYM(strlen) PLAT_MATH_INSN(SYM) PLAT_MATH_LIBM(SYM)};
const struct plat_sym* plat_syms(uint32_t* n) { return *n = sizeof syms / sizeof *syms, syms; }
int plat_protect(void* base, uint64_t bytes, uint32_t mode) {
  int prot = (mode & PLAT_P_READ ? PROT_READ : 0) | (mode & PLAT_P_WRITE ? PROT_WRITE : 0) | (mode & PLAT_P_EXEC ? PROT_EXEC : 0);
  return mprotect(base, bytes, prot) ? -1 : 0;
}
int plat_guard_call(void (*fn)(void*), void* arg, uint64_t* pc) { (void)pc, fn(arg); return 0; }

// ---- the box and the runtime around the service
#define TRACKS 12
static int64_t frame, block = 12;
static int64_t next_frame(void) { return frame + block; }
static uint32_t slow;
static uint64_t us, us_extra;
static double pi;           // --time F: this machine is F times as fast as the Pi, and the service's clock runs so
static uint64_t started, sends;
static int vb[TRACKS], granted[TRACKS], box_param[TRACKS][16];
static int64_t last_at[TRACKS][8];
static struct exb_clock clk = {.lead = 386};
static struct exb_live live = {.kit = 0x3FFF, .pattern = 0x3FFF};
static int64_t wake_at = -1;
static struct { int scope, item, key, n; uint8_t* b; } recs[512];
static int nrecs, recs_ready = 1, recs_max = 512;
static int stamp_lead = -1;

static uint8_t *heap;
static uint64_t heap_left;
static void* my_alloc(size_t n) {
  uint64_t take = ((uint64_t)n + 15u) & ~(uint64_t)15u;
  if (take > heap_left) return 0;
  void* p = heap;
  return heap += take, heap_left -= take, p;
}
static int my_core(void) { return -1; }
static void my_log(const char* s) { printf("%lld log %s\n", (long long)frame, s); }
static int my_part(int req, int part, int* first, int* count) {
  if (part || req < 0 || req >= TRACKS || !granted[req]) return -1;
  return *first = 100 * req, *count = granted[req], 0;
}
static int my_send(int inst, int type, int a, int b, const void* data, int n, int delay) {
  (void)data, (void)n;
  int t = inst / 100, k = inst % 100;
  if (inst < 0 || t >= TRACKS || k >= granted[t] || delay < 0 || delay > 4096) return printf("%lld bad send %d %d %d\n", (long long)frame, inst, type, delay), -1;
  int64_t at = next_frame() + delay;
  if (at < last_at[t][k]) at = last_at[t][k];   // an instance's queue is in order
  last_at[t][k] = at;
  if (pi > 0) return ++sends, 0;
  int v = vb[t] & 7;
  if (type == EXB_EV_TRIG) printf("%lld on %d %d %d @%d.%d\n", (long long)at, v, a, b, t + 1, k);
  else if (type == EXB_EV_RELEASE) printf("%lld off %d %d @%d.%d\n", (long long)at, v, a, t + 1, k);
  else if (type == EXB_EV_PARAM) printf("%lld param %d %d %.4f @%d.%d\n", (long long)at, v, a, b / 128.0, t + 1, k);
  else return printf("%lld bad event %d\n", (long long)frame, type), -1;
  return 0;
}
// The runtime's locks: the value that plays, written down where it changes; a knob moved under one waits for its end
static int locked[TRACKS][8][16];   // the lock + 1, 0 none
static int my_lock(int inst, int index, int value, int delay) {
  int t = inst / 100, k = inst % 100;
  if (inst < 0 || t >= TRACKS || k >= granted[t] || index < 0 || index > 15 || value < EXB_UNLOCK || value > 16383)
    return printf("%lld bad lock %d %d %d\n", (long long)frame, inst, index, value), -1;
  int was = locked[t][k][index];
  locked[t][k][index] = value + 1;
  if (value == EXB_UNLOCK && !was) return 0;
  return my_send(inst, EXB_EV_PARAM, index, value == EXB_UNLOCK ? box_param[t][index] : value, 0, 0, delay);
}
// The box's keys, the OS's codes with the names its profile gives them (expander-core box/ar2/profile.toml): the code on
// the wire is the place in this list
static const struct { const char* name; int code; } keys[] = {
  {"T1", 0}, {"T2", 1}, {"T3", 2}, {"T4", 3}, {"T5", 4}, {"T6", 5}, {"T7", 6}, {"T8", 7}, {"T9", 8}, {"T10", 9}, {"T11", 10},
  {"T12", 11}, {"T13", 12}, {"T14", 13}, {"T15", 14}, {"T16", 15}, {"FX", 0x10}, {"MUTE", 0x11}, {"TRIG", 0x30}, {"SRC", 0x31},
  {"SMPL", 0x32}, {"FLTR", 0x33}, {"AMP", 0x34}, {"LFO", 0x35}, {"LEFT", 0x40}, {"RIGHT", 0x41}, {"UP", 0x42}, {"DOWN", 0x43},
  {"YES", 0x44}, {"NO", 0x45}, {"RECORD", 0x50}, {"PLAY", 0x51}, {"STOP", 0x52}, {"PUSH A", 0x70}, {"PUSH B", 0x71},
  {"PUSH C", 0x72}, {"PUSH D", 0x73}, {"PUSH E", 0x74}, {"PUSH F", 0x75}, {"PUSH G", 0x76}, {"PUSH H", 0x77}, {"PUSH LEVEL", 0x78},
  {"FUNC", 0x80}, {"SONG", 0x81}, {"CHAIN", 0x82}, {"PAGE", 0x84}};
#define KEYS (int)(sizeof keys / sizeof *keys)
static int page_open, page_asked = -1, page_dirty;     // the box's page
static uint8_t key_mask[16], canvas[64 * 16];
static char trig_leds[40], page_leds[12];
static struct { int track, param; char name[20]; } names[64];   // the services' names for parameters
static int nnames, sampler[TRACKS];
static int wire_of(int code) {
  for (int k = 0; k < KEYS; ++k)
    if (keys[k].code == code) return k;
  return -1;
}
static int key_taken(int code) { return key_mask[wire_of(code) >> 3] >> (wire_of(code) & 7) & 1; }
static int my_page(int open) { return page_asked = open, 0; }
static int my_dirty(void) { return page_dirty = 1, 0; }
static int my_keys(const uint8_t* m, int n, int encoders) {
  if (n < 0 || n > 16 || !encoders) return -1;
  return memset(key_mask, 0, sizeof key_mask), memcpy(key_mask, m, (size_t)n), 0;
}
static int my_info(int inst, int index, struct exb_param* out) {
  int t = inst / 100;
  if (inst < 0 || t >= TRACKS || inst % 100 >= granted[t] || index < 0 || index > 15) return -1;
  memset(out, 0, sizeof *out);
  snprintf(out->name, sizeof out->name, "P%d", index + 1);
  if (index == 11) snprintf(out->name, sizeof out->name, "%s", sampler[t] ? "PLAY" : "MOD");
  for (int k = 0; k < nnames; ++k)
    if (names[k].track == t && names[k].param == index) memcpy(out->name, names[k].name, sizeof out->name);
  return 0;
}
static int ports;
static int my_tell(const void* d, int n) {
  const uint8_t* m = d;
  char* leds = n > 2 && m[0] == 0x34 ? trig_leds : n > 2 && m[0] == 0x2F ? page_leds : 0;
  if (leds) *leds = 0;
  for (int k = m[0] == 0x34 ? 3 : 2; leds && (m[0] == 0x2F || m[2]) && k < n; ++k) leds += sprintf(leds, "%02x", m[k]);
  if (!ports && n && *(const uint8_t*)d == 0x4F) return -1;
  printf("%lld tell", (long long)frame);
  for (int k = 0; k < n; ++k) printf(" %02x", ((const uint8_t*)d)[k]);
  return printf("\n"), 0;
}
// MIDI out: 7E every USB-A device, 7F the computer. While `ports 0`, it and the Rytm's MIDI OUT (a tell of 4F) take nothing
static int ports = 1;
static int my_midi(int dst, int status, int d1, int d2) {
  if (!ports) return -1;
  if (dst != 0x7E && dst != 0x7F) return printf("%lld bad midi %d\n", (long long)frame, dst), -1;
  if (pi > 0) return ++sends, 0;
  return printf("%lld midi %s %02x %02x %02x\n", (long long)frame, dst == 0x7E ? "usba" : "usbc", status, d1, d2), 0;
}
// The Rytm's own OS, as far as FILL talks to it: eight patterns as stock dumps, answered and taken by number. It keeps its
// lock slots in an order of its own and says two DIRTYs for a dump it took, as upstream measured.
#define REC 13101
#define DUMP 14988
#define SLOTS 0x2091
static uint8_t pat[8][REC];
static struct { int64_t at; int n; } answers[32];   // to give: pattern n, or -1 a DIRTY
static int nanswers, rytm_quiet, rytm_refuse, rytm_deaf, rytm_garble, rytm_late = 10;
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
  const uint8_t *x = a, *y = b;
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
  memcpy(m, (const uint8_t[]){0xF0, 0, 0x20, 0x3C, 7, 0, (uint8_t)id, 1, 1, 0}, 10), memcpy(m + 10, p, (size_t)n);
  for (int i = 0; i < n; ++i) sum += p[i];
  n += 10;
  m[n] = sum >> 7 & 127, m[n + 1] = sum & 127, m[n + 2] = (uint8_t)((n - 5) >> 7), m[n + 3] = (n - 5) & 127, m[n + 4] = 0xF7;
  return n + 5;
}
static uint32_t sum_of(const uint8_t* p, int n) {
  uint32_t h = 2166136261u;
  for (int i = 0; i < n; ++i) h = (h ^ p[i]) * 16777619u;
  return h;
}
static void x_state(void) {
  long long f = (long long)frame;
  for (int p = 0; p < 8; ++p) printf("%lld is pattern%d %08x\n%lld is kit%d %08x\n", f, p, sum_of(xpat[p], XPAT), f, p, sum_of(xkit[p], XKIT));
  printf("%lld is settings %08x\n%lld is now %d\n%lld is mutes %x\n", f, sum_of(xset, XSET), f, xnow, f, xmutes);
}
static void msg(const uint8_t* d, int n);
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
  if (!rytm_deaf) memcpy(p, m + 10, (size_t)len);
  if (rytm_garble) p[100] ^= 1, --rytm_garble;
  return printf("%lld set %02x %08x\n", (long long)frame, m[6], sum_of(m + 10, len)), 1;
}
static uint64_t ns(void);
static int box_midi(const void* d, int n) {
  const uint8_t* m = d;
  if (rytm_refuse) return --rytm_refuse, -1;
  if (x_midi(m, n)) return 0;
  if (n > 6 && m[0] == 0xF0 && m[6] == 0x64) printf("%lld ask %d\n", (long long)frame, m[9]);
  else if (n == DUMP && m[0] == 0xF0 && m[6] == 0x54) printf("%lld write %d\n", (long long)frame, m[9]), take_dump(m);
  else printf("%lld bad box midi %d bytes\n", (long long)frame, n);
  if (n < 20 && m[6] == 0x64 && !rytm_quiet) later(rytm_late, m[9] & 7);
  return 0;
}
static int my_box_midi(const void* d, int n) {        // (what the Rytm does with it is not the step's time)
  uint64_t t = ns();
  int r = box_midi(d, n);
  return started += ns() - t, r;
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
static uint64_t ns(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
static uint64_t my_now(void) { return us + (pi > 0 ? (uint64_t)((double)(ns() - started) * pi / 1000) : (us_extra += slow)); }
static int my_wake(uint32_t after) { return wake_at = (int64_t)(us + after), 0; }
static void my_clock(struct exb_clock* c) { *c = clk; }
static int my_live(struct exb_live* l) { return *l = live, 0; }
static int my_value(int inst, int p) { return inst / 100 < TRACKS && p < 16 ? box_param[inst / 100][p] : -1; }
static int my_profile(int tag, int index, void* buf, int cap) {
  if (tag == 0x07) {
    uint8_t b[24] = {(uint8_t)index};
    if (index < 0 || index >= KEYS) return -1;
    int n = 1 + (int)strlen(keys[index].name);
    memcpy(b + 1, keys[index].name, (size_t)n - 1);
    return memcpy(buf, b, (size_t)(n < cap ? n : cap)), n;
  }
  if (tag != 0x0A || index || stamp_lead < 0 || cap < 4) return -1;
  uint8_t b[4] = {32, 0, (uint8_t)stamp_lead, (uint8_t)(stamp_lead >> 8)};
  return memcpy(buf, b, 4), 4;
}
static int my_get(int scope, int item, int key, void* buf, int cap) {
  if (!recs_ready) return -2;
  for (int i = 0; i < nrecs; ++i)
    if (recs[i].scope == scope && recs[i].item == item && recs[i].key == key && recs[i].b)
      return memcpy(buf, recs[i].b, (size_t)(recs[i].n < cap ? recs[i].n : cap)), recs[i].n;
  return -1;
}
static int my_put(int scope, int item, int key, const void* d, int n) {
  if (!recs_ready || n > 16383) return -1;
  int i = 0;
  while (i < nrecs && !(recs[i].scope == scope && recs[i].item == item && recs[i].key == key)) ++i;
  if (i >= recs_max) return -1;
  if (i == nrecs) ++nrecs;
  free(recs[i].b);
  recs[i].scope = scope, recs[i].item = item, recs[i].key = key, recs[i].n = n;
  recs[i].b = memcpy(malloc((size_t)n + 1), d, (size_t)n);
  return printf("%lld put %d %d %x %d\n", (long long)frame, scope, item, key, n), 0;
}
static int my_get0(int scope, int key, void* buf, int cap) { return my_get(scope, 0, key, buf, cap); }
static int my_put0(int scope, int key, const void* d, int n) { return my_put(scope, 0, key, d, n); }

// ---- the card: a folder; a job at a time, done card_ms after its turn came. The service's memory is touched only then
static const char* card;
static int card_ms = 3, card_fail, card_cut = -1;
enum { J_LIST = 10, J_READ, J_WRITE, J_APPEND };
static struct job { int h, what, n; char a[140], b[140]; uint64_t at; void* mem; } jobs[8];
static int njobs, job_h;
static int64_t job_due;
static int job_add(int what, const char* a, const char* b, uint64_t at, void* mem, int n) {
  if (njobs == 8 || !a || strlen(a) > 99 || strstr(a, "..") || (a[0] == '/' && what == J_APPEND)) return -1;
  struct job* j = &jobs[njobs++];
  memset(j, 0, sizeof *j);
  j->h = ++job_h, j->what = what, j->n = n, j->at = at, j->mem = mem;
  snprintf(j->a, sizeof j->a, "%s", a), snprintf(j->b, sizeof j->b, "%s", b ? b : "");
  if (njobs == 1) job_due = frame + card_ms * 48;
  return j->h;
}
static int my_job(int what, const char* a, const char* b) { return job_add(what, a, b, 0, 0, 0); }
static int my_list(const char* a, uint32_t from, struct exb_file* o, int max) { return job_add(J_LIST, a, 0, from, o, max); }
static int my_read(const char* a, uint64_t from, void* o, int n) { return job_add(J_READ, a, 0, from, o, n); }
static int my_write(const char* a, const void* d, int n) { return job_add(J_WRITE, a, 0, 0, (void*)(uintptr_t)d, n); }
static int my_append(const char* a, const void* d, int n) { return n > 0 ? job_add(J_APPEND, a, 0, 0, (void*)(uintptr_t)d, n) : -1; }
static int my_web_folder(const char* f, int up, int down) { return printf("%lld web %s %d %d\n", (long long)frame, f, up, down), 0; }
static int by_name(const void* a, const void* b) { return strcmp(((const struct exb_file*)a)->name, ((const struct exb_file*)b)->name); }
static int job_run(struct job* j, int* n) {
  char a[400], b[400];
  struct stat st;
  *n = 0;
  if (!card || card_fail > 0) return card_fail -= card_fail > 0, EXB_DONE_FAILED;
  snprintf(a, sizeof a, "%s/%s", card, j->a), snprintf(b, sizeof b, "%s/%s", card, j->b);
  if (j->what == J_WRITE || j->what == J_APPEND || j->what == EXB_JOB_MOVE) {
    char* p = j->what == EXB_JOB_MOVE ? b : a;
    for (char* s = p + strlen(card) + 1; (s = strchr(s, '/')); ++s) *s = 0, mkdir(p, 0777), *s = '/';
  }
  if (j->what == EXB_JOB_DELETE) return remove(a) ? EXB_DONE_ABSENT : EXB_DONE_OK;
  if (j->what == EXB_JOB_MOVE) return stat(a, &st) ? EXB_DONE_ABSENT : !stat(b, &st) ? EXB_DONE_EXISTS : rename(a, b) ? EXB_DONE_FAILED : EXB_DONE_OK;
  if (j->what == J_LIST) {
    static struct exb_file all[512];
    DIR* d = opendir(a);
    if (!d) return EXB_DONE_ABSENT;
    int k = 0;
    for (struct dirent* e; (e = readdir(d)) && k < 512;) {
      if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
      snprintf(all[k].name, sizeof all[k].name, "%s", e->d_name);
      all[k++].dir = e->d_type == DT_DIR;
    }
    closedir(d);
    qsort(all, (size_t)k, sizeof *all, by_name);
    for (int i = (int)j->at; i < k && *n < j->n; ++i) all[i].at = (uint32_t)i, ((struct exb_file*)j->mem)[(*n)++] = all[i];
    return EXB_DONE_OK;
  }
  FILE* f = fopen(a, j->what == J_READ ? "rb" : j->what == J_WRITE ? "wb" : "ab");
  if (!f) return EXB_DONE_ABSENT;
  if (j->what == J_READ) fseek(f, (long)j->at, SEEK_SET), *n = (int)fread(j->mem, 1, (size_t)j->n, f);
  else *n = (int)fwrite(j->mem, 1, (size_t)(card_cut >= 0 && card_cut < j->n ? card_cut : j->n), f);
  fclose(f);
  if (card_cut >= 0 && j->what == J_APPEND && *n < j->n) printf("%lld power cut\n", (long long)frame), fflush(stdout), exit(0);
  return EXB_DONE_OK;
}

static exb_fn find(void* ctx, uint32_t hash, const struct rt_exb_name* name) {
  (void)ctx;
  static const struct { const char* n; exb_fn f; } own[] = {
    {"exb_alloc", (exb_fn)my_alloc}, {"exb_core", (exb_fn)my_core}, {"exb_log", (exb_fn)my_log}, {"exb_part", (exb_fn)my_part},
    {"exb_send", (exb_fn)my_send}, {"exb_lock", (exb_fn)my_lock}, {"exb_tell", (exb_fn)my_tell}, {"exb_midi_out", (exb_fn)my_midi},
    {"exb_box_midi", (exb_fn)my_box_midi}, {"exb_now", (exb_fn)my_now}, {"exb_wake", (exb_fn)my_wake},
    {"exb_clock", (exb_fn)my_clock}, {"exb_live", (exb_fn)my_live}, {"exb_param_value", (exb_fn)my_value},
    {"exb_param_info", (exb_fn)my_info}, {"exb_page", (exb_fn)my_page}, {"exb_page_dirty", (exb_fn)my_dirty}, {"exb_keys", (exb_fn)my_keys},
    {"exb_profile", (exb_fn)my_profile}, {"exb_rec_get", (exb_fn)my_get0}, {"exb_rec_put", (exb_fn)my_put0},
    {"exb_job", (exb_fn)my_job}, {"exb_file_list", (exb_fn)my_list}, {"exb_file_read", (exb_fn)my_read},
    {"exb_file_write", (exb_fn)my_write}, {"exb_file_append", (exb_fn)my_append}, {"exb_web_folder", (exb_fn)my_web_folder},
    {"exb_rec_item_get", (exb_fn)my_get}, {"exb_rec_item_put", (exb_fn)my_put}};
  for (size_t i = 0; i < sizeof own / sizeof *own; ++i)
    if (exb_hash(own[i].n) == hash) return own[i].f;
  exb_fn f = exb_plat_find(hash);
  if (!f) fprintf(stderr, "run_play: no import %s\n", name ? name->name : "?");
  return f;
}

// ---- this step's events
static struct exb_event ev[8192];
static uint8_t ev_bytes[8192][256], ev_dump[8][DUMP];
static uint32_t nev;
static struct exb_event* event(int type, uint32_t a, uint32_t b) {
  if (nev >= 8192) fprintf(stderr, "run_play: too many events\n"), exit(1);
  struct exb_event* e = &ev[nev++];
  memset(e, 0, sizeof *e);
  return e->type = (uint16_t)type, e->a = (uint16_t)a, e->b = b, e;
}
static void msg(const uint8_t* d, int n) {
  uint8_t* b = ev_bytes[nev];
  struct exb_event* e = event(EXB_EV_MSG, 0x3FFF, 0);
  memcpy(b, d, (size_t)n), e->data = b, e->n = (uint32_t)n;
}
static int item_of(int pattern) { return pattern == 127 ? 0x3FFF : 1000 + pattern; }

static int by_time(const void* a, const void* b) { return *(const uint32_t*)a < *(const uint32_t*)b ? -1 : 1; }

int main(int argc, char** argv) {
  const char *exb = 0, *path = 0;
  int late_n = -1;
  uint32_t over = 0;
  unsigned late_us = 0;
  for (int i = 1; i < argc; ++i) {
    if (!strcmp(argv[i], "--block") && i + 1 < argc) block = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--slow") && i + 1 < argc) slow = (uint32_t)atoi(argv[++i]);
    else if (!strcmp(argv[i], "--late") && i + 1 < argc) sscanf(argv[++i], "%d:%u", &late_n, &late_us);
    else if (!strcmp(argv[i], "--time") && i + 1 < argc) pi = atof(argv[++i]);
    else if (!strcmp(argv[i], "--over") && i + 1 < argc) over = (uint32_t)(atof(argv[++i]) * 1000);
    else if (!strcmp(argv[i], "--card") && i + 1 < argc) card = argv[++i];
    else if (!exb) exb = argv[i];
    else path = argv[i];
  }
  FILE* f = exb ? fopen(exb, "rb") : 0;
  FILE* cf = path ? fopen(path, "r") : 0;
  if (!f || !cf) return fprintf(stderr, "run_play PLAY.exb CASE [--block N] [--late N:US] [--slow US] [--time F [--over US]]\n"), 2;
  static uint8_t file[1 << 20];
  uint32_t n = (uint32_t)fread(file, 1, sizeof file, f), detail = 0;
  struct rt_exb x;
  int r = rt_exb_read(file, n, EXB_IF, 0xFFFFFFFFu, &x, &detail);
  if (r) return fprintf(stderr, "run_play: rt_exb_read %d detail %u\n", r, detail), 1;
  uint32_t page = 65536;
  uint64_t bytes = exb_load_bytes(&x, page), pc;
  uint8_t* mem = mmap(0, bytes + page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  mem = (uint8_t*)(((uintptr_t)mem + page - 1) & ~(uintptr_t)(page - 1));
  struct exb_resolver res = {0, find};
  struct exb_copy c;
  if ((r = exb_place(&x, mem, page, &res, &c, &detail))) return fprintf(stderr, "run_play: exb_place %d detail %u\n", r, detail), 1;
  if ((r = exb_start(&c, &pc)) || !c.control) return fprintf(stderr, "run_play: exb_start %d, or no control blob\n", r), 1;

  // the case
  static struct { int64_t at; char s[700]; } cmds[16384];
  int ncmds = 0, len = 16, speed = 2;
  int on_midi = 0;             // the tracks on the MIDI machine
  int64_t frames = 480000;
  double bpm = 125, period = 5760;
  for (int t = 0; t < TRACKS; ++t) {
    vb[t] = 0x7F;
    for (int k = 0; k < 16; ++k) box_param[t][k] = 64 * 128;
  }
  char l[800];
  long long last = 0;
  while (fgets(l, sizeof l, cf)) {
    l[strcspn(l, "#\r\n")] = 0;
    long long at;
    int k = 0, t, v;
    if (sscanf(l, "frames %lld", &at) == 1) frames = at;
    else if (sscanf(l, "bpm %lf", &bpm) == 1) period = 48000 * 60 / bpm / 4;
    else if (sscanf(l, "machine %d %i", &t, &v) == 2) vb[t - 1] = v, granted[t - 1] = 8, sampler[t - 1] = strstr(l, "sampler") != 0;
    else if (sscanf(l, "midi %d %d", &t, &v) == 2) vb[t - 1] = v, on_midi |= 1 << (t - 1);
    else if (sscanf(l, "name %d %d %19s", &t, &v, names[nnames].name) == 3) names[nnames].track = t - 1, names[nnames++].param = v - 1;
    else if (sscanf(l, "voices %d %d", &t, &v) == 2) granted[t - 1] = v;
    else if (sscanf(l, "scale %d %d", &t, &v) == 2) len = t, speed = v;
    else if (sscanf(l, "stamplead %d", &t) == 1) stamp_lead = t;
    else if (sscanf(l, "room %d", &t) == 1) recs_max = t;
    else if (sscanf(l, "%lld %n", &at, &k) == 1 && k && ncmds < 16384) cmds[ncmds].at = last = l[0] == '+' ? last + at : at, snprintf(cmds[ncmds++].s, 700, "%s", l + k);
  }
  clk.tempo = (uint32_t)(bpm * 10 + 0.5);
  uint8_t* imem = mmap(0, x.h.inst_bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_POPULATE, -1, 0);
  heap = imem, heap_left = x.h.inst_bytes;
  struct exb_make m = {.blob_if = EXB_IF, .rate = 48000, .frames_max = (uint32_t)block, .step_us = 100, .count = 1, .mem = imem, .mem_bytes = x.h.inst_bytes};
  void* inst = c.control->make(&m);
  if (!inst) return fprintf(stderr, "run_play: make refused\n"), 1;
  heap_left = 0;

  set_up_patterns();
  for (int p = 0; p < 8; ++p) fill_x(xkit[p], XKIT, p), fill_x(xpat[p], XPAT, 40 + p), xpat[p][0] = (uint8_t)p;
  fill_x(xset, XSET, 90), set_global(1);
  static uint8_t fx[37];
  uint8_t b[256] = {0x33, 1};
  for (int t = 0; t < TRACKS; ++t) b[2 + t] = (uint8_t)vb[t];
  b[14] = (uint8_t)(on_midi >> 7), b[15] = on_midi & 127;
  msg(b, on_midi ? 16 : 14);
  live.pattern = (uint16_t)item_of(0);
  event(EXB_EV_PROJECT, 0, 0);
  int at = 0, steps = 0, playing_was = 0;
  (void)playing_was;
  int64_t k16 = 0, t0 = 0, base = 0;   // the sixteenth since the start, the start's frame, the pattern's first sixteenth
  uint32_t* took = malloc(sizeof *took * (size_t)(frames / 48 + 2));
  int64_t held_until = -1;
  int func = 0;
  for (int pass = 0; frame < frames; ++pass, frame += 48) {
    us = 1000000 + (uint64_t)frame * 125 / 6, us_extra = 0;
    if (page_asked >= 0) {
      if (page_asked != page_open) event(EXB_EV_PAGE, 0, (uint32_t)(page_open = page_asked));
      page_asked = -1;
    }
    // draw(), between the steps (the runtime runs it beside them)
    if (page_dirty && page_open && c.control->draw) {
      struct exb_canvas cv = {128, 64, 16, EXB_PIX_BITS(1), canvas};
      page_dirty = 0, c.control->draw(inst, &cv);
    }
    char own[64];
    if (box_stop) {
      box_stop = 0;
      if (ntodo < 32) snprintf(todo[ntodo++].s, 64, "stop");
    }
    for (int nt = 0; nt < ntodo || (at < ncmds && cmds[at].at <= frame);) {
      char* s;
      if (nt < ntodo) {
        s = strcpy(own, todo[nt++].s);
        if (nt == ntodo) nt = ntodo = 0;
      } else {
        s = cmds[at++].s;
      }
      int p = 0, q = 0, v = 0, w = 0;
      if (!strncmp(s, "edit ", 5)) {
        b[0] = 0x60, b[1] = 1;
        int z = (int)strlen(s + 5);
        memcpy(b + 2, s + 5, (size_t)z), msg(b, 2 + z);
      } else if (!strncmp(s, "play", 4)) {
        if (!playing && s[4] != ' ') k16 = base = 0, ++clk.starts;   // ("play 1": continue)
        t0 = cmds[at - 1].at - (int64_t)(k16 * period), playing = 1, clk.state = EXB_PLAY;
        event(EXB_EV_CLOCK, 0, 0);
      } else if (!strcmp(s, "stop") || !strcmp(s, "pause")) {
        playing = 0, clk.state = s[0] == 's' ? EXB_STOP : EXB_PAUSE;
        event(EXB_EV_CLOCK, 0, 0);
      } else if (sscanf(s, "page %d", &p) == 1) {
        uint8_t d[] = {0x30, 1, (uint8_t)(0x0F + p), 1, 0};
        if (p) msg(d, sizeof d);
        else page_asked = 0;
      } else if (sscanf(s, "select %d", &p) == 1) {
        uint8_t d[] = {0x49, 1, 2, (uint8_t)(p - 1)};
        msg(d, sizeof d);
      } else if (!strncmp(s, "key ", 4) || !strncmp(s, "tap ", 4)) {
        q = 1, sscanf(s + 4, "%x %d", (unsigned*)&p, &q);
        for (; q >= 0; q = s[0] == 't' && q ? 0 : -1) {
          if (p == 0x80) func = q;
          uint8_t d[] = {0x31, 1, (uint8_t)(p >> 7), p & 127, (uint8_t)q};
          if (page_open) event(EXB_EV_KEY, (uint32_t)wire_of(p), (uint32_t)q);
          else msg(d, sizeof d);
        }
      } else if (sscanf(s, "turn %d %d", &p, &q) == 2) {
        uint8_t d[] = {0x32, 1, (uint8_t)p, (uint8_t)(q + 64), (uint8_t)func};
        if (page_open) event(EXB_EV_ENCODER, (uint32_t)p, (uint32_t)q);
        else msg(d, sizeof d);
      } else if (!strncmp(s, "shot ", 5)) {
        printf("%lld shot %s %d %d%d%d%d %s- %s- ", (long long)frame, s + 5, page_open, key_taken(0), key_taken(0x44), key_taken(0x42), key_taken(0x78), trig_leds, page_leds);
        for (size_t k = 0; k < sizeof canvas; ++k) printf("%02x", canvas[k]);
        printf("\n");
      } else if (sscanf(s, "pattern %d %d", &p, &q) == 2) {
        int i = item_of(p), j = item_of(q);
        if (live.pattern != i) live.pattern = (uint16_t)i, event(EXB_EV_LIVE, 0, 0);
        uint8_t d[] = {0x2D, 1, 2, (uint8_t)p, (uint8_t)q, (uint8_t)(i >> 7), i & 127, (uint8_t)(j >> 7), j & 127};
        msg(d, sizeof d);
      } else if (sscanf(s, "switch %d", &p) == 1) {
        int i = item_of(p);
        uint8_t d[] = {0x2D, 1, 3, (uint8_t)p, (uint8_t)(i >> 7), i & 127, 0, 0};
        live.pattern = (uint16_t)i, msg(d, sizeof d), event(EXB_EV_LIVE, 0, 0);
        base = k16, xnow = p & 7, xnext = -1;
      } else if (sscanf(s, "master %d", &p) == 1) {
        uint8_t d[] = {0x2D, 1, 4, 127, len & 127, (uint8_t)(len >> 7), (uint8_t)speed, 0, p & 127, (uint8_t)(p >> 7)};
        msg(d, sizeof d);
      } else if (sscanf(s, "trig %d %d %d %d", &p, &q, &v, &w) == 4) {
        uint8_t d[] = {4, 1, (uint8_t)(p - 1), (uint8_t)q, (uint8_t)v, (uint8_t)w};
        msg(d, sizeof d);
      } else if (sscanf(s, "trigoff %d", &p) == 1) {
        uint8_t d[] = {0x11, 1, (uint8_t)(p - 1)};
        msg(d, sizeof d);
      } else if (sscanf(s, "note %d %d %d", &p, &q, &v) == 3) {
        uint8_t d[] = {0x10, 1, (uint8_t)(p - 1), (uint8_t)q, (uint8_t)v};
        msg(d, sizeof d);
      } else if (sscanf(s, "knob %d %d %d", &p, &q, &v) == 3) {
        box_param[p - 1][q - 1] = v * 128;
      } else if (sscanf(s, "grant %d %d", &p, &q) == 2) {
        memset(locked[p - 1], 0, sizeof locked[0]), granted[p - 1] = q, event(EXB_EV_GRANT, 0, (uint32_t)q);
      } else if (!strcmp(s, "hello")) {
        uint8_t d[] = {0x35, 1};
        msg(d, 2);
      } else if (!strcmp(s, "reset")) {
        event(EXB_EV_RESET, 0, 0);
      } else if (!strcmp(s, "project")) {
        event(EXB_EV_PROJECT, 0, 0);
      } else if (sscanf(s, "records %d", &p) == 1) {
        if ((recs_ready = p)) event(EXB_EV_PROJECT, 0, 0);
      } else if (sscanf(s, "lead %d", &p) == 1) {
        clk.lead = (uint32_t)p, event(EXB_EV_CLOCK, 0, 0);
      } else if (sscanf(s, "ports %d", &p) == 1) {
        ports = p;
      } else if (!strncmp(s, "rytm ", 5)) {
        char w1[16] = "";
        int o = 0, st;
        sscanf(s + 5, "%15s %d%n", w1, &p, &o);
        if (!strcmp(w1, "state")) x_state();
        else if (!strcmp(w1, "global")) set_global(p);
        else if (!strcmp(w1, "own")) sscanf(s + 5 + o, "%d", &q), fill_x(xkit[p], XKIT, q), fill_x(xpat[p], XPAT, q + 1), xpat[p][0] = (uint8_t)p;
        else if (!strcmp(w1, "links")) sscanf(s + 5 + o, "%d", &q), xpat[p][0] = (uint8_t)q;
        else if (!strcmp(w1, "at")) xnow = p, snprintf(todo[ntodo++].s, 64, "pattern %d 127", p);
        else if (!strcmp(w1, "trigs"))                      // rytm trigs PATTERN TRACK STEP ...
          for (s += 5 + o, sscanf(s, "%d%n", &q, &o), s += o; sscanf(s, "%d%n", &st, &o) == 1; s += o)
            pat[p][4 + (q - 1) * 641 + ((st - 1) * 14 + 13) / 8] |= (uint8_t)(1 << (7 - ((st - 1) * 14 + 13) % 8));
        else if (!strcmp(w1, "vel")) sscanf(s + 5 + o, "%d %d %d", &q, &v, &w), pat[p][4 + (q - 1) * 641 + 0xB0 + v - 1] = (uint8_t)w, later(1, -1);
        else if (!strcmp(w1, "quiet")) rytm_quiet = p;
        else if (!strcmp(w1, "refuse")) rytm_refuse = p;
        else if (!strcmp(w1, "deaf")) rytm_deaf = p;
        else if (!strcmp(w1, "garble")) rytm_garble = p;
        else if (!strcmp(w1, "late")) rytm_late = p;
        else if (!strcmp(w1, "show")) show_pattern(p);
        else if (!strcmp(w1, "gives")) later(1, p);    // a dump nobody here asked for
      } else if (sscanf(s, "midi %x %d %d", &p, &q, &v) >= 2) {   // the Rytm's own, by the mod's note route
        if (strncmp(s, "midi", 4)) continue;
        event(EXB_EV_MIDI, 0, (uint32_t)p | (uint32_t)q << 8 | (uint32_t)v << 16 | 0x7Du << 24);
      } else if (sscanf(s, "nrpn %d %d %d %d", &p, &q, &v, &w) == 4) {
        const int m[4][2] = {{99, q}, {98, v}, {6, w >> 7}, {38, w & 127}};
        for (int i = 0; i < 4; ++i) event(EXB_EV_MIDI, 0, (uint32_t)(0xB0 | (p - 1)) | (uint32_t)m[i][0] << 8 | (uint32_t)m[i][1] << 16 | 0x7Du << 24);
      } else if (!strncmp(s, "name ", 5)) {
        uint8_t d[64] = {0x64, 1, 1};
        int z = (int)strlen(s + 5);
        memcpy(d + 3, s + 5, (size_t)z), msg(d, 3 + z);
      } else if (sscanf(s, "fx %d %d", &p, &q) == 2) {
        uint8_t d[40] = {0x64, 1, 2};
        fx[p] = (uint8_t)q, memcpy(d + 3, fx, 37), msg(d, 40);
      } else if (!strncmp(s, "card ", 5)) {
        if (sscanf(s, "card late %d", &p) == 1) card_ms = p;
        else if (sscanf(s, "card fail %d", &p) == 1) card_fail = p;
        else if (sscanf(s, "card cut %d", &p) == 1) card_cut = p;
      } else {                 // a message's bytes: a 2D's, or after `raw` all of them
        uint8_t d[256] = {0x2D, 1};
        int z = 2, o = 0;
        if (!strncmp(s, "raw ", 4)) s += 4, z = 0;
        for (unsigned h; z < 256 && sscanf(s, "%x%n", &h, &o) == 1; s += o) d[z++] = (uint8_t)h;
        if (d[0] == 0x2D && d[2] == 5) xmutes = (d[3] | d[4] << 7) & 0xFFF;
        msg(d, z);
      }
    }
    for (int i = 0, k = 0; i < nanswers;) {
      if (answers[i].at > frame) { ++i; continue; }
      if (answers[i].n < 0) {
        msg((const uint8_t[]){0x2D, 1, 11, 0}, 4);
      } else if (k < 8) {
        dump_of(answers[i].n, ev_dump[k]);
        struct exb_event* e = event(EXB_EV_BOX_SYSEX, 0, 0);
        e->data = ev_dump[k++], e->n = DUMP;
      }
      memmove(answers + i, answers + i + 1, (size_t)(--nanswers - i) * sizeof *answers);
    }
    for (int i = 0; i < xanswers;) {
      static uint8_t x[16][XPAT + 15];
      static int xi;
      if (xq[i].at > frame) { ++i; continue; }
      xi = (xi + 1) & 15;
      int z = x_dump(xq[i].id, x[xi]);
      struct exb_event* e = event(EXB_EV_BOX_SYSEX, 0, 0);
      e->data = x[xi], e->n = (uint32_t)z;
      memmove(xq + i, xq + i + 1, (size_t)(--xanswers - i) * sizeof *xq);
    }
    if (njobs && frame >= job_due) {
      static const char* const names[] = {"list", "read", "write", "append"};
      int z, code = job_run(&jobs[0], &z);
      printf("%lld job %s %s %d %d\n", (long long)frame, jobs[0].what >= J_LIST ? names[jobs[0].what - J_LIST] : jobs[0].what == EXB_JOB_MOVE ? "move" : "delete",
             jobs[0].a, code, z);
      event(EXB_EV_DONE, (uint32_t)jobs[0].h, (uint32_t)code)->n = (uint32_t)z;
      memmove(jobs, jobs + 1, (size_t)--njobs * sizeof *jobs);
      job_due = frame + card_ms * 48;
    }
    // a clock mark each sixteenth
    int64_t tf = t0 + (int64_t)((double)k16 * period + 0.5);
    if (playing && tf <= frame) {
      clk.step = (uint32_t)k16++, clk.step_frame = (uint64_t)(tf + (stamp_lead > 0 ? stamp_lead : 0));
      event(EXB_EV_CLOCK, 0, 0);
      if (xnext >= 0 && (k16 - 1 - base) % 16 == 0) snprintf(todo[ntodo++].s, 64, "switch %d", xnext), base = k16 - 1;
    }
    if (late_n >= 0 && pass % 100 == late_n) held_until = frame + late_us * 6 / 125;
    if (frame < held_until) continue;                                    // the control core is busy: no step yet
    int woken = wake_at >= 0 && (uint64_t)wake_at <= us;
    if (woken) wake_at = -1, event(EXB_EV_WAKE, 0, 0);
    if (!nev) continue;
    struct exb_step s = {.n_events = nev, .events = ev, .now_us = us, .frame = (uint64_t)frame};
    started = ns();
    c.control->step(inst, &s);
    took[steps++] = (uint32_t)((double)(ns() - started) * (pi > 0 ? pi : 1));
    if (over && took[steps - 1] > over) fprintf(stderr, "%lld: %u events, %.1f us\n", (long long)frame, s.n_events, took[steps - 1] / 1000.0);
    nev = 0;
  }
  (void)base;
  if (pi > 0) {
    uint64_t sum = 0;
    for (int i = 0; i < steps; ++i) sum += took[i];
    qsort(took, (size_t)steps, sizeof *took, by_time);
    fprintf(stderr, "%d steps, %llu events sent; mean %.1f, 99 %% under %.1f, 99.9 %% under %.1f, worst %.1f us\n", steps, (unsigned long long)sends, (double)sum / steps / 1000,
            took[steps * 99 / 100] / 1000.0, took[(int)(steps * 0.999)] / 1000.0, took[steps - 1] / 1000.0);
  }
  return 0;
}
