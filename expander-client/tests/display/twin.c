// SPDX-License-Identifier: GPL-3.0-or-later
// tests/display/twin.c - see twin.h. The EXB is loaded by the expander runtime's own loader; the runtime's calls are
// stood in for. A message is a step of its own, and a draw() follows where the run draws.
#define _GNU_SOURCE
#include "twin.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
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
int plat_guard_call(void (*fn)(void*), void* arg, uint64_t* pc) { return (void)pc, fn(arg), 0; }

#define DIE(...) (fprintf(stderr, "twin: " __VA_ARGS__), fputc('\n', stderr), exit(1))
#define ME 300
enum { LINE = 128, LINES = 4096 };

static struct exb_copy copy;
static struct rt_exb x;
static const void* shared;
static void* inst;
static struct exb_canvas canvas;
static uint64_t now_us;
static int down, px, py, in_handler;
static uint16_t* first;                       // the first picture ever
static int frames, bad_frames, bad_lines, lines[2];
static char line[2][LINES][LINE];
static double worst_step, worst_draw, first_draw;
static uint32_t steps, step_us[1024];           // how many took so many microseconds

static uint8_t* heap;
static uint64_t heap_left, heap_most;
static void new_heap(uint64_t n) { heap = calloc(1, n + 64), heap_left = n, heap = (uint8_t*)(((uintptr_t)heap + 63) & ~(uintptr_t)63); }
static void* my_alloc(size_t n) {
  uint64_t take = ((uint64_t)n + 15u) & ~(uint64_t)15u;
  if (take > heap_left) return 0;
  void* p = heap;
  heap_most += take;
  return heap += take, heap_left -= take, p;
}
static void add_line(int who, const char* s, int n) {
  char* to = line[who][lines[who]++ % LINES];
  if (n >= LINE) n = LINE - 1;
  memcpy(to, s, (size_t)n), to[n] = 0;
}
static int my_part(int req, int part, int* f, int* n) { return (void)req, (void)part, (void)f, (void)n, -1; }   // every line comes to the mod
static int my_tell(const void* d, int n) {
  const uint8_t* b = d;
  for (int i = 0; i < n; ++i)
    if (b[i] > 127) DIE("a byte of eight bits to the mod");
  if (b[0] == 0x60) add_line(1, (const char*)b + 2, n - 2);
  return 0;
}
static void my_log(const char* s) { add_line(1, s, (int)strlen(s)); }       // (its own settings' lines: display_svc.cpp)
static int my_get(int scope, int key, void* b, int cap) { return (void)scope, (void)key, (void)b, (void)cap, -1; }
static int my_put(int scope, int key, const void* d, int n) { return (void)scope, (void)key, (void)d, (void)n, 0; }
static int my_int(int a) { return (void)a, 0; }
static int my_dirty(void) { return 0; }
static int no_web(int client, const void* d, int n) { return (void)client, (void)d, (void)n, 0; }
static void my_clock(struct exb_clock* c) { memset(c, 0, sizeof *c); }
static int my_send(int i, int t, int a, int b, const void* d, int n, int delay) { return (void)i, (void)t, (void)a, (void)b, (void)d, (void)n, (void)delay, -1; }
static exb_fn find(void* ctx, uint32_t hash, const struct rt_exb_name* name) {
  static const struct { const char* n; exb_fn f; } own[] = {
    {"exb_alloc", (exb_fn)my_alloc}, {"exb_part", (exb_fn)my_part}, {"exb_wake", (exb_fn)my_int}, {"exb_clock", (exb_fn)my_clock},
    {"exb_log", (exb_fn)my_log}, {"exb_tell", (exb_fn)my_tell}, {"exb_send", (exb_fn)my_send}, {"exb_rec_get", (exb_fn)my_get},
    {"exb_rec_put", (exb_fn)my_put}, {"exb_panel_show", (exb_fn)my_int}, {"exb_panel_blank", (exb_fn)my_int}, {"exb_panel_dirty", (exb_fn)my_dirty}, {"exb_web", (exb_fn)no_web}};
  (void)ctx;
  for (size_t i = 0; i < sizeof own / sizeof *own; ++i)
    if (exb_hash(own[i].n) == hash) return own[i].f;
  exb_fn f = exb_plat_find(hash);
  if (!f) DIE("no import %s", name ? name->name : "?");
  return f;
}
static double us(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec * 1e6 + (double)t.tv_nsec * 1e-3;
}

static void step(const struct exb_event* e, uint32_t n) {
  struct exb_step s = {.n_events = n, .events = e, .now_us = now_us};
  double t = us();
  copy.control->step(inst, &s);
  t = us() - t;
  if (t > worst_step) worst_step = t;
  ++steps, ++step_us[t < 1023 ? (int)t : 1023];
}
static void draw(void) {
  double t = us();
  copy.control->draw(inst, &canvas);
  t = us() - t;
  if (!first_draw) first_draw = t;
  else if (t > worst_draw) worst_draw = t;
  step(0, 0);                                  // takes its lines
}
static void make(void) {
  new_heap(x.h.inst_bytes);
  heap_most = 0;
  struct exb_make mk = {.blob_if = EXB_IF, .rate = 48000, .step_us = 100, .count = 1, .shared = shared, .mem = heap, .mem_bytes = x.h.inst_bytes};
  if (!(inst = copy.control->make(&mk))) DIE("make refused");
}
static void show(void) {
  struct exb_event e = {.type = EXB_EV_PANEL, .b = 1};
  memset(canvas.pixels, 0, (size_t)canvas.stride * canvas.height);
  step(0, 0), step(&e, 1);
}

void twin_open(const char* path) {
  FILE* f = fopen(path, "rb");
  static uint8_t file[4 << 20];
  uint32_t n = f ? (uint32_t)fread(file, 1, sizeof file, f) : 0, detail = 0;
  if (rt_exb_read(file, n, EXB_IF, 0xFFFFFFFFu, &x, &detail)) DIE("cannot read %s", path);
  uint8_t* mem = mmap(0, exb_load_bytes(&x, 65536), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  struct exb_resolver res = {0, find};
  uint64_t pc;
  if (exb_place(&x, mem, 65536, &res, &copy, &detail) || exb_start(&copy, &pc) || !copy.control) DIE("cannot start it");
  new_heap(x.h.shared_bytes);
  shared = copy.control->init(heap);
  setenv("SHOT_NOFRAMES", "1", 1);
}
void twin_size(int w, int h) {
  canvas = (struct exb_canvas){.width = (uint32_t)w, .height = (uint32_t)h, .stride = (uint32_t)w * 2, .format = EXB_PIX_RGB565,
                               .pixels = calloc((size_t)w * h, 2)};
  make(), show(), draw();
  first = malloc((size_t)w * h * 2);
  memcpy(first, canvas.pixels, (size_t)w * h * 2);
}

// While the run's own handler is at work, what it says comes from a command of the page's: the service's page has not
// given that command yet, so it is told afterwards.
static struct { int n; uint8_t* d; } later[4096];
static int laters;
static void message(int from, const void* d, int n) {
  if (in_handler) {
    if (laters == 4096) DIE("too much at once");
    later[laters].n = from ? -n : n, later[laters].d = malloc((size_t)n), memcpy(later[laters++].d, d, (size_t)n);
    return;
  }
  struct exb_event e = {.type = EXB_EV_MSG, .a = (uint16_t)(from ? ME + 1 : 0x3FFF), .n = (uint32_t)n, .data = d};
  step(&e, 1);
}
void twin_message(const void* d, int n) { message(0, d, n); }
int exb_send(int to, int type, int a, int b, const void* d, int n, int delay) {
  (void)type, (void)a, (void)b, (void)delay;
  if (to != ME) DIE("a view to %d", to);
  return message(1, d, n), 0;
}
void twin_hook(int n, int args, const int* a) {
  uint8_t m[3 + 24] = {0x7F, 1, (uint8_t)n};
  memcpy(m + 3, a, (size_t)args * 4);
  twin_message(m, 3 + args * 4);
}
static void touch(int what, int finger, int tx, int ty) {
  struct exb_event e = {.type = EXB_EV_TOUCH, .a = (uint16_t)what, .b = (uint32_t)(tx & 0xFFFF) | (uint32_t)ty << 16, .n = (uint32_t)finger};
  step(&e, 1);
}
void twin_finger2(int on, int tx, int ty) { touch(on ? 1 : 2, 1, tx, ty); }

void twin_tick(int ms) { now_us += (uint64_t)ms * 1000; }
void twin_handler(int d, int tx, int ty) {
  if (d != down || (d && (tx != px || ty != py))) touch(d ? (down ? 1 : 0) : 2, 0, tx, ty);
  down = d, px = tx, py = ty;
  step(0, 0);
  in_handler = 1;
}
void twin_handled(void) {
  in_handler = 0;
  draw();
  for (int i = 0; i < laters; ++i) message(later[i].n < 0, later[i].d, abs(later[i].n)), free(later[i].d);
  laters = 0;
}
void twin_refresh(void) {
  twin_hook(32, 0, 0);
  draw();
}
void twin_command(const char* c) { add_line(0, c, (int)strlen(c)); }

static void ppm(const char* name, const char* who, const uint16_t* p) {
  char f[512];
  snprintf(f, sizeof f, "%s.%s.ppm", name, who);
  FILE* o = fopen(f, "wb");
  if (!o) return;
  fprintf(o, "P6 %u %u 255\n", canvas.width, canvas.height);
  for (uint32_t i = 0; i < canvas.width * canvas.height; ++i)
    fputc(p[i] >> 11 << 3, o), fputc((p[i] >> 5 & 63) << 2, o), fputc((p[i] & 31) << 3, o);
  fclose(o);
}
void twin_frame(const char* name, const uint16_t* theirs, int w, int h) {
  const uint16_t* ours = canvas.pixels;
  int n = 0, at = 0;
  ++frames;
  for (int i = 0; i < w * h; ++i)
    if (ours[i] != theirs[i] && !n++) at = i;
  if (n) {
    if (++bad_frames <= 20) printf("TWIN %s: %d pixels differ, the first at %d,%d\n", name, n, at % w, at / w), ppm(name, "theirs", theirs), ppm(name, "ours", ours);
  }
  static int seen;
  for (; seen < lines[0] || seen < lines[1]; ++seen) {
    const char* a = seen < lines[0] ? line[0][seen % LINES] : "(none)";
    const char* b = seen < lines[1] ? line[1][seen % LINES] : "(none)";
    if (strcmp(a, b) && ++bad_lines <= 20) printf("TWIN %s: command %d is \"%s\", Display's \"%s\"\n", name, seen, a, b);
  }
}
int twin_close(void) {
  uint64_t used = heap_most;
  if (frames < 100 || !lines[0]) DIE("the run said nothing: %d pictures, %d commands", frames, lines[0]);
  // An instance made after this one, of the same loaded copy, starts from nothing: its first picture is the first one's
  now_us = 0;
  make(), show(), draw();
  int again = memcmp(first, canvas.pixels, (size_t)canvas.stride * canvas.height) != 0;
  if (again) printf("TWIN a second instance's first picture is not the first's\n");
  printf("twin: %d pictures, %d differ; %d commands, %d differ; second instance %s\n", frames, bad_frames, lines[0], bad_lines,
         again ? "DIFFERS" : "ok");
  int most = 0;
  for (uint32_t n = 0; n < steps - steps / 1000; ) n += step_us[most++];
  printf("twin: first draw %.1f ms, longest after it %.1f ms; of %u steps all but one in 1000 under %d us, longest %.0f us; "
         "%u KB of an instance's %u used\n", first_draw / 1000, worst_draw / 1000, steps, most, worst_step, (unsigned)(used >> 10), x.h.inst_bytes >> 10);
  return bad_frames || bad_lines || again;
}
