// SPDX-License-Identifier: GPL-3.0-or-later
// tests/refs/run_service.c - runs one render service the way the expander runtime loads it, for the
// reference check (check_refs.py). The file is read, placed and started by the runtime's own loader (expander-runtime
// runtime/exb_read.c, exb_load.c); its imports are this program's: the C memory and math functions of the C library
// it is linked with (glibc, as the reference renders' build), exb_alloc out of the instance's memory, and exb_core
// (the render core: 1, as the Pi's first render core), exb_part (a control instance, handle 900), exb_send (each
// send written to stderr) and the streams' reads and writes (none is open: 0 frames).
//   run_service SERVICE.exb CASE OUT.f32
// CASE, a text file, one item a line:
//   frames N             how many frames to render (default 48000)
//   block N              frames per process() call (default 14, the Rytm's)
//   param F K V [B]      at stream frame F: EXB_EV_PARAM, parameter K, value V (0..16383); B the value before any
//                        modulation (default V)
//   trig F NOTE VEL      at F: EXB_EV_TRIG
//   release F NOTE       at F: EXB_EV_RELEASE
//   reset F              at F: EXB_EV_RESET
//   msg F HEX            at F: EXB_EV_MSG with these bytes
//   instances N          so many instances, the members of track 1's voice group: they play one after the other in every
//                        block, and OUT gets their sum. An event is for the first; "@K " before its line, for instance K
//   stress               call the service's stress() after make(), before the first block
//   ftz                  for timings on x86-64: denormal numbers count as 0. They cost that processor over ten times a normal
//                        sum, which the expander's cores do not know, and would pass for a service's dearest state
//   least                the instance gets the memory the header needs, not what it wants
//   alloc N ADDR         make()'s exb_alloc number N (from 0) gives memory at ADDR: for a plugin that seeds its noise by
//                        where its state lies
//   pool SLOT FILE       the sample pool's slot SLOT holds FILE (a 16-bit WAV), wholly resident (exb_pool_pcm, exb_pool_head)
//   in PORT FILE CH      input port PORT is channel CH of FILE (a float32 WAV at the stream's rate, from stream frame 0;
//                        silence after its end and on the ports no line names)
//   in PORT FILE         the same, FILE raw float32, one channel (the effects' cases)
//   in FILE              every input port at once: raw float32 frames, one value a port
//   clock STATE TEMPO    exb_clock(): STATE (0 stop, 1 play, 2 pause) from frame 0 at TEMPO tenths of a BPM, a mark
//                        each sixteenth; without this line the box has sent nothing (all zero)
//   clock F STATE STARTS TEMPO STEP   the same call by hand, from frame F on: the starts so far, and the sixteenth that
//                        falls on F
//   clock F TEMPO STATE STEP   the same with each line a start (the effects' cases)
//   view ID              print view ID's text lines after the run (stdout)
// OUT gets every frame of every output, interleaved, float32 (a machine: L, R).
#define _GNU_SOURCE
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#ifdef __SSE__
#include <xmmintrin.h>
#endif

#include "exb_load.h"
#include "plat.h"
#include "plat_math.h"

// ---- the platform calls exb_load.c uses
#define SYM(f) {#f, (void (*)(void))f},
static const struct plat_sym syms[] = {SYM(memcpy) SYM(memmove) SYM(memset) SYM(memcmp) SYM(strlen) PLAT_MATH_INSN(SYM) PLAT_MATH_LIBM(SYM)};
const struct plat_sym* plat_syms(uint32_t* n) { return *n = sizeof syms / sizeof *syms, syms; }
int plat_protect(void* base, uint64_t bytes, uint32_t mode) {
  int prot = (mode & PLAT_P_READ ? PROT_READ : 0) | (mode & PLAT_P_WRITE ? PROT_WRITE : 0) | (mode & PLAT_P_EXEC ? PROT_EXEC : 0);
  return mprotect(base, bytes, prot) ? -1 : 0;
}
int plat_guard_call(void (*fn)(void*), void* arg, uint64_t* pc) { (void)pc, fn(arg); return 0; }

// ---- the blob's imports
static uint8_t* heap;
static uint64_t heap_left;
static int in_make;
static int alloc_n, fixed_n = -1;       // (the "alloc" line)
static unsigned long long fixed_at;
static void* my_alloc(size_t n) {
  uint64_t take = ((uint64_t)n + 15u) & ~(uint64_t)15u;
  if (!in_make || take > heap_left) return 0;
  if (alloc_n++ == fixed_n) {
    void* at = mmap((void*)fixed_at, take, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (at != (void*)fixed_at) return fprintf(stderr, "run_service: no memory at %llx\n", fixed_at), (void*)0;
    heap_left -= take;
    return at;
  }
  void* p = heap;
  heap += take, heap_left -= take;
  return p;
}
static _Thread_local int in_process;    // the render core a process() call runs on, 0 outside one
static int my_core(void) { return in_process ? in_process : -1; }
static void my_log(const char* s) { fprintf(stderr, "blob: %s\n", s); }
static int my_part(int req, int part, int* first, int* count) { (void)req, (void)part, *first = 900, *count = 1; return 0; }   // (the caller's own request, any other: track 1's)
static int my_send(int inst, int type, int a, int b, const void* data, int n, int delay) {
  fprintf(stderr, "send %d type %d a %d b %d delay %d:", inst, type, a, b, delay);
  for (int k = 0; k < n; ++k) fprintf(stderr, " %02x", ((const uint8_t*)data)[k]);
  fprintf(stderr, "\n");
  return 0;
}
// The sample pool as the SAMPLES package will hand it to a render instance (exb_pool_pcm, agreed 2026-12-17): each
// slot a WAV the case names ("pool SLOT FILE"), wholly resident, interleaved int16 frames and a guard frame (a copy of
// the last, as upstream's pool RAM writes it)
#define POOL_SLOTS 1024
static struct { int16_t* pcm; struct exb_pool_info info; } pool[POOL_SLOTS];
static uint8_t* read_file(const char* p, uint32_t* n) {
  FILE* f = fopen(p, "rb");
  if (!f) return 0;
  fseek(f, 0, SEEK_END);
  long len = ftell(f);
  fseek(f, 0, SEEK_SET);
  uint8_t* b = malloc((size_t)len);
  if (fread(b, 1, (size_t)len, f) != (size_t)len) return 0;
  fclose(f);
  *n = (uint32_t)len;
  return b;
}
static uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static int pool_load(int slot, const char* path) {
  FILE* f = fopen(path, "rb");
  if (!f || slot < 0 || slot >= POOL_SLOTS) return -1;
  fseek(f, 0, SEEK_END);
  long len = ftell(f);
  fseek(f, 0, SEEK_SET);
  uint8_t* b = malloc((size_t)len);
  if (fread(b, 1, (size_t)len, f) != (size_t)len) return fclose(f), -1;
  fclose(f);
  if (len < 12 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) return -1;
  uint32_t ch = 0, rate = 0, bits = 0;
  for (long at = 12; at + 8 <= len;) {
    uint32_t n = le32(b + at + 4);
    if (!memcmp(b + at, "fmt ", 4)) ch = b[at + 10] | b[at + 11] << 8, rate = le32(b + at + 12), bits = b[at + 22] | b[at + 23] << 8;
    else if (!memcmp(b + at, "data", 4)) {
      if (bits != 16 || (ch != 1 && ch != 2)) return -1;
      uint32_t frames = n / (2 * ch);
      int16_t* d = malloc(2 * ch * (frames + 1));
      for (uint32_t i = 0; i < frames * ch; ++i) d[i] = (int16_t)(b[at + 8 + 2 * i] | b[at + 9 + 2 * i] << 8);
      for (uint32_t c = 0; c < ch; ++c) d[frames * ch + c] = d[(frames - 1) * ch + c];   // the guard frame
      pool[slot].pcm = d;
      pool[slot].info = (struct exb_pool_info){.frames = frames, .channels = ch, .rate = (float)rate, .head_frames = frames};
      free(b);
      return 0;
    }
    at += 8 + n + (n & 1);
  }
  return -1;
}
static const int16_t* my_pool_pcm(int slot, struct exb_pool_info* info) {
  if (!in_process || slot < 0 || slot >= POOL_SLOTS || !pool[slot].pcm) return 0;
  if (info) *info = pool[slot].info;
  return pool[slot].pcm;
}
// The input ports: float32 WAVs, each port one of a file's channels
#define IN_PORTS 40
#define OUT_PORTS 32
static struct { const float* x; uint32_t ch, frames; } input[IN_PORTS];
static int input_load(int port, const char* path, uint32_t c) {
  static struct { char path[600]; float* x; uint32_t ch, frames; } had[4];   // (a file read once for all its ports)
  static int nhad;
  if (port < 0 || port >= IN_PORTS) return -1;
  int k = 0;
  while (k < nhad && strcmp(had[k].path, path)) ++k;
  if (k == nhad) {
    uint32_t len, ch = 0, fmt = 0;
    uint8_t* b = nhad < 4 ? read_file(path, &len) : 0;
    if (!b || len < 12 || memcmp(b, "RIFF", 4)) return -1;
    for (uint64_t at = 12; at + 8 <= len;) {
      uint32_t n = le32(b + at + 4);
      if (!memcmp(b + at, "fmt ", 4)) fmt = b[at + 8] | b[at + 9] << 8, ch = b[at + 10] | b[at + 11] << 8;
      else if (!memcmp(b + at, "data", 4)) {
        if (fmt != 3 || !ch || at + 8 + n > len) return -1;
        had[k].x = malloc(n), memcpy(had[k].x, b + at + 8, n);
        had[k].ch = ch, had[k].frames = n / (4 * ch);
        break;
      }
      at += 8 + (uint64_t)n + (n & 1);
    }
    free(b);
    if (!had[k].x) return -1;
    snprintf(had[k].path, sizeof had[k].path, "%s", path);
    ++nhad;
  }
  if (c >= had[k].ch) return -1;
  input[port].x = had[k].x + c, input[port].ch = had[k].ch, input[port].frames = had[k].frames;
  return 0;
}
static int input_raw(int first, uint32_t ports, const char* path) {
  uint32_t len;
  uint8_t* b = first >= 0 && first + ports <= IN_PORTS ? read_file(path, &len) : 0;
  if (!b) return -1;
  for (uint32_t c = 0; c < ports; ++c) input[first + c].x = (const float*)(const void*)b + c, input[first + c].ch = ports, input[first + c].frames = len / (4 * ports);
  return 0;
}
// The box's transport ("clock STATE TEMPO"): a start at frame 0, a mark every sixteenth
static uint32_t clk_state, clk_tempo;
static uint64_t clk_now, clk_end;   // the current block's first frame, and the one after it
// ... or as the case's "clock F ..." lines give it
#define MAXCK 64
static struct { unsigned long long frame; unsigned state, starts, tempo, step; } cks[MAXCK];
static int nck;
static int no_write(int h, const float* const* planes, int frames) { return (void)h, (void)planes, (void)frames, 0; }   // no stream is open
static int no_read(int h, float* const* planes, int frames) { return (void)h, (void)planes, (void)frames, 0; }
static void my_clock(struct exb_clock* c) {
  if (nck) {
    memset(c, 0, sizeof *c);
    int k = 0;
    while (k < nck && cks[k].frame < clk_end) ++k;
    if (k--) *c = (struct exb_clock){.state = cks[k].state, .starts = cks[k].starts, .tempo = cks[k].tempo, .step = cks[k].step, .step_frame = cks[k].frame, .lead = 386};
    return;
  }
  memset(c, 0, sizeof *c);
  c->state = clk_state, c->tempo = clk_tempo, c->lead = 386;
  if (clk_state != EXB_PLAY || !clk_tempo) return;
  c->starts = 1;
  c->step = (uint32_t)(clk_now * clk_tempo / 7200000u);   // a sixteenth: 48000 * 600 / (4 * tempo) frames
  c->step_frame = ((uint64_t)c->step * 7200000u + clk_tempo - 1) / clk_tempo;
}
static int my_pool_info(int slot, struct exb_pool_info* info) {
  if (slot < 0 || slot >= POOL_SLOTS || !pool[slot].pcm) return 2;
  if (info) *info = pool[slot].info;
  return 0;
}

static int no_fetch(int slot, uint32_t pos, uint32_t frames, int16_t* buf, uint32_t within) { return -1; }
static int no_fetched(int fetch) { return -1; }
static int no_fetch_end(int fetch) { return 0; }
static int my_pool_read(int slot, uint32_t pos, float* buf, int n) {
  if (!in_process || slot < 0 || slot >= POOL_SLOTS || !pool[slot].pcm || pos >= pool[slot].info.frames) return 0;
  const uint32_t ch = pool[slot].info.channels, left = pool[slot].info.frames - pos;
  if ((uint32_t)n > left) n = (int)left;
  for (uint32_t k = 0; k < (uint32_t)n * ch; ++k) buf[k] = pool[slot].pcm[pos * ch + k] / 32768.0f;
  return n;
}

static exb_fn find(void* ctx, uint32_t hash, const struct rt_exb_name* name) {
  (void)ctx;
  if (hash == exb_hash("exb_alloc") || hash == exb_hash("_Znwm") || hash == exb_hash("_Znam")) return (exb_fn)my_alloc;
  if (hash == exb_hash("exb_core")) return (exb_fn)my_core;
  if (hash == exb_hash("__cxa_pure_virtual")) return (exb_fn)abort;
  if (hash == exb_hash("exb_log")) return (exb_fn)my_log;
  if (hash == exb_hash("exb_part")) return (exb_fn)my_part;     // the service's control instance: handle 900
  if (hash == exb_hash("exb_send")) return (exb_fn)my_send;     // written to stderr
  if (hash == exb_hash("exb_pool_pcm") || hash == exb_hash("exb_pool_head")) return (exb_fn)my_pool_pcm;
  if (hash == exb_hash("exb_pool_fetch")) return (exb_fn)no_fetch;   // (every slot is whole)
  if (hash == exb_hash("exb_pool_fetched")) return (exb_fn)no_fetched;
  if (hash == exb_hash("exb_pool_fetch_end")) return (exb_fn)no_fetch_end;
  if (hash == exb_hash("exb_pool_info")) return (exb_fn)my_pool_info;
  if (hash == exb_hash("exb_pool_read")) return (exb_fn)my_pool_read;
  if (hash == exb_hash("exb_clock")) return (exb_fn)my_clock;
  if (hash == exb_hash("exb_stream_write")) return (exb_fn)no_write;
  if (hash == exb_hash("exb_stream_read")) return (exb_fn)no_read;
  exb_fn f = exb_plat_find(hash);
  if (!f) fprintf(stderr, "run_service: no import %s\n", name ? name->name : "?");
  return f;
}

#define MAXEV 16384
#define MAXVIEW 32
struct ev { uint64_t frame; uint16_t type, a; uint32_t b; uint8_t* data; uint32_t n; int inst; };
#define MAXINST 16

int main(int argc, char** argv) {
  if (argc != 4) return fprintf(stderr, "usage: run_service SERVICE.exb CASE OUT.f32\n"), 2;
  uint32_t n;
  uint8_t* file = read_file(argv[1], &n);
  if (!file) return fprintf(stderr, "run_service: cannot read %s\n", argv[1]), 2;
  struct rt_exb x;
  uint32_t detail = 0;
  int r = rt_exb_read(file, n, EXB_IF, 0xFFFFFFFFu, &x, &detail);
  if (r) return fprintf(stderr, "run_service: rt_exb_read %d detail %u\n", r, detail), 1;
  const uint32_t page = 65536;
  uint64_t bytes = exb_load_bytes(&x, page);
  uint8_t* mem = mmap(0, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  struct exb_resolver res = {0, find};
  struct exb_copy c;
  if ((r = exb_place(&x, mem, page, &res, &c, &detail))) return fprintf(stderr, "run_service: exb_place %d detail %u\n", r, detail), 1;
  uint64_t pc;
  if ((r = exb_start(&c, &pc))) return fprintf(stderr, "run_service: exb_start %d\n", r), 1;
  const struct exb_render* rd = c.render;
  if (!rd) return fprintf(stderr, "run_service: not a render blob\n"), 1;
  const uint32_t nout = x.h.out_count;
  if (nout > OUT_PORTS) return fprintf(stderr, "run_service: %u output ports\n", nout), 1;

  // the case
  FILE* cf = fopen(argv[2], "r");
  if (!cf) return fprintf(stderr, "run_service: cannot read %s\n", argv[2]), 2;
  static struct ev evs[MAXEV];
  int nev = 0, stress = 0, least = 0, nview = 0, views[MAXVIEW];
  uint32_t frames = 48000, block = 14;
  static char line[9000], hex[8200];   // a message's 4096 bytes at most (the wire's MSG)
  char w[32];
  int ninst = 1;
  while (fgets(line, sizeof line, cf)) {
    int to = 0, skip = 0;
    if (sscanf(line, "@%d %n", &to, &skip) == 1) memmove(line, line + skip, strlen(line + skip) + 1);
    unsigned long long f;
    unsigned a, b;
    if (sscanf(line, "%31s", w) != 1 || w[0] == '#') continue;
    struct ev* e = &evs[nev];
    memset(e, 0, sizeof *e), e->inst = to;
    if (!strcmp(w, "instances")) {
      if (sscanf(line, "%*s %d", &ninst) != 1 || ninst < 1 || ninst > MAXINST) return fprintf(stderr, "run_service: bad line: %s", line), 2;
    } else if (!strcmp(w, "frames")) sscanf(line, "%*s %u", &frames);
    else if (!strcmp(w, "block")) sscanf(line, "%*s %u", &block);
    else if (!strcmp(w, "stress")) stress = 1;
    else if (!strcmp(w, "least")) least = 1;
    else if (!strcmp(w, "ftz")) {
#ifdef __SSE__
      _mm_setcsr(_mm_getcsr() | 0x8040u);   // flush to zero, denormals are zero
#endif
    }
    else if (!strcmp(w, "alloc")) {
      if (sscanf(line, "%*s %d %llx", &fixed_n, &fixed_at) != 2) return fprintf(stderr, "run_service: bad line: %s", line), 2;
    }
    else if (!strcmp(w, "pool")) {   // pool SLOT FILE: a resident slot
      int slot;
      char path[600];
      if (sscanf(line, "%*s %d %599s", &slot, path) != 2 || pool_load(slot, path)) return fprintf(stderr, "run_service: bad pool line: %s", line), 2;
    }
    else if (!strcmp(w, "in")) {   // in PORT FILE CH, in PORT FILE, or in FILE
      int port;
      const char* bad = "run_service: bad in line: %s";
      char path[600];
      if (sscanf(line, "%*s %d %599s %u", &port, path, &a) == 3) {
        if (input_load(port, path, a)) return fprintf(stderr, bad, line), 2;
      } else if (sscanf(line, "%*s %d %599s", &port, path) == 2) {
        if (input_raw(port, 1, path)) return fprintf(stderr, bad, line), 2;
      } else if (sscanf(line, "%*s %599s", path) != 1 || input_raw(0, x.h.in_count, path)) return fprintf(stderr, bad, line), 2;
    }
    else if (!strcmp(w, "clock") && nck < MAXCK && sscanf(line, "%*s %llu %u %u %u %u", &cks[nck].frame, &cks[nck].state, &cks[nck].starts, &cks[nck].tempo, &cks[nck].step) == 5) ++nck;
    else if (!strcmp(w, "view") && nview < MAXVIEW && sscanf(line, "%*s %i", &views[nview]) == 1) ++nview;
    else if (!strcmp(w, "clock")) {
      if (nck < MAXCK && sscanf(line, "%*s %llu %u %u %u", &cks[nck].frame, &cks[nck].tempo, &cks[nck].state, &cks[nck].step) == 4) cks[nck].starts = (unsigned)nck + 1, ++nck;
      else if (sscanf(line, "%*s %u %u", &clk_state, &clk_tempo) != 2) return fprintf(stderr, "run_service: bad line: %s", line), 2;
    }
    else if (!strcmp(w, "param") && (r = sscanf(line, "%*s %llu %u %u %u", &f, &a, &b, &n)) >= 3) e->frame = f, e->type = EXB_EV_PARAM, e->a = (uint16_t)a, e->b = b, e->n = r == 4 ? n : b, ++nev;
    else if (!strcmp(w, "trig") && sscanf(line, "%*s %llu %u %u", &f, &a, &b) == 3) e->frame = f, e->type = EXB_EV_TRIG, e->a = (uint16_t)a, e->b = b, ++nev;
    else if (!strcmp(w, "release") && sscanf(line, "%*s %llu %u", &f, &a) == 2) e->frame = f, e->type = EXB_EV_RELEASE, e->a = (uint16_t)a, ++nev;
    else if (!strcmp(w, "reset") && sscanf(line, "%*s %llu", &f) == 1) e->frame = f, e->type = EXB_EV_RESET, ++nev;
    else if (!strcmp(w, "msg") && sscanf(line, "%*s %llu %8199s", &f, hex) == 2) {
      e->frame = f, e->type = EXB_EV_MSG, e->a = 0x3FFF;
      e->data = malloc(strlen(hex) / 2 + 1);
      for (size_t k = 0; hex[2 * k] && hex[2 * k + 1]; ++k) sscanf(hex + 2 * k, "%2hhx", &e->data[k]), e->n = (uint32_t)k + 1;
      ++nev;
    } else return fprintf(stderr, "run_service: bad line: %s", line), 2;
    if (nev == MAXEV) return fprintf(stderr, "run_service: too many events\n"), 2;
  }
  fclose(cf);

  // the shared part (init, once per loaded copy), as the runtime builds it: the wanted size, zeroed, read only after
  uint32_t sb = x.h.shared_want ? x.h.shared_want : x.h.shared_bytes;
  const void* shared = 0;
  if (rd->init) {
    void* smem = aligned_alloc(64, (sb + 63) & ~63u);
    if (!smem) return fprintf(stderr, "run_service: no memory for the shared part\n"), 1;
    memset(smem, 0, sb);
    heap = smem, heap_left = sb, in_make = 1;   // exb_alloc in init: out of the shared part (blob/exb.h rule 2)
    shared = rd->init(smem);
    in_make = 0;
    if (!shared) return fprintf(stderr, "run_service: init refused\n"), 1;
  }

  // the instances
  uint32_t ib = x.h.inst_want && !least ? x.h.inst_want : x.h.inst_bytes;
  void* insts[MAXINST];
  for (int v = 0; v < ninst; ++v) {
    void* imem = aligned_alloc(64, (ib + 63) & ~63u);
    memset(imem, 0, ib);
    heap = imem, heap_left = ib;
    struct exb_make m = {.blob_if = EXB_IF, .rate = 48000, .frames_max = block, .index = (uint32_t)v, .count = (uint32_t)ninst, .shared = shared, .mem = imem, .mem_bytes = ib, .shared_bytes = sb};
    in_make = 1, alloc_n = 0;
    void* inst = rd->make(&m);
    in_make = 0;
    if (!inst) return fprintf(stderr, "run_service: make refused\n"), 1;
    if (stress) {
      if (!rd->stress) return fprintf(stderr, "run_service: no stress()\n"), 1;
      rd->stress(inst);
    }
    insts[v] = inst;
  }

  // the parameters as the runtime holds them (block-rate values), from the header's defaults and the PARAM events
  uint16_t np = x.h.param_count;
  static float params[MAXINST][256];
  if (np > 256) return fprintf(stderr, "run_service: %u parameters\n", np), 1;
  const struct exb_param* pt = (const struct exb_param*)x.params;
  for (int v = 0; v < ninst; ++v)
    for (int k = 0; k < np; ++k) params[v][k] = pt[k].def;
  FILE* out = fopen(argv[3], "wb");
  float* il = malloc(sizeof(float) * (nout ? nout : 1) * block);
  float* o[OUT_PORTS];
  for (uint32_t c = 0; c < nout; ++c) o[c] = malloc(sizeof(float) * block);
  float* in[IN_PORTS];
  for (int c = 0; c < IN_PORTS; ++c) in[c] = calloc(block, sizeof(float));
  if (x.h.in_count > IN_PORTS) return fprintf(stderr, "run_service: %u input ports\n", x.h.in_count), 1;
  struct exb_event* be = calloc(MAXEV, sizeof *be);
  int next = 0;
  uint64_t total_ns = 0, worst_ns = 0;
  for (uint64_t at = 0; at < frames; at += block) {
    uint32_t fr = block;
    int from = next;
    while (next < nev && evs[next].frame < at + fr) ++next;
    for (int c = 0; c < x.h.in_count; ++c)
      for (uint32_t s = 0; s < fr; ++s) in[c][s] = at + s < input[c].frames ? input[c].x[(at + s) * input[c].ch] : 0.0f;
    clk_now = at, clk_end = at + fr;
    memset(il, 0, sizeof(float) * nout * block);
    uint64_t ns = 0;
    for (int v = 0; v < ninst; ++v) {
      int k = 0;
      for (int j = from; j < next; ++j) {
        struct ev* e = &evs[j];
        if (e->inst != v) continue;
        be[k] = (struct exb_event){.frame = (uint32_t)(e->frame < at ? 0 : e->frame - at), .type = e->type, .a = e->a, .b = e->b,
                                   .n = e->n, .data = e->n ? e->data : 0};
        if (e->type == EXB_EV_PARAM && e->a < np) params[v][e->a] = (float)e->b;
        ++k;
      }
      for (uint32_t c = 0; c < nout; ++c) memset(o[c], 0, sizeof(float) * block);
      struct exb_block b = {.frames = fr, .n_events = (uint32_t)k, .in = (const float* const*)in, .out = o, .events = be, .frame = at, .param = params[v]};
      struct timespec t0, t1;
      clock_gettime(CLOCK_MONOTONIC, &t0);
      in_process = 1;
      rd->process(insts[v], &b);
      in_process = 0;
      clock_gettime(CLOCK_MONOTONIC, &t1);
      ns += (uint64_t)(t1.tv_sec - t0.tv_sec) * 1000000000u + (uint64_t)t1.tv_nsec - (uint64_t)t0.tv_nsec;
      for (uint32_t s = 0; s < fr; ++s)
        for (uint32_t c = 0; c < nout; ++c) il[s * nout + c] += o[c][s];
    }
    total_ns += ns;
    if (ns > worst_ns) worst_ns = ns;
    uint32_t keep = at + fr > frames ? (uint32_t)(frames - at) : fr;
    fwrite(il, sizeof(float), (size_t)nout * keep, out);
  }
  fclose(out);
  for (int k = 0; k < nview; ++k) {
    static struct exb_view v;
    memset(&v, 0, sizeof v);
    v.lines = EXB_VIEW_LINES, v.columns = EXB_VIEW_COLUMNS;
    int got = rd->view ? rd->view(insts[0], views[k], &v) : -1;
    printf("view 0x%x %d", views[k], got);
    for (int l = 0; !got && v.kind == EXB_VIEW_TEXT && l < v.lines; ++l) printf("\t%s", v.text[l]);
    printf("\n");
  }
  // the time process() took (stderr): what the stress table reads, on the machine this runner ran on
  fprintf(stderr, "time %llu ns total, %llu ns worst block, %llu frames\n", (unsigned long long)total_ns,
          (unsigned long long)worst_ns, (unsigned long long)frames);
  return 0;
}
