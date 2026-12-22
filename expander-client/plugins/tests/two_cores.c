// SPDX-License-Identifier: GPL-3.0-or-later
// tests/two_cores.c - two instances of one loaded copy, rendered at the same time as the expander's two render cores render them:
// each must give what it gives alone. For a plugin that keeps something it needs during a render in a global
// (Noise Plethora: shim/audio_cores.cpp).
//   two_cores SERVICE.exb PARAM:VALUE,... PARAM:VALUE,... [BLOCKS]
// Each instance gets its own parameters and a trig. First each plays alone, one after the other; then, on fresh instances
// of a fresh copy, both at once, block after block for as long. The runner and its loader are ../../tests/refs/run_service.c's.
#define main run_service_main
#include "../../tests/refs/run_service.c"
#undef main
#include <stdatomic.h>
#include <threads.h>   // (not pthread.h: it takes the runtime's own sched.h for the system's)

enum { N = 24 };
struct side { const struct exb_render* rd; void* inst; const char* params; int core, blocks; float* out; };
static atomic_int at_gate, open_gate;

static int play(void* arg) {
  struct side* s = arg;
  static _Thread_local struct exb_event ev[20];
  static _Thread_local float param[32], l[N], r[N];
  int n = 0;
  for (const char* p = s->params; *p;) {
    int k, v, used;
    if (sscanf(p, "%d:%d%n", &k, &v, &used) != 2) break;
    ev[n++] = (struct exb_event){.type = EXB_EV_PARAM, .a = (uint16_t)k, .b = (uint32_t)v * 128u}, param[k & 31] = (float)v * 128.0f;
    p += used + (p[used] == ',');
  }
  ev[n++] = (struct exb_event){.type = EXB_EV_TRIG, .a = 60, .b = 127};
  float* o[2] = {l, r};
  const float* in[1] = {0};
  if (at_gate >= 0) for (++at_gate; !open_gate;) {}
  for (int k = 0; k < s->blocks; ++k) {
    struct exb_block b = {.frames = N, .n_events = k ? 0u : (uint32_t)n, .in = in, .out = o, .events = ev, .frame = (uint64_t)k * N, .param = param};
    in_process = s->core;
    s->rd->process(s->inst, &b);
    in_process = 0;
    memcpy(s->out + k * N, l, sizeof l);
  }
  return 0;
}

static const struct exb_render* load(const uint8_t* file, uint32_t n, struct rt_exb* x) {
  uint32_t detail = 0;
  static struct exb_copy c;
  struct exb_resolver res = {0, find};
  uint64_t pc;
  if (rt_exb_read(file, n, EXB_IF, 0xFFFFFFFFu, x, &detail)) return 0;
  uint8_t* mem = mmap(0, exb_load_bytes(x, 65536), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  return exb_place(x, mem, 65536, &res, &c, &detail) || exb_start(&c, &pc) ? 0 : c.render;
}
static void* make(const struct exb_render* rd, const struct rt_exb* x, const void* shared, uint16_t index) {
  uint32_t ib = x->h.inst_want ? x->h.inst_want : x->h.inst_bytes;
  // the same memory for an instance in both rounds: several plugins seed their noise by their state's address
  static uint8_t* mem[2];
  if (!mem[index]) mem[index] = malloc(ib + 64);
  heap = memset(mem[index], 0, ib + 64), heap_left = ib;
  struct exb_make m = {.blob_if = EXB_IF, .rate = 48000, .frames_max = N, .index = index, .count = 2, .shared = shared, .mem = heap, .mem_bytes = ib};
  in_make = 1;
  void* i = rd->make(&m);
  in_make = 0;
  return i;
}

int main(int argc, char** argv) {
  if (argc < 4) return fprintf(stderr, "usage: two_cores SERVICE.exb PARAMS PARAMS [BLOCKS]\n"), 2;
  const int blocks = argc > 4 ? atoi(argv[4]) : 4000;
  uint32_t n;
  uint8_t* file = read_file(argv[1], &n);
  if (!file) return 2;
  float* got[2][2];
  for (int together = 0; together < 2; ++together) {
    struct rt_exb x;
    const struct exb_render* rd = load(file, n, &x);
    if (!rd) return fprintf(stderr, "two_cores: %s does not load\n", argv[1]), 1;
    heap = calloc(1, x.h.shared_bytes + 64), heap_left = x.h.shared_bytes, in_make = 1;
    const void* shared = rd->init ? rd->init(heap) : 0;
    in_make = 0;
    struct side s[2];
    for (int k = 0; k < 2; ++k)
      s[k] = (struct side){rd, make(rd, &x, shared, (uint16_t)k), argv[2 + k], k + 1, blocks, got[together][k] = calloc((size_t)blocks * N, sizeof(float))};
    if (!s[0].inst || !s[1].inst) return fprintf(stderr, "two_cores: make refused\n"), 1;
    if (!together) {
      at_gate = -1;
      play(&s[0]), play(&s[1]);
      continue;
    }
    at_gate = 0;
    thrd_t t[2];
    for (int k = 0; k < 2; ++k)
      if (thrd_create(&t[k], play, &s[k]) != thrd_success) return 1;
    while (at_gate < 2) {}
    open_gate = 1;
    for (int k = 0; k < 2; ++k) thrd_join(t[k], 0);
  }
  int bad = 0;
  for (int k = 0; k < 2; ++k) {
    long differ = 0;
    float peak = 0;
    for (long i = 0; i < (long)blocks * N; ++i) {
      differ += got[0][k][i] != got[1][k][i];
      if (fabsf(got[0][k][i]) > peak) peak = fabsf(got[0][k][i]);
    }
    printf("instance %d: %ld of %ld samples differ, peak %.3f\n", k, differ, (long)blocks * N, (double)peak);
    bad |= differ != 0 || peak < 0.01f;
  }
  return bad;
}
