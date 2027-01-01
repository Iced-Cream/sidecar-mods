// SPDX-License-Identifier: GPL-3.0-or-later
// tests/modulation/run_modulation.c - runs the MODULATION service's EXB over a scenario (check.py), loaded by the
// expander runtime's own loader, with the runtime's calls stood in for: one voice instance a Rytm track (track 0 has two
// machines), the Play service's control instance, the records in memory. What a voice plays is worked out here as the
// runtime does it (expander-runtime docs/BLOBS.md "Modulating a parameter"): the last value that arrived, times the
// scale, plus the offset. The runtime's own part, a note's first frame among it, is tested there and in test_runtime.py.
//   run_modulation SERVICE.exb SCENARIO    the lines trace_053 writes; to stderr the most calls and the longest step
//   run_modulation map    "KIND INDEX PARAM REQUEST NUMBER": where the effects' targets are taken to be (test_runtime.py)
// More lines than trace_053's: list VOICE MASK (the stepped parameters), say HEX (a message, its answer printed),
// want PICKING (Display, as instance 400, wants the XY page from here on; "view" prints what it has of it), mwant TOP
// (the MORPH page, -1 no longer; "mview" prints it), fwant (INSERTS and MASTER; "fview" prints them),
// regrant TRACK (its instances made anew on the same handles, which the client mod says of an effect's), play TRACK PARAM BASE (Play's parameter; "play MS ..."
// lines say what it plays), project (another one). regrant 12 makes the effects anew that are no track's.
// The effects are there from the first of effect, chain, bw or mfx on; chain and mfx are settings the service keeps and sends (send FX, inserts, bus 3's chain, the master and a
// plugin beside each send FX, as the parameters of their services have them): "fx", "ins" and "mfx" lines say what
// upstream's fields of them would, in whole steps. send TRACK FX V is the box's, of BOX RETURN; level VOICE BUS V is such a
// setting, which TRACK OUT gets: "snd" and "isn" lines say them, from the first of either on.
#define _GNU_SOURCE
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>

#include "exb_load.h"
#include "plat.h"
#include "sidecar_morph.h"
#include "sidecar_insfx.h"
#include "sidecar_mfx.h"
#include "sidecar_xy.h"
#include "plat_math.h"

#define SYM(f) {#f, (void (*)(void))f},
static const struct plat_sym syms[] = {SYM(memcpy) SYM(memmove) SYM(memset) SYM(memcmp) SYM(strlen) PLAT_MATH_INSN(SYM) PLAT_MATH_LIBM(SYM)};
const struct plat_sym* plat_syms(uint32_t* n) { return *n = sizeof syms / sizeof *syms, syms; }
int plat_protect(void* base, uint64_t bytes, uint32_t mode) {
  int prot = (mode & PLAT_P_READ ? PROT_READ : 0) | (mode & PLAT_P_WRITE ? PROT_WRITE : 0) | (mode & PLAT_P_EXEC ? PROT_EXEC : 0);
  return mprotect(base, bytes, prot) ? -1 : 0;
}
int plat_guard_call(void (*fn)(void*), void* arg, uint64_t* pc) { return (void)pc, fn(arg), 0; }

#define DIE(...) (fprintf(stderr, "run_modulation: " __VA_ARGS__), fputc('\n', stderr), exit(1))
#define VOICE 100          // track t's instance; 150 is track 0's second machine
#define OUT 160            // track t's TRACK OUT
#define PLAY 200
#define ME 300
#define FX 201             // the send FX; FX + 2 their plugins
#define INSERT 205         // track t's chain
#define BUS3 217
#define MASTER 218
#define RET 219            // expander-core's BOX RETURN, which another mod has opened: request 99 in `map`
#define TARGETS 220
static const int track_voice[12] = {0, 2, 7, 7, 1, 3, 5, 5, 4, 4, 6, 6};
struct target { int params, base[256], scale[256], offset[256]; };
static struct target target[TARGETS];
static int effects, sends;
static uint32_t lists[8];
static int calls, most_calls, wake = -1, gone[12];
static uint64_t now_us = 1000000, frame = 4800000;
static struct exb_clock clk = {.tempo = 1200};
static int kit = -1, project = 1;

static void fresh(int h, int params) {
  target[h].params = params;
  for (int k = 0; k < 256; ++k) target[h].scale[k] = EXB_MOD_ONE, target[h].offset[k] = 0;
}
static int plays(int h, int p) {
  const struct target* t = &target[h];
  int v = (t->base[p] * t->scale[p] + EXB_MOD_ONE / 2) / EXB_MOD_ONE + t->offset[p];
  int hi = h >= OUT && h < OUT + 12 ? p < 5 ? 127 * 128 : 127 : 16383;         // TRACK OUT holds its own top
  if (h >= FX && !(h == FX + 2 || h == FX + 3)) hi = h < INSERT && p > 30 ? 254 : 127;   // whole steps: held so by the services
  return v < 0 ? 0 : v > hi ? hi : v;
}
static int my_part(int req, int part, int* first, int* count) {
  *count = 1;
  if (req >= 0 && req < 12 && part == 0 && !gone[req]) return *first = VOICE + req, 0;
  if (req >= 18 && req < 30 && part == 0 && !gone[req - 18]) return *first = OUT + req - 18, 0;
  if (effects && part == 0) {
    if (req == 16 || req == 17) return *first = FX + req - 16, 0;
    if (req == 31 || req == 32) return *first = FX + 2 + req - 31, 0;
    if (req >= 34 && req < 46 && !gone[req - 34]) return *first = INSERT + req - 34, 0;
    if (req == 46 || req == 47) return *first = req == 46 ? BUS3 : MASTER, 0;
  }
  if (req == 0 && part == 3) return *first = 150, 0;
  if (req == 12 && part == -1 && target[PLAY].params) return *first = PLAY, 0;
  return -1;
}
static int my_param_info(int inst, int index, struct exb_param* p) {
  if (inst < 0 || inst >= TARGETS || index < 0 || index >= target[inst].params) return -1;
  memset(p, 0, sizeof *p);
  static const char names[16][5] = {"ENG", "HRM", "TIM", "MOR", "DEC", "LPG", "TUN", "LEV", "FM", "FIN", "AUX", "TMD", "MMD", "VEL", "GLD", "VOL"};
  if (inst < OUT && index < 16) memcpy(p->name, names[index], 5);   // PLAITS's, as the voices of trace_053
  int v = inst == 150 ? 0 : inst < 112 ? track_voice[inst - VOICE] : -1, q = index & 15;
  if (inst == RET && index >= 2 && index < 26) p->hi = 127;
  int step = inst >= OUT && inst < OUT + 12 ? 0 : v >= 0 ? lists[v] >> index & 1 : q < 2 || q == 3 || q == 4 || q == 7 || q >= 8;
  return p->mod = step ? EXB_MOD_STEP : EXB_MOD_CONT, 0;
}
static int my_mod_scale(int inst, int index, int scale, int offset) {
  ++calls;
  if (inst < 0 || inst >= TARGETS || index < 0 || index >= target[inst].params || scale < 0 || scale > EXB_MOD_ONE) return -1;
  return target[inst].scale[index] = scale, target[inst].offset[index] = offset, 0;
}
static int my_mod(int inst, int index, int offset) { return my_mod_scale(inst, index, EXB_MOD_ONE, offset); }
static int due;                                            // how long the wake has been asked for
static int my_wake(uint32_t us) { return due = 0, wake = (int)us, 0; }
static void my_clock(struct exb_clock* c) { *c = clk; }
static void my_log(const char* s) { fprintf(stderr, "blob: %s\n", s); }
static int asked;
static int my_trigs(int on) { return asked = on, 0; }
static uint64_t my_now(void) { return now_us; }
static int deaf;                                           // the box takes nothing
static int at_ms;                                          // the scenario's time, for what is printed
static void set_effect(int h, int p, int v);
static int my_tell(const void* d, int n) {
  if (n > 2 && !memcmp(d, "\x5A\x01", 2)) {
    if (deaf) return -1;
    printf("rytm %d ", at_ms);
    for (int k = 0; k < n; ++k) printf("%02x", ((const uint8_t*)d)[k]);
    return printf("\n"), 0;
  }
  if (n > 2 && !memcmp(d, "\x60\x01", 2)) {
    const char* t = (const char*)d + 2;             // (what fxline says is not compared)
    return printf("%s %d %.*s\n", !strncmp(t, "ins", 3) || !strncmp(t, "mfx", 3) ? "answer" : "line", at_ms, n - 2, t), 0;
  }
  if (n == 5 && !memcmp(d, "IB", 2)) {                     // BASE and WIDTH are the kit's: the mod gives them to the send FX
    const uint8_t* b = d;
    set_effect(FX + b[2], 6, b[3]), set_effect(FX + b[2], 7, b[4]);
  }
  if (n > 2 && *(const uint8_t*)d == 'I') printf("effects %d ", at_ms);   // what the client mod is told of the effects (effect_feed.h)
  else printf("tell");
  for (int k = 0; k < n; ++k) printf(" %02x", ((const uint8_t*)d)[k]);
  printf("\n");
  return 0;
}
static void show(int ms, const sidecar_xy_view_t* v) {          // the same words from both sides
  printf("view %d hold %d touch %d active %d at %d %d", ms, v->hold, v->touching, v->active, v->x, v->y);
  for (int k = 0; k < 2 * SXY_SLOTS; ++k)
    if (v->s[k / SXY_SLOTS][k % SXY_SLOTS].name[0])
      printf(" %d:%s=%s%+d", k, v->s[k / SXY_SLOTS][k % SXY_SLOTS].name, v->s[k / SXY_SLOTS][k % SXY_SLOTS].label,
             v->s[k / SXY_SLOTS][k % SXY_SLOTS].depth);
  for (int k = 0; k < 16; ++k) printf(" %s", v->vl[2][k]);
  for (int k = 0; k < 2 * 4; ++k) printf(" %s", v->fl[k / 4][k % 4]);
  for (int k = 0; k < 13 * 12; ++k) printf(" %s", v->il[k / 12][k % 12]);
  printf("\n");
}
// Display's end of the view (services/display/display_svc.cpp piece())
#define DISPLAY 400
static void show_morph(int ms, const sidecar_morph_view_t* v) {
  printf("mview %d fader %d a %d b %d sel %d edit %d locked %d top %d n", ms, v->fader, v->a, v->b, v->sel, v->edit, v->locked, v->top);
  for (int k = 0; k < SMO_SCENES; ++k) printf(" %d", v->nlocks[k]);
  for (int k = 0; k < v->nrows; ++k)
    printf(" | %s=%s %s %d %d..%d%s", v->row[k].name, v->row[k].label, v->row[k].value, v->row[k].v, v->row[k].lo, v->row[k].hi, v->row[k].stale ? " gone" : "");
  printf("\n");
}
static void show_fx(int ms, const sidecar_insfx_view_t* v, const sidecar_mfx_view_t* m) {
  for (int c = 0; c < SIF_CHAINS; ++c)
    for (int s = 0; s < 2; ++s) {
      const sidecar_insfx_slot_t* x = &v->slot[c][s];
      printf("iview %d %d%c %d %s", ms, c, 'A' + s, x->type, x->name);
      for (int k = 0; k < 4; ++k) printf(" | %s %d %d %d %s", x->label[k], x->v[k], x->base[k], x->def[k], x->val[k]);
      printf(" ; %s\n", v->peq[c]);
    }
  for (int i = 0; i < SIF_VOICES; ++i) {
    printf("iview %d out %d %d", ms, i, v->out_route[i]);
    for (int k = 0; k < 3; ++k) printf(" | %d %d %d %s", v->out_v[i][k], v->out_base[i][k], v->out_def[k], v->out_val[i][k]);
    printf("\n");
  }
  printf("iview %d valid %d buses %s %d %s %d %d\n", ms, v->valid, v->bus_fx[0], v->bus_post[0], v->bus_fx[1], v->bus_post[1], v->bus_post[2]);
  printf("fview %d valid %d on %d byp %d mix %d lev %d %d ; %s\n", ms, m->valid, m->on, m->byp, m->mix, m->lev, m->lev_def, m->peq);
  for (int i = 0; i < SMF_SLOTS; ++i) {
    const sidecar_mfx_slot_t* x = &m->slot[i];
    printf("fview %d %d %d %s > %s send %d mix %d %d amp %d pair %d", ms, i, x->type, x->name, x->next, x->send, x->mix, x->mixdef, x->amp, x->pair);
    for (int k = 0; k < 4; ++k) printf(" | %s %d %d %d %s", x->label[k], x->v[k], x->base[k], x->def[k], x->val[k]);
    printf("\n");
  }
}
static uint8_t view[sizeof(sidecar_xy_view_t)], morph[sizeof(sidecar_morph_view_t)], insfx[sizeof(sidecar_insfx_view_t)], mfx[sizeof(sidecar_mfx_view_t)];
static sidecar_insfx_view_t shown_ins;
static sidecar_mfx_view_t shown_mfx;
static sidecar_xy_view_t shown;
static sidecar_morph_view_t shown_morph;
static int view_bytes, most_view_bytes, views;
static int piece(const uint8_t* m, int n, uint8_t* v, size_t size, void* whole) {
  const int at = m[4] | m[5] << 8, len = m[3] & 2 ? m[6] | m[7] << 8 : n - 6;
  if (at + len > (int)size) DIE("a piece past the view's end");
  if (m[3] & 2) memset(v + at, 0, (size_t)len);
  else memcpy(v + at, m + 6, (size_t)len);
  if (m[3] & 1) memcpy(whole, v, size), ++views;
  return view_bytes += n, 0;
}
static int sent;                                           // parameters, in this step
static int my_send(int inst, int type, int a, int b, const void* d, int n, int delay) {
  const uint8_t* m = d;
  if (inst == DISPLAY && n >= 6 && m[0] == 0x70 && m[1] == 1) {
    if (m[2] == 9) return piece(m, n, view, sizeof view, &shown);
    if (m[2] == 5) return piece(m, n, insfx, sizeof insfx, &shown_ins);
    if (m[2] == 6) return piece(m, n, mfx, sizeof mfx, &shown_mfx);
    if (m[2] == 7) return piece(m, n, morph, sizeof morph, &shown_morph);
  }
  if (type == EXB_EV_PARAM) {                                  // the kit's settings of the effects
    if (inst >= OUT && inst < OUT + 12 && a >= 5 && a < 8) return ++sent, target[inst].base[a] = b, 0;   // (the voices' levels)
    if (inst < FX || inst >= RET || inst >= TARGETS || a >= target[inst].params) DIE("parameter %d to instance %d", a, inst);
    return ++sent, target[inst].base[a] = b, 0;
  }
  if (type == EXB_EV_TRIG) return printf("trig %d %d %d\n", at_ms, inst, a), 0;
  return (void)delay, printf("to %d ", inst), my_tell(d, n);
}
static uint8_t wanted[2 + 44] = {0x74, 1, 7};              // struct Wants (display_feed.h)
static struct { int project, scope, item, key, n; uint8_t* d; } rec[64];
static int recs;
static int rec_at(int scope, int item, int key) {
  int p = scope == 1 ? 0 : project;
  for (int i = 0; i < recs; ++i)
    if (rec[i].project == p && rec[i].scope == scope && rec[i].item == item && rec[i].key == key) return i;
  return -1;
}
static int my_item_get(int scope, int item, int key, void* buf, int cap) {
  int i = rec_at(scope, item, key);
  if (i < 0) return -1;
  memcpy(buf, rec[i].d, (size_t)(rec[i].n < cap ? rec[i].n : cap));
  return rec[i].n;
}
static int my_item_put(int scope, int item, int key, const void* d, int n) {
  int i = rec_at(scope, item, key);
  if (i < 0) i = recs++, rec[i].project = scope == 1 ? 0 : project, rec[i].scope = scope, rec[i].item = item, rec[i].key = key;
  free(rec[i].d);
  rec[i].d = malloc((size_t)n), rec[i].n = n;
  memcpy(rec[i].d, d, (size_t)n);
  return 0;
}
static int my_get(int scope, int key, void* buf, int cap) { return my_item_get(scope, 0, key, buf, cap); }
static int my_put(int scope, int key, const void* d, int n) { return my_item_put(scope, 0, key, d, n); }
static int my_live(struct exb_live* l) {
  memset(l, 0, sizeof *l);
  return l->kit = (uint16_t)kit, kit < 0 ? -1 : 0;
}

static uint8_t* heap;
static uint64_t heap_left;
static void* my_alloc(size_t n) {
  uint64_t take = ((uint64_t)n + 15u) & ~(uint64_t)15u;
  if (take > heap_left) return 0;
  void* p = heap;
  return heap += take, heap_left -= take, p;
}
/* its pages: this box has neither keys nor a screen */
static int no_profile(int tag, int index, void* buf, int cap) { (void)tag; (void)index; (void)buf; (void)cap; return -1; }
static int no_keys(const uint8_t* mask, int n, int encoders) { (void)mask; (void)n; (void)encoders; return 0; }
static int no_page(int open) { (void)open; return -1; }
static int no_dirty(void) { return -1; }
static int no_web(int client, const void* d, int n) { return (void)client, (void)d, (void)n, 0; }
static int no_view(int inst, int id, struct exb_view* v) { return (void)inst, (void)id, (void)v, -1; }   // (the spectrum: test_web_pages.py)
/* nor a card */
static int no_list(const char* folder, uint32_t from, struct exb_file* out, int max) { (void)folder; (void)from; (void)out; (void)max; return -1; }
static int no_read(const char* name, uint64_t from, void* buf, int n) { (void)name; (void)from; (void)buf; (void)n; return -1; }
static int my_open(int index, struct exb_open* o) {          // two mods' parts: one nobody asked for, and BOX RETURN
  if (index < 0 || index > 1) return -1;
  memset(o, 0, sizeof *o);
  strcpy(o->name, index ? "BOX RETURN" : "SOMETHING");
  return o->mod = 2, o->version = 3, o->kinds = EXB_OPEN_MOD, o->place = EXB_NO_PLACE, o->first = index ? RET : VOICE, o->count = 1, 0;
}
static int my_value(int inst, int index) {                   // (the voices': not needed here)
  return inst >= FX && inst < TARGETS && index >= 0 && index < target[inst].params ? target[inst].base[index] : -1;
}

static exb_fn find(void* ctx, uint32_t hash, const struct rt_exb_name* name) {
  static const struct { const char* n; exb_fn f; } own[] = {
    {"exb_alloc", (exb_fn)my_alloc}, {"exb_part", (exb_fn)my_part}, {"exb_param_info", (exb_fn)my_param_info},
    {"exb_mod", (exb_fn)my_mod}, {"exb_mod_scale", (exb_fn)my_mod_scale}, {"exb_wake", (exb_fn)my_wake}, {"exb_trigs", (exb_fn)my_trigs},
    {"exb_clock", (exb_fn)my_clock}, {"exb_log", (exb_fn)my_log}, {"exb_now", (exb_fn)my_now}, {"exb_tell", (exb_fn)my_tell},
    {"exb_send", (exb_fn)my_send}, {"exb_rec_get", (exb_fn)my_get}, {"exb_rec_put", (exb_fn)my_put},
    {"exb_rec_item_get", (exb_fn)my_item_get}, {"exb_rec_item_put", (exb_fn)my_item_put}, {"exb_live", (exb_fn)my_live},
    {"exb_profile", (exb_fn)no_profile}, {"exb_keys", (exb_fn)no_keys}, {"exb_page", (exb_fn)no_page},
    {"exb_page_dirty", (exb_fn)no_dirty}, {"exb_web", (exb_fn)no_web}, {"exb_view", (exb_fn)no_view}, {"exb_param_value", (exb_fn)my_value},
    {"exb_open", (exb_fn)my_open}, {"exb_file_list", (exb_fn)no_list}, {"exb_file_read", (exb_fn)no_read}};
  (void)ctx;
  for (size_t i = 0; i < sizeof own / sizeof *own; ++i)
    if (exb_hash(own[i].n) == hash) return own[i].f;
  exb_fn f = exb_plat_find(hash);
  if (!f) DIE("no import %s", name ? name->name : "?");
  return f;
}

static int said[8][16], any, play_said[256], outs, out_said[8][3], together[8];
// The effects, by the services' own tables (check.py holds them against their EXBs)
static int chain_param(int p) { return p < 4 ? 1 + p : p < 8 ? 7 + p - 4 : p < 12 ? 12 + p - 8 : 18 + p - 12; }
static int filter(int base, int width, int k) { return !k ? base : base + width >= 127 ? 0 : 127 - base - width; }
static int in127(int v) { return v < 0 ? 0 : v > 127 ? 127 : v; }
static int ins_plays(int c, int p) {
  if (c < 8) {
    int t = 0;
    while (track_voice[t] != c) ++t;
    for (int u = t + 1; u < 12; ++u)
      if (at_ms > 30 && track_voice[u] == c && !gone[u] && !gone[t] && plays(INSERT + u, chain_param(p)) != plays(INSERT + t, chain_param(p)))
        DIE("voice %d's inserts play parameter %d apart", c, p);
    return plays(INSERT + t, chain_param(p));
  }
  if (c < 10) {
    const int h = FX + c - 8;
    if (p < 8) return plays(h, 10 + chain_param(p));
    if (p < 10) return in127(filter(plays(h, 6), plays(h, 7), p - 8) + plays(h, 31 + p - 8) - 127);
    return plays(h, p < 12 ? 8 + p - 10 : 24 + p - 12);
  }
  if (c == 10) return plays(BUS3, chain_param(p));
  if (p < 8) return plays(MASTER, (c - 11) * 14 + (p >> 2) * 7 + 1 + (p & 3));
  if (p < 12) return c == 11 ? 0 : plays(MASTER, 28 + p - 8);          // (M1 has no EQ)
  return plays(MASTER, (c == 11 ? 34 : 43) + p - 12);
}
static int mfx_plays(int p) {
  if (!p) return plays(MASTER, 52);
  if (p < 5) return plays(MASTER, 7 * (p - 1) + 5);
  return p < 9 ? plays(FX + (p - 5) / 2, (p - 5) % 2 ? 21 : 15) : plays(BUS3, p == 9 ? 5 : 11);
}
static void set_effect(int h, int p, int v) { target[h].base[p] = v; }
static void set_ins(int c, int p, int v) {                 // (for `map`)
  if (c < 8) {
    for (int t = 0; t < 12; ++t)
      if (track_voice[t] == c) set_effect(INSERT + t, chain_param(p), v);
  } else if (c < 10) {
    if (p != 8 && p != 9) set_effect(FX + c - 8, p < 8 ? 10 + chain_param(p) : p < 12 ? 8 + p - 10 : 24 + p - 12, v);
  } else if (c == 10) set_effect(BUS3, chain_param(p), v);
  else if (p < 8 || p > 11 || c == 12)
    set_effect(MASTER, p < 8 ? (c - 11) * 14 + (p >> 2) * 7 + 1 + (p & 3) : p < 12 ? 28 + p - 8 : (c == 11 ? 34 : 43) + p - 12, v);
}
static void set_mfx(int p, int v) {
  if (!p) set_effect(MASTER, 52, v);
  else if (p < 5) set_effect(MASTER, 7 * (p - 1) + 5, v);
  else if (p < 9) set_effect(FX + (p - 5) / 2, (p - 5) % 2 ? 21 : 15, v);
  else set_effect(BUS3, p == 9 ? 5 : 11, v);
}
static void fresh_effects(void);
static void map_line(int kind, int index, int param) {       // the parameters that a knob set to 77 changed
  for (int h = OUT; h < TARGETS; ++h)
    for (int p = 0; p < target[h].params; ++p)
      if (target[h].base[p] == 77)
        target[h].base[p] = 0,
        printf("%d %d %d %d %d\n", kind, index, param, h < FX ? 18 + h - OUT : h == RET ? 99 : h < FX + 2 ? 16 + h - FX : h < BUS3 ? 34 + h - INSERT : h == BUS3 ? 46 : 47, p);
}
static void set_level(int v, int b, int x) {
  for (int t = 0; t < 12; ++t)
    if (track_voice[t] == v) target[OUT + t].base[5 + b] = x;
}
static int map(void) {
  fresh_effects(), fresh(RET, 27);
  for (int t = 0; t < 12; ++t) fresh(OUT + t, 8);
  for (int t = 0; t < 12; ++t)
    for (int s = 0; s < 2; ++s) set_effect(RET, 2 + 2 * t + s, 77), map_line(3, t, s);
  for (int v = 0; v < 8; ++v)
    for (int b = 0; b < 3; ++b) set_level(v, b, 77), map_line(5, v, b);
  for (int i = 0; i < 2; ++i)
    for (int k = 0; k < 4; ++k) set_effect(FX + i, 2 + k, 77), map_line(2, i, k);
  for (int c = 0; c < 13; ++c)
    for (int p = 0; p < 18; ++p) set_ins(c, p, 77), map_line(4, c, p);
  for (int p = 0; p < 11; ++p) set_mfx(p, 77), map_line(6, 0, p);
  return 0;
}
static void fresh_effects(void) {
  for (int h = FX; h < RET; ++h)
    if (h < INSERT || h >= BUS3 || !effects) fresh(h, h < FX + 2 ? 33 : h < INSERT ? 16 : h < MASTER ? 26 : 54);
  if (!effects) set_effect(FX, 7, 127), set_effect(FX + 1, 7, 127);
  for (int h = FX; h < FX + 2; ++h) set_effect(h, 31, 127), set_effect(h, 32, 127);
  effects = 1;
}
static void say_row(int ms, const char* what, int i, int* was, const int* now, int n) {
  if (!memcmp(was, now, (size_t)n * sizeof *now)) return;
  memcpy(was, now, (size_t)n * sizeof *now);
  printf("%s %d %d", what, ms, i);
  for (int k = 0; k < n; ++k) printf(" %d", now[k]);
  printf("\n");
}
static void say_effects(int ms) {
  static int fx_was[2][4], ins_was[13][18], mfx_was[1][11];
  int now[18];
  for (int i = 0; i < 2; ++i) {
    for (int k = 0; k < 4; ++k) {
      now[k] = plays(FX + i, 2 + k);
      const int d = plays(FX + 2 + i, k) - now[k] * 128;       // its plugin's, in a machine's steps
      if (abs(d) > 128) DIE("%d ms: FX%d's plugin plays P%d %d off", ms, i + 1, k + 2, d);
    }
    say_row(ms, "fx", i, fx_was[i], now, 4);
  }
  for (int c = 0; c < 13; ++c) {
    for (int k = 0; k < 18; ++k) now[k] = ins_plays(c, k);
    say_row(ms, "ins", c, ins_was[c], now, 18);
  }
  for (int k = 0; k < 11; ++k) now[k] = mfx_plays(k);
  say_row(ms, "mfx", 0, mfx_was[0], now, 11);
}

static void say_sends(int ms) {
  static int snd_was[12][2], isn_was[8][3];
  int now[3];
  for (int t = 0; t < 12; ++t) now[0] = plays(RET, 2 + 2 * t), now[1] = plays(RET, 3 + 2 * t), say_row(ms, "snd", t, snd_was[t], now, 2);
  for (int v = 0; v < 8; ++v) {
    int t = 0;
    while (track_voice[t] != v) ++t;
    for (int b = 0; b < 3; ++b) {
      now[b] = plays(OUT + t, 5 + b);
      for (int u = t + 1; u < 12; ++u)
        if (track_voice[u] == v && plays(OUT + u, 5 + b) != now[b]) DIE("%d ms: voice %d's levels into bus %d apart", ms, v, b + 1);
    }
    say_row(ms, "isn", v, isn_was[v], now, 3);
  }
}

static void say(int ms) {
  for (int v = 0; v < 8; ++v) {
    int p[16], t = 0;
    while (track_voice[t] != v) ++t;
    for (int k = 0; k < 16; ++k) p[k] = plays(VOICE + t, k);
    for (int u = 0; u < 12; ++u)                         // every member of the voice is moved alike
      for (int k = 0; k < 16 && track_voice[u] == v && !gone[u]; ++k)
        if (plays(VOICE + u, k) != p[k]) DIE("%d ms: voice %d's instances play P%d apart", ms, v, k + 1);
    if (v == 0)
      for (int k = 0; k < 16; ++k)
        if (plays(150, k) != p[k]) DIE("%d ms: track 1's second machine plays P%d apart", ms, k + 1);
    if (any && !memcmp(said[v], p, sizeof p)) continue;
    memcpy(said[v], p, sizeof p);
    printf("%d %d", ms, v);
    for (int k = 0; k < 16; ++k) printf(" %d", p[k]);
    printf("\n");
  }
  any = 1;
  for (int v = 0; v < 8 && outs; ++v) {
    int o[3], t = 0, apart = 0;
    while (track_voice[t] != v) ++t;
    for (int k = 0; k < 3; ++k) {
      o[k] = plays(OUT + t, k);
      for (int u = 0; u < 12; ++u)
        if (track_voice[u] == v && !gone[u] && !gone[t] && plays(OUT + u, k) != o[k]) apart = 1;
    }
    if (!apart) together[v] = ms;                     // (one made anew is looked up within 13 ms)
    if (ms - together[v] > 13) DIE("%d ms: voice %d's TRACK OUTs play apart", ms, v);
    if (!memcmp(o, out_said[v], sizeof o)) continue;
    memcpy(out_said[v], o, sizeof o);
    printf("out %d %d %d %d %d\n", ms, v, o[0], o[1], o[2]);
  }
  if (effects) say_effects(ms);
  if (sends) say_sends(ms);
  for (int k = 0; k < target[PLAY].params; ++k)
    if (plays(PLAY, k) != play_said[k]) printf("play %d %d %d %d\n", ms, k / 16, k % 16, play_said[k] = plays(PLAY, k));
}

static struct exb_event evs[64];
static uint8_t bytes[64][64];
static int nev;
static void event(int type) { evs[nev++] = (struct exb_event){.type = (uint16_t)type}; }
static void msg(const uint8_t* d, int n) {
  if (nev == 64) DIE("more events in a step than the header's queue");
  memcpy(bytes[nev], d, (size_t)n);
  evs[nev] = (struct exb_event){.type = EXB_EV_MSG, .a = 0x3FFF, .n = (uint32_t)n, .data = bytes[nev]};
  ++nev;
}
#define MSG(...) msg((const uint8_t[]){__VA_ARGS__}, (int)sizeof((const uint8_t[]){__VA_ARGS__}))
#define LE(x) (uint8_t)(x), (uint8_t)((x) >> 8)

// Settings, chains.h's numbers, as many to a message as fit
static void setting(int c, int j, int v) {
  struct exb_event* e = nev ? &evs[nev - 1] : 0;
  if (!e || e->type != EXB_EV_MSG || e->n + 3 > 62 || memcmp(bytes[nev - 1], "IS", 2)) MSG('I', 'S', (uint8_t)c, (uint8_t)j, (uint8_t)v);
  else memcpy(bytes[nev - 1] + e->n, (const uint8_t[]){(uint8_t)c, (uint8_t)j, (uint8_t)v}, 3), e->n += 3;
}
static uint8_t machines[17];                               // 5A 01 20 new kit m0..m11 (rytm.h)

int main(int argc, char** argv) {
  if (argc == 2 && !strcmp(argv[1], "map")) return map();
  if (argc != 3) DIE("usage: run_modulation SERVICE.exb SCENARIO");
  FILE* f = fopen(argv[1], "rb");
  static uint8_t file[1 << 20];
  uint32_t n = f ? (uint32_t)fread(file, 1, sizeof file, f) : 0, detail = 0;
  struct rt_exb x;
  struct exb_copy c;
  if (rt_exb_read(file, n, EXB_IF, 0xFFFFFFFFu, &x, &detail)) DIE("cannot read %s", argv[1]);
  uint8_t* mem = mmap(0, exb_load_bytes(&x, 65536), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  struct exb_resolver res = {0, find};
  uint64_t pc;
  if (exb_place(&x, mem, 65536, &res, &c, &detail) || exb_start(&c, &pc) || !c.control) DIE("cannot start it");
  heap_left = x.h.inst_bytes, heap = calloc(1, heap_left + 64);
  struct exb_make mk = {.blob_if = EXB_IF, .rate = 48000, .step_us = 100, .count = 1, .mem = heap, .mem_bytes = x.h.inst_bytes};
  void* inst = c.control->make(&mk);
  if (!inst) DIE("make refused");

  for (int t = 0; t < 12; ++t) fresh(VOICE + t, 17);
  fresh(150, 17), fresh(RET, 27);
  for (int t = 0; t < 12; ++t) fresh(OUT + t, 8), target[OUT + t].base[0] = 100 << 7, target[OUT + t].base[1] = target[OUT + t].base[2] = 64 << 7;
  FILE* sf = fopen(argv[2], "r");
  if (!sf) DIE("cannot read %s", argv[2]);
  char line[600], w[16];
  int now = 0, ms, at, a, b, k, d, playing = 0, bpm = 120, slow = 0;
  double longest = 0, total = 0;
  int steps = 0;
  uint64_t next = 0, marks = 0;
  event(EXB_EV_PROJECT);
  while (fgets(line, sizeof line, sf)) {
    if (sscanf(line, "%d %15s %n", &ms, w, &at) != 2) continue;
    for (; now < ms; ++now, now_us += 1000, frame += 48) {   // the passes of now .. ms - 1
      if (playing && frame >= next) {                        // a mark a sixteenth
        clk.step = (uint32_t)marks++, clk.step_frame = next, next += 48000 * 15 / (uint64_t)bpm;
        event(EXB_EV_CLOCK);
      }
      at_ms = now;
      if (wake >= 0 && (due += 1000) >= wake) event(EXB_EV_WAKE), wake = -1;
      if (nev) {
        struct exb_step s = {.n_events = (uint32_t)nev, .events = evs, .now_us = now_us, .frame = frame};
        struct timespec p, q;
        calls = view_bytes = sent = 0;
        clock_gettime(CLOCK_MONOTONIC, &p);
        c.control->step(inst, &s);
        clock_gettime(CLOCK_MONOTONIC, &q);
        double us = (double)(q.tv_sec - p.tv_sec) * 1e6 + (double)(q.tv_nsec - p.tv_nsec) * 1e-3;
        total += us, ++steps, slow += us > 30;
        if (us > longest) longest = us;
        if (calls > most_calls) most_calls = calls;
        if (sent > 48) DIE("%d parameters sent in a step", sent);
        if (view_bytes > most_view_bytes) most_view_bytes = view_bytes;
        nev = 0;
      }
      say(now);
    }
    const char* q = line + at;
    if (!strcmp(w, "report")) {
      int p[16], i = 0;
      sscanf(q, "%d %d%n", &a, &b, &at);
      for (q += at; i < 16 && sscanf(q, "%d%n", &p[i], &at) == 1; ++i) q += at;
      if (i != 16) DIE("bad report: %s", line);
      for (int t = 0; t < 12; ++t)
        if (track_voice[t] == a) memcpy(target[VOICE + t].base, p, sizeof p);
      if (a == 0) memcpy(target[150].base, p, sizeof p);
      if (b && asked) {                                      // as the runtime tells it: one of the voice's instances
        int t = 0;
        while (track_voice[t] != a || gone[t]) ++t;
        event(EXB_EV_TRIGGED), evs[nev - 1].a = (uint16_t)(a == 0 ? 150 : VOICE + t), evs[nev - 1].b = 1;
      }
      say(now);
    } else if (!strcmp(w, "list") && sscanf(q, "%d %d", &a, &b) == 2) lists[a] = (uint32_t)b;
    else if (!strcmp(w, "tgt") && sscanf(q, "%d %d", &a, &b) == 2) MSG('L', 'T', (uint8_t)a, LE(b));
    else if (!strcmp(w, "set") && sscanf(q, "%d %d %d", &a, &b, &k) == 3) MSG('L', 'S', (uint8_t)a, (uint8_t)b, (uint8_t)k);
    else if (!strcmp(w, "design") && sscanf(q, "%d %d %d %d", &a, &b, &k, &d) == 4) MSG('L', 'D', (uint8_t)a, (uint8_t)b, (uint8_t)k, (uint8_t)d);
    else if (!strcmp(w, "lock") && sscanf(q, "%d %d %d", &a, &b, &k) == 3) MSG('M', 'L', (uint8_t)a, LE(b), LE(k));
    else if (!strcmp(w, "unlock") && sscanf(q, "%d %d", &a, &b) == 2) MSG('M', 'U', (uint8_t)a, LE(b));
    else if (!strcmp(w, "ab") && sscanf(q, "%d %d", &a, &b) == 2) MSG('M', 'A', (uint8_t)a, (uint8_t)b);
    else if (!strcmp(w, "fader") && sscanf(q, "%d %d", &a, &b) == 2) MSG('M', 'F', LE(a), (uint8_t)b);
    else if (!strcmp(w, "qperf") && sscanf(q, "%d %d", &a, &b) == 2) MSG('M', 'Q', (uint8_t)a, (uint8_t)b);
    else if (!strcmp(w, "qmode") && sscanf(q, "%d", &a) == 1) MSG('M', 'K', (uint8_t)a);
    else if (!strcmp(w, "hold") && sscanf(q, "%d %d", &a, &b) == 2) MSG('M', 'H', LE(a), LE(b));
    else if (!strcmp(w, "kit") && sscanf(q, "%d", &a) == 1) {
      kit = a, event(EXB_EV_LIVE);
      if (machines[0]) machines[3] = 0, machines[4] = (uint8_t)a, msg(machines, sizeof machines);   // the client mod's
    }
    else if (!strcmp(w, "rytm") && sscanf(q, "%d%n", &a, &at) == 1) {
      machines[0] = 0x5A, machines[1] = 1, machines[2] = 0x20, machines[3] = (uint8_t)a, machines[4] = (uint8_t)(kit < 0 ? 0 : kit);
      q += at;
      for (int i = 0; i < 12 && sscanf(q, "%d%n", &b, &at) == 1; ++i) machines[5 + i] = (uint8_t)b, q += at;
      msg(machines, sizeof machines);
    } else if (!strcmp(w, "deaf") && sscanf(q, "%d", &a) == 1) deaf = a;
    else if (!strcmp(w, "project")) ++project, kit = -1, event(EXB_EV_PROJECT);
    else if (!strcmp(w, "back")) --project, kit = -1, event(EXB_EV_PROJECT);
    else if (!strcmp(w, "bpm") && sscanf(q, "%d", &a) == 1) bpm = a, clk.tempo = (uint32_t)a * 10, event(EXB_EV_CLOCK);
    else if (!strcmp(w, "start")) clk.state = EXB_PLAY, ++clk.starts, playing = 1, marks = 0, next = frame, event(EXB_EV_CLOCK);
    else if (!strcmp(w, "stop")) clk.state = EXB_STOP, playing = 0, event(EXB_EV_CLOCK);
    else if (!strcmp(w, "regrant") && sscanf(q, "%d", &a) == 1) {
      if (a == 12) {
        fresh_effects();
        for (k = 16; k < 18; ++k) MSG('I', 'G', (uint8_t)k);
        for (k = 46; k < 48; ++k) MSG('I', 'G', (uint8_t)k);
      } else {
        fresh(VOICE + a, 17), fresh(OUT + a, 8), fresh(INSERT + a, 25);
        if (effects) MSG('I', 'G', (uint8_t)(34 + a));
        if (sends) MSG('I', 'G', (uint8_t)(18 + a));
      }
    }
    else if (!strcmp(w, "shed") && sscanf(q, "%d %d", &a, &b) == 2) gone[a] = b, fresh(VOICE + a, 17), fresh(OUT + a, 8), fresh(INSERT + a, 25);
    else if (!strcmp(w, "knob") && sscanf(q, "%d %d %d", &a, &b, &k) == 3) {
      outs = 1;
      for (int t = 0; t < 12; ++t)
        if (track_voice[t] == a) target[OUT + t].base[b] = k << 7;
    }
    else if (!strcmp(w, "send") && sscanf(q, "%d %d %d", &a, &b, &k) == 3) sends = 1, set_effect(RET, 2 + 2 * a + b, k);
    else if (!strcmp(w, "level") && sscanf(q, "%d %d %d", &a, &b, &k) == 3) sends = 1, setting(14, 3 * a + b, k);
    else if (!strcmp(w, "effect") && sscanf(q, "%d %d %d", &a, &b, &k) == 3) {
      if (!effects) fresh_effects();
      set_effect(FX + a, 2 + b, k), set_effect(FX + 2 + a, b, k * 128);
    } else if (!strcmp(w, "type") && sscanf(q, "%d %d", &a, &b) == 2) {
      if (!effects) fresh_effects();
      MSG('I', 'B', (uint8_t)a, (uint8_t)b, 0, 0, 127);
    } else if (!strcmp(w, "chain") && sscanf(q, "%d %d %d", &a, &b, &k) == 3) {
      if (!effects) fresh_effects();
      setting(a, chain_param(b), k);
    } else if (!strcmp(w, "bw") && sscanf(q, "%d %d %d", &a, &b, &k) == 3) {
      if (!effects) fresh_effects();
      set_effect(FX + a, 6, b), set_effect(FX + a, 7, k);
      MSG('I', 'B', (uint8_t)a, 0, 0, (uint8_t)b, (uint8_t)k);
    } else if (!strcmp(w, "mfx") && sscanf(q, "%d %d", &a, &b) == 2) {
      if (!effects) fresh_effects();
      if (!a) setting(13, 2, b);
      else setting(a < 5 ? 11 + (a - 1) / 2 : 8 + (a - 5) / 2, (a - 1) % 2 ? 11 : 5, b);
    } else if (!strcmp(w, "note") && sscanf(q, "%d", &a) == 1) MSG('N', 0, 100, LE(1 << a));
    else if (!strcmp(w, "play") && sscanf(q, "%d %d %d", &a, &b, &k) == 3) {
      if (!target[PLAY].params) fresh(PLAY, 192);
      target[PLAY].base[a * 16 + b] = k;
    } else if (!strcmp(w, "midi") && sscanf(q, "%d %d %d %d", &a, &b, &k, &d) == 4) {
      if (nev == 64) DIE("more events in a step than the header's queue");
      event(EXB_EV_MIDI), evs[nev - 1].b = (uint32_t)b | (uint32_t)k << 8 | (uint32_t)d << 16 | (uint32_t)(a ? a - 1 : 0x7D) << 24;
    } else if (!strcmp(w, "want") && sscanf(q, "%d", &a) == 1) {
      wanted[2 + 17] = 1, wanted[2 + 18] = (uint8_t)a;
      msg(wanted, sizeof wanted), evs[nev - 1].a = DISPLAY;
    } else if (!strcmp(w, "mwant") && sscanf(q, "%d", &a) == 1) {
      wanted[2 + 4] = a < 0 ? 0 : 1 << 7, wanted[2 + 20] = (uint8_t)a, wanted[2 + 21] = (uint8_t)(a >> 8);
      msg(wanted, sizeof wanted), evs[nev - 1].a = DISPLAY;
    } else if (!strcmp(w, "fwant")) {
      wanted[2 + 4] = 1 << 5 | 1 << 6, msg(wanted, sizeof wanted), evs[nev - 1].a = DISPLAY;
    } else if (!strcmp(w, "fview")) {
      show_fx(now, &shown_ins, &shown_mfx);
    } else if (!strcmp(w, "mview")) {
      show_morph(now, &shown_morph);
    } else if (!strcmp(w, "view")) {
      show(now, &shown);
    } else if (!strcmp(w, "line") || !strcmp(w, "fxline")) {
      uint8_t m[64] = {0x60, 1};
      int i = (int)strcspn(q, "\n");
      if (i > 62) DIE("a long line: %s", line);
      memcpy(m + 2, q, (size_t)i), msg(m, i + 2);
    } else if (!strcmp(w, "say")) {
      uint8_t m[64];
      int i = 0;
      for (; i < 64 && sscanf(q + 2 * i, "%2hhx", &m[i]) == 1; ++i) {}
      msg(m, i);
    } else if (!strcmp(w, "end")) break;
    else DIE("bad line: %s", line);
  }
  if (views) printf("feed %d views, at most %d bytes a step\n", views, most_view_bytes);
  fprintf(stderr, "calls %d longest_us %.1f mean_us %.2f steps %d of %d ms, over 30 us %d, queued %d\n", most_calls, longest,
          steps ? total / steps : 0, steps, now, slow, nev);
  return 0;
}
