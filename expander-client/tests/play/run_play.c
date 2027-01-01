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
//   run_play --keys: the keys' names and upstream's codes, a line each (check_page.py)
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
#include "rytm_pattern.h"
#include "views.h"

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
// Library (../../services/library/library_svc.cpp) as far as FILL's page asks it: the three POOL lists' rows, the template's
// and the case's, the JUNO and FM presets (lists 3 and 4), and the presets of the plugin in U1
#define LIBRARY 14
static struct { uint8_t type; char name[40]; } rows[5][1024];
static char upreset[16][14];                // ... and how many
static int nupreset;
static int library;                          // the case has rows
static struct { uint8_t b[240]; int n; } said[8];   // its messages, for the next step
static int nsaid;
static void set_row(int l, int c, int type, const char* name) {
  rows[l][c].type = (uint8_t)type, snprintf(rows[l][c].name, sizeof rows[l][c].name, "%s", name);
}
static void set_up_rows(void) {
  static const char* const smp[12] = {"IN", "MAIN", "BD", "SD", "RS-CP", "BT", "LT", "MT-HT", "CH-OH", "CY-CB", "PAD", "BELLS"};
  static const char* const wt[6] = {"BASIC", "PWM", "VOCAL", "ORGAN", "FM", "SYNC"};
  for (int k = 0; k < 6; ++k) set_row(1, 1 + k, 4, wt[k]);
  for (int k = 0; k < 12; ++k) set_row(0, 7 * 128 + 1 + k, k < 10 ? 3 : 4, smp[k]);
}
static int row_code(const char* s) { return (s[0] - 'A') * 128 + atoi(s + 1); }   // "A001"
static int list_of(const char* s) { return s[0] == 's' ? 0 : s[0] == 'w' ? 1 : s[0] == 'j' ? 3 : s[0] == 'f' ? 4 : 2; }
static void ask_library(const uint8_t* d, int n) {
  if (n >= 2 && d[0] == 'K') return;                            // (library_link.h: SONG's place, and the keyboards' keys)
  if (n == 4 && d[0] == 'U' && d[1] == 'Q' && nsaid < 8) {
    uint8_t* m = said[nsaid].b;
    int k = 7, e = d[3], all = d[2] ? 0 : nupreset;
    memcpy(m, "UF", 2), m[2] = d[2], m[3] = 1, m[4] = (uint8_t)all, m[5] = d[3], m[6] = 0;
    for (; e < all && m[6] < 2; ++e, ++m[6]) m[k] = (uint8_t)strlen(upreset[e]), memcpy(m + k + 1, upreset[e], m[k]), k += 1 + m[k];
    said[nsaid++].n = k;
    return;
  }
  if (n != 5 || d[0] != 'P' || d[1] != 'N' || d[2] > 4 || nsaid == 8) { printf("%lld bad message to Library\n", (long long)frame); return; }
  int c = d[3] | d[4] << 7, k = 7;
  uint8_t* m = said[nsaid].b;
  memcpy(m, d, 5);
  for (; c < 1024; ++c) {
    int z = (int)strlen(rows[d[2]][c].name);
    if (!rows[d[2]][c].type) continue;
    if (k + 4 + z > 240) break;
    m[k] = c & 127, m[k + 1] = (uint8_t)(c >> 7), m[k + 2] = rows[d[2]][c].type, m[k + 3] = (uint8_t)z;
    memcpy(m + k + 4, rows[d[2]][c].name, (size_t)z), k += 4 + z;
  }
  if (c == 1024) c = 0x3FFF;
  m[5] = c & 127, m[6] = (uint8_t)(c >> 7), said[nsaid++].n = k;
}
// Display (../../services/display) as far as Play sees it: its request's handle, the pieces of the views it is sent put together
// (../../services/common/display_feed.h), what its pages want and the lines their keys make
#define DISPLAY 15
enum { FEED_SEQ = 2, FEED_PATTERN = 3, FEED_VOICE = 4, FEED_SONG = 14 };
// Modulation (../../services/modulation) as far as Play sees it: its request's handle, and what it is told (common/midi_mod.h)
#define MODULATION 13
static int modulation;                       // the case has one
static int display;                          // the case has one
static sidecar_seq_view_t seq_view[2];       // as it comes in, and as shown
static sidecar_song_view_t song_view[2];
static struct { rytm_pattern_t pat; int index; char project[24], kit[24], where[48]; int stale; } pat_view[2];   // dpy::Pattern
static int play_head = -1, step_sent, step_most;   // ...; the bytes of this step, the most of one
static int to_display(const uint8_t* m, int n) {
  step_sent += n;
  if (step_sent > step_most) step_most = step_sent;
  if (n == 6 && m[0] == 0x71) return memcpy(&play_head, m + 2, 4), 0;
  const int at = m[4] | m[5] << 8, song = m[2] == FEED_SONG, own = m[2] == FEED_PATTERN;
  const int size = (int)(song ? sizeof *song_view : own ? sizeof *pat_view : sizeof *seq_view);
  uint8_t* to = song ? (uint8_t*)&song_view[0] : own ? (uint8_t*)&pat_view[0] : (uint8_t*)&seq_view[0];
  if (n < 6 || m[0] != 0x70 || m[1] != 1 || (!song && !own && m[2] != FEED_SEQ) || at + n - 6 > size)
    return printf("%lld bad message to Display\n", (long long)frame), 0;
  if (m[3] & 2) memset(to + at, 0, (size_t)(m[6] | m[7] << 8));
  else memcpy(to + at, m + 6, (size_t)n - 6);
  if (m[3] & 1) memcpy(to + size, to, (size_t)size);
  return 0;
}
static int effect[64];                       // the effects' requests (../../services/common/requests.h) granted: a handle each
static int my_part(int req, int part, int* first, int* count) {
  if (!part && req >= 16 && req < 64 && effect[req]) return *first = effect[req], *count = 1, 0;
  if (req == DISPLAY && part == -1 && display) return *first = 100 * DISPLAY, *count = 1, 0;
  if (req == LIBRARY && part == -1 && library) return *first = 100 * LIBRARY, *count = 1, 0;
  if (req == MODULATION && part == -1 && modulation) return *first = 100 * MODULATION, *count = 1, 0;
  if (part || req < 0 || req >= TRACKS || !granted[req]) return -1;
  return *first = 100 * req, *count = granted[req], 0;
}
static int my_send(int inst, int type, int a, int b, const void* data, int n, int delay) {
  int t = inst / 100, k = inst % 100;
  if (library && inst == 100 * LIBRARY && type == EXB_EV_MSG) return ask_library(data, n), 0;
  if (display && inst == 100 * DISPLAY && type == EXB_EV_MSG) return to_display(data, n);
  if (modulation && inst == 100 * MODULATION && type == EXB_EV_MSG) {
    printf("%lld tell mod", (long long)frame);
    for (int i = 0; i < n; ++i) printf(" %02x", ((const uint8_t*)data)[i]);
    return printf("\n"), 0;
  }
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
static void print_pattern(void) {
  const rytm_pattern_t* p = &pat_view[1].pat;
  printf("index=%d project=%s where=%s stale=%d params=%d", pat_view[1].index, pat_view[1].project, pat_view[1].where, pat_view[1].stale, p->nparams);
  for (int t = 0; t < RYTM_TRACKS; ++t)
    for (int s = 0, any = 0; s < RYTM_STEPS; ++s) {
      if (!(p->t[t].trig[s] & RYTM_TRIG_ON)) continue;
      if (!any++) printf(" trigs%d=", t + 1);
      printf("%d,", s + 1);
    }
}
// The runtime's locks: the value that plays, written down where it changes; a knob moved under one waits for its end
static int locked[TRACKS][8][18];   // the lock + 1, 0 none
static int my_lock(int inst, int index, int value, int delay) {
  int t = inst / 100, k = inst % 100;
  for (int q = 16; q < 64; ++q)
    if (inst > 0 && inst == effect[q]) {
      int64_t at = next_frame() + delay;
      if (value == EXB_UNLOCK) printf("%lld fxlock %d %d -\n", (long long)at, q, index);
      else printf("%lld fxlock %d %d %d\n", (long long)at, q, index, value);
      return 0;
    }
  if (inst < 0 || t >= TRACKS || k >= granted[t] || index < 0 || index > 17 || value < EXB_UNLOCK || value > 16383)
    return printf("%lld bad lock %d %d %d\n", (long long)frame, inst, index, value), -1;
  int was = locked[t][k][index];
  locked[t][k][index] = value + 1;
  if (value == EXB_UNLOCK && !was) return 0;
  return my_send(inst, EXB_EV_PARAM, index, value == EXB_UNLOCK ? index < 16 ? box_param[t][index] : 0 : value, 0, 0, delay);
}
// The box's keys, by the names its profile gives them (expander-core box/ar2/profile.toml): the code on the wire is the
// place in this list. A case has upstream's codes, which the services' own list knows (keys.cpp)
static const char* const keys[] = {
  "T1", "T2", "T3", "T4", "T5", "T6", "T7", "T8", "T9", "T10", "T11", "T12", "T13", "T14", "T15", "T16", "FX", "MUTE", "TRIG",
  "SRC", "SMPL", "FLTR", "AMP", "LFO", "LEFT", "RIGHT", "UP", "DOWN", "YES", "NO", "RECORD", "PLAY", "STOP", "PUSH A", "PUSH B",
  "PUSH C", "PUSH D", "PUSH E", "PUSH F", "PUSH G", "PUSH H", "PUSH LEVEL", "FUNC", "SONG", "CHAIN", "PAGE"};
int key_code(const char* name);
#define KEYS (int)(sizeof keys / sizeof *keys)
static int page_open, page_asked = -1, page_dirty;     // the box's page
static uint8_t key_mask[16], canvas[64 * 16];
static char trig_leds[40], page_leds[12];
static struct { int track, param; char name[20]; } names[64];   // the services' names for parameters
static int nnames, sampler[TRACKS];
static int wire_of(int code) {
  for (int k = 0; k < KEYS; ++k)
    if (code != 0xFF && key_code(keys[k]) == code) return k;
  return fprintf(stderr, "run_play: no key %x\n", (unsigned)code), exit(1), -1;
}
static int key_taken(const char* name) { return key_mask[wire_of(key_code(name)) >> 3] >> (wire_of(key_code(name)) & 7) & 1; }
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
// What a plugin's service says of its knobs (../../plugins/README.md, "The page"): a list, one whose names follow it, a dial, a
// preset knob and a sample
static int my_view(int inst, int id, struct exb_view* v) {
  static const struct { int id; const char* text[5]; } views[] = {
    {0x1100, {"ENG", "3", "3", "2"}}, {0x2000, {"ONE", "TWO"}}, {0x1101, {"TYP", "3", "3", "0"}}, {0x1102, {"CUT", "0", "0", "0"}},
    {0x1103, {"PRE", "0", "6", "0"}}, {0x1104, {"SMP", "0", "7", "0"}}, {0x1200, {"2", "1", "3", "2 3"}},
    {0x3000, {"SAW", "SQR"}}, {0x3100, {"KICK", "SNARE", "HAT"}}};
  if (inst < 0 || inst / 100 >= TRACKS || inst % 100 >= granted[inst / 100]) return -1;
  for (size_t i = 0; i < sizeof views / sizeof *views; ++i)
    if (views[i].id == id) {
      for (v->lines = 0; views[i].text[v->lines]; ++v->lines) snprintf(v->text[v->lines], sizeof v->text[0], "%s", views[i].text[v->lines]);
      return 0;
    }
  return -1;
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
static uint64_t ns(void);
static void msg(const uint8_t* d, int n);
#include "rytm.h"
static int my_box_midi(const void* d, int n) {        // (what the Rytm does with it is not the step's time)
  uint64_t t = ns();
  int r = box_midi(d, n);
  return started += ns() - t, r;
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
    int n = 1 + (int)strlen(keys[index]);
    memcpy(b + 1, keys[index], (size_t)n - 1);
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
static int no_web(int client, const void* d, int n) { return (void)client, (void)d, (void)n, 0; }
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
    {"exb_param_info", (exb_fn)my_info}, {"exb_view", (exb_fn)my_view}, {"exb_page", (exb_fn)my_page}, {"exb_page_dirty", (exb_fn)my_dirty}, {"exb_keys", (exb_fn)my_keys},
    {"exb_profile", (exb_fn)my_profile}, {"exb_rec_get", (exb_fn)my_get0}, {"exb_rec_put", (exb_fn)my_put0},
    {"exb_job", (exb_fn)my_job}, {"exb_file_list", (exb_fn)my_list}, {"exb_file_read", (exb_fn)my_read},
    {"exb_file_write", (exb_fn)my_write}, {"exb_file_append", (exb_fn)my_append}, {"exb_web_folder", (exb_fn)my_web_folder}, {"exb_web", (exb_fn)no_web},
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
static void want(int feeds, int page) {      // struct dpy::Wants: serial, the feeds, the page
  uint8_t w[2 + 44] = {0x74, 1, 1, 0, 0, 0, (uint8_t)feeds, (uint8_t)(feeds >> 8), 0, 0, (uint8_t)page};
  msg(w, sizeof w), ev[nev - 1].a = 100 * DISPLAY;
}
static int item_of(int pattern) { return pattern == 127 ? 0x3FFF : 1000 + pattern; }

static int by_time(const void* a, const void* b) { return *(const uint32_t*)a < *(const uint32_t*)b ? -1 : 1; }

int main(int argc, char** argv) {
  const char *exb = 0, *path = 0;
  int late_n = -1;
  uint32_t over = 0;
  unsigned late_us = 0;
  if (argc == 2 && !strcmp(argv[1], "--keys")) {
    for (int k = 0; k < KEYS; ++k) printf("%s %d\n", keys[k], key_code(keys[k]));
    return 0;
  }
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
  set_up_rows();
  while (fgets(l, sizeof l, cf)) {
    l[strcspn(l, "#\r\n")] = 0;
    long long at;
    int k = 0, t, v;
    char lt[8], rt[8], nm[40];
    if (sscanf(l, "row %7s %7s %39s", lt, rt, nm) == 3) library = 1, set_row(list_of(lt), row_code(rt), 2, nm);
    else if (sscanf(l, "frames %lld", &at) == 1) frames = at;
    else if (!strcmp(l, "display")) display = 1;
    else if (!strcmp(l, "modulation")) modulation = 1;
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
  set_up_song();
  static uint8_t fx[37];
  uint8_t b[256] = {0x33, 1};
  for (int t = 0; t < TRACKS; ++t) b[2 + t] = (uint8_t)vb[t];
  b[14] = (uint8_t)(on_midi >> 7), b[15] = on_midi & 127;
  msg(b, on_midi ? 16 : 14);
  live.pattern = (uint16_t)item_of(0);
  event(EXB_EV_PROJECT, 0, 0);
  if (display) want(1 << FEED_SEQ | 1 << FEED_SONG, 4);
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
    for (int k = 0; k < nsaid; ++k) {
      memcpy(ev_bytes[nev], said[k].b, (size_t)said[k].n);
      struct exb_event* e = event(EXB_EV_MSG, 100 * LIBRARY, 0);
      e->data = ev_bytes[nev - 1], e->n = (uint32_t)said[k].n;
    }
    nsaid = 0;
    char own[64], lt[8], rt[8], nm[40];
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
      if (!strncmp(s, "edit ", 5) || !strncmp(s, "touch ", 6)) {   // a line from the mod, from the touchscreen
        const char* line = strchr(s, ' ') + 1;
        b[0] = 0x60, b[1] = 1;
        int z = (int)strlen(line);
        memcpy(b + 2, line, (size_t)z), msg(b, 2 + z);
        if (s[0] == 't') ev[nev - 1].a = 100 * DISPLAY;
      } else if (!strncmp(s, "view ", 5)) {
        const int song = !strncmp(s + 5, "song", 4);
        printf("%lld view %s ", (long long)frame, s + 5);
        if (!strncmp(s + 5, "pat", 3)) print_pattern();
        else song ? print_song(&song_view[1]) : print_seq(&seq_view[1], play_head);
        printf("\n");
      } else if (!strcmp(s, "show pat") || !strcmp(s, "show voice") || !strcmp(s, "show seq")) {   // the display's page
        want(1 << FEED_SEQ | (s[5] == 's' ? 0 : 1 << FEED_PATTERN) | (s[5] == 'v' ? 1 << FEED_VOICE : 0), s[5] == 's' ? 4 : 5);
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
      } else if (sscanf(s, "open %d", &p) == 1) {
        uint8_t d[] = {0x49, 1, 1, (uint8_t)p};
        msg(d, sizeof d);
      } else if (sscanf(s, "poly %d", &p) == 1) {
        uint8_t d[] = {0x30, 1, (uint8_t)(0x1F + p), 1, 0};
        msg(d, sizeof d);
      } else if (sscanf(s, "select %d", &p) == 1) {
        uint8_t d[] = {0x49, 1, 2, (uint8_t)(p - 1)};
        msg(d, sizeof d);
      } else if (!strncmp(s, "key ", 4) || !strncmp(s, "tap ", 4)) {
        q = 1, sscanf(s + 4, "%x %d", (unsigned*)&p, &q);
        for (; q >= 0; q = s[0] == 't' && q ? 0 : -1) {
          if (p == key_code("FUNC")) func = q;
          uint8_t d[] = {0x31, 1, (uint8_t)(p >> 7), p & 127, (uint8_t)q};
          if (page_open) event(EXB_EV_KEY, (uint32_t)wire_of(p), (uint32_t)q);
          else msg(d, sizeof d);
        }
      } else if (sscanf(s, "turn %d %d", &p, &q) == 2) {
        uint8_t d[] = {0x32, 1, (uint8_t)p, (uint8_t)(q + 64), (uint8_t)func};
        if (page_open) event(EXB_EV_ENCODER, (uint32_t)p, (uint32_t)q);
        else msg(d, sizeof d);
      } else if (!strncmp(s, "shot ", 5)) {
        printf("%lld shot %s %d %d%d%d%d %s- %s- ", (long long)frame, s + 5, page_open, key_taken("T1"), key_taken("YES"), key_taken("UP"), key_taken("PUSH LEVEL"), trig_leds, page_leds);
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
      } else if (sscanf(s, "written %d %d %d", &p, &q, &v) == 3) {   // the mod's answer to a 28: step 0 for none
        uint8_t d[] = {0x28, 2, (uint8_t)(p - 1), (uint8_t)(q ? q - 1 : 127), (uint8_t)v};
        msg(d, sizeof d);
      } else if (sscanf(s, "knob %d %d %d", &p, &q, &v) == 3) {
        box_param[p - 1][q - 1] = v * 128;
      } else if (sscanf(s, "grant %d %d", &p, &q) == 2) {
        memset(locked[p - 1], 0, sizeof locked[0]), granted[p - 1] = q, event(EXB_EV_GRANT, 0, (uint32_t)q);
      } else if (sscanf(s, "effect %d %d", &p, &q) == 2) {          // request p has its instance, a new one each time
        static int handle = 5000;
        if (p >= 16 && p < 64) effect[p] = q ? ++handle : 0, event(EXB_EV_GRANT, 0, 0);
      } else if (sscanf(s, "voice %d %i", &p, &q) == 2) {           // another 33: track p's byte
        b[0] = 0x33, b[1] = 1, vb[p - 1] = q;
        for (int i = 0; i < TRACKS; ++i) b[2 + i] = (uint8_t)vb[i];
        msg(b, 14);
      } else if (sscanf(s, "keys %d", &p) == 1) {                   // KEYS: 1 by channel
        uint8_t d[] = {0x49, 1, 3, (uint8_t)p};
        msg(d, sizeof d);
      } else if (sscanf(s, "usb %i %x %d %d", &p, &q, &v, &w) == 4) {   // a channel message of a MIDI device (127 the computer)
        event(EXB_EV_MIDI, 0, (uint32_t)q | (uint32_t)v << 8 | (uint32_t)w << 16 | (uint32_t)p << 24);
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
      } else if (sscanf(s, "row %7s %7s %39s", lt, rt, nm) == 3) {   // set, or `-`: emptied
        set_row(list_of(lt), row_code(rt), nm[0] == '-' ? 0 : 2, nm[0] == '-' ? "" : nm);
        if (nsaid < 8) memcpy(said[nsaid].b, "PS", 2), said[nsaid].b[2] = (uint8_t)(1 << list_of(lt)), said[nsaid++].n = 3;
      } else if (!strncmp(s, "upreset ", 8) && nupreset < 16) {   // another preset of U1's
        snprintf(upreset[nupreset++], sizeof upreset[0], "%s", s + 8);
        if (nsaid < 8) memcpy(said[nsaid].b, "UF\0\0", 4), said[nsaid].b[4] = (uint8_t)nupreset, said[nsaid].b[5] = said[nsaid].b[6] = 0, said[nsaid++].n = 7;
      } else if (sscanf(s, "quick %d %7s %d %d", &p, lt, &q, &v) == 4) {   // the last quick load on a track
        if (nsaid < 8) memcpy(said[nsaid].b, "PQ", 2), said[nsaid].b[2] = (uint8_t)(p - 1), said[nsaid].b[3] = (uint8_t)list_of(lt), said[nsaid].b[4] = q & 127,
          said[nsaid].b[5] = (uint8_t)(q >> 7), said[nsaid].b[6] = v & 127, said[nsaid].b[7] = (uint8_t)(v >> 7), said[nsaid++].n = 8;
      } else if (!strncmp(s, "rytm ", 5)) {
        rytm_command(s + 5);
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
        const int mod = !strncmp(s, "mod ", 4);   // `mod`: from Modulation
        if (!strncmp(s, "raw ", 4) || mod) s += 4, z = 0;
        for (unsigned h; z < 256 && sscanf(s, "%x%n", &h, &o) == 1; s += o) d[z++] = (uint8_t)h;
        if (d[0] == 0x2D && d[2] == 5) xmutes = (d[3] | d[4] << 7) & 0xFFF;
        msg(d, z);
        if (mod) ev[nev - 1].a = 100 * MODULATION;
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
    step_sent = 0;
    started = ns();
    c.control->step(inst, &s);
    took[steps++] = (uint32_t)((double)(ns() - started) * (pi > 0 ? pi : 1));
    if (over && took[steps - 1] > over) fprintf(stderr, "%lld: %u events, %.1f us\n", (long long)frame, s.n_events, took[steps - 1] / 1000.0);
    nev = 0;
  }
  (void)base;
  if (step_most > 1100) printf("%lld bad: %d bytes to Display in a step\n", (long long)frame, step_most);
  if (pi > 0) {
    uint64_t sum = 0;
    for (int i = 0; i < steps; ++i) sum += took[i];
    qsort(took, (size_t)steps, sizeof *took, by_time);
    fprintf(stderr, "%d steps, %llu events sent; mean %.1f, 99 %% under %.1f, 99.9 %% under %.1f, worst %.1f us\n", steps, (unsigned long long)sends, (double)sum / steps / 1000,
            took[steps * 99 / 100] / 1000.0, took[(int)(steps * 0.999)] / 1000.0, took[steps - 1] / 1000.0);
  }
  return 0;
}
