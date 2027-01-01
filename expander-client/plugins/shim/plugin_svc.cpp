// SPDX-License-Identifier: GPL-3.0-or-later
// plugins/shim/plugin_svc.cpp - one upstream plugin (Plugin API 1, 2 or 3: ../../upstream/sdk/rmp) as an EXB render
// service (port plan WP8.1, D1). Compiled once per plugin, with plugin_gen.h (../describe.py) for what the plugin's
// tables and manifest say. It does for one instance what upstream's core/user/um.cpp does for one voice or one send
// slot (sidecar-firmware ace19d7), and gives the plugin the host tables of rmp_api.h and rmp_api3.h.
//
// A machine: parameters 0..15 are P1..P16 (value / 128), 16 is OUT ST; two outputs, L and R, each upstream's voice row
// (int16, after the 0.7 headroom) / 32768, on the 12-frame grid of svc::Runner. As ../../services does, so that what
// follows a machine service (kVoiceGain, the INSERT chain) treats both alike.
// An effect (or a machine with a side input): its inputs are the service's inputs, so it renders straight into the
// block, in pieces of at most 16 frames cut where events fall. An effect's outputs are the plugin's floats within
// +-1, which upstream adds to the return as they are.
//
// ../README.md says what is carried and what is not.
#include <new>

#include "plugin_gen.h"
#include "rmp/rmp_api3.h"
#include "svc.h"

extern "C" const rmp_plugin rmp_entry;

namespace {

using svc::kBlock;
using View = struct exb_view;                  // (exb_view, exb_clock and exb_pool_info are functions too)
using Clock = struct exb_clock;
using PoolInfo = struct exb_pool_info;
constexpr int kMaxBlock = 16;                  // rmp3_block.n's most
constexpr bool kEffect = RXB_EFFECT, kDirect = RXB_EFFECT || RXB_AUX;
constexpr int kInputs = RXB_IN + RXB_AUX;

const rmp3_plugin* v3() { return RXB_V3 ? (const rmp3_plugin*)rmp_entry.reserved[RMP_P_V3] : nullptr; }

// ---- the host tables
void h_log(const char* m) { exb_log(m); }      // from init, setup, voice_init and voice_attach; nothing from process()
uint32_t h_random(uint32_t* s) {               // xorshift32, as um.cpp's
  uint32_t x = *s ? *s : 2463534242u;
  x ^= x << 13, x ^= x >> 17, x ^= x << 5;
  return *s = x;
}

bool g_leaving[EXB_CORES];                     // this core is in a voice_leave: pool_info answers EMPTY
#if RXB_POOL
// Upstream's pool code is bank * 128 + row (row 1..127); expander-core's box pool numbers its slots bank * 127 + row, as
// upstream's pool rows and ../../services/dsps do. A stereo sample is played as upstream's sample RAM holds it for a
// plugin: one channel, (L + R) / 2.
int slot_of(int32_t code) {                    // 0: none
  return code > 0 && code < 1024 && (code & 127) ? (code >> 7) * 127 + (code & 127) : 0;
}
int32_t h_pool_info(int32_t code, rmp_pool_info* info) {
  const int c = exb_core();
  if (c < 0) return RMP_POOL_NOT_READY;        // make: ask again when the voice plays
  const int slot = slot_of(code);
  if (!slot || g_leaving[c]) return RMP_POOL_EMPTY;
  PoolInfo i;
  const int r = exb_pool_info(slot, &i);
  if (r) return r == 1 ? RMP_POOL_NOT_READY : RMP_POOL_EMPTY;
  if (info)
    *info = {i.frames, 1, i.rate, (uint32_t)(i.head_frames >= i.frames ? RMP_POOL_PSRAM : RMP_POOL_HEAD), i.head_frames};
  return RMP_POOL_OK;
}
int32_t h_pool_read(int32_t code, uint32_t pos, float* buf, int32_t n) {
  PoolInfo i;
  const int slot = slot_of(code);
  if (exb_core() < 0 || !slot || n <= 0 || exb_pool_info(slot, &i) || pos >= i.frames) return 0;
  if ((uint32_t)n > i.frames - pos) n = (int32_t)(i.frames - pos);
  if (i.channels < 2) return exb_pool_read(slot, pos, buf, n);
  int32_t done = 0;
  while (done < n) {
    float b[2 * 64];
    const int32_t want = n - done < 64 ? n - done : 64;
    const int32_t got = exb_pool_read(slot, pos + (uint32_t)done, b, want);
    for (int32_t k = 0; k < got; ++k) buf[done + k] = 0.5f * (b[2 * k] + b[2 * k + 1]);
    done += got > 0 ? got : 0;
    if (got < want) break;
  }
  return done;
}
#else   // no knob of the manifest picks a pool sample: the service does not ask the expander for one
int32_t h_pool_info(int32_t, rmp_pool_info*) { return exb_core() < 0 ? RMP_POOL_NOT_READY : RMP_POOL_EMPTY; }
int32_t h_pool_read(int32_t, uint32_t, float*, int32_t) { return 0; }
#endif

const rmp3_host kHost3 = {RMP3_MAGIC, sizeof(rmp3_host), 0,
                          RMP3_CAP_TRANSPORT | RMP3_CAP_ARENA | RMP3_CAP_GUARD | RMP3_CAP_STEREO | RMP3_CAP_AUDIO_IN |
                              RMP3_CAP_EFFECT | (kEffect ? (uint32_t)RMP3_CAP_BLOCK_P : 0u),
                          0, 0, 64u << 20, 0, {}};
constexpr float kRate = 48000.0f;              // a plugin is told the rate in init(), before a box has said it
const rmp_host kHost = {RXB_API, kRate, kBlock, h_log, h_random,
                        {RXB_API >= 2 ? RMP_FN(h_pool_info) : nullptr, RXB_API >= 2 ? RMP_FN(h_pool_read) : nullptr,
                         RXB_API >= 2 ? (void*)&kHost3 : nullptr}};

// ---- the shared part: init() once per loaded copy
struct Shared {
  void* part;                                  // rmp3_plugin's shared part, null without one
  uint32_t bytes;
};
constexpr uint32_t round64(uint32_t n) { return (n + 63u) & ~63u; }
void* take(uint32_t n) {                       // 64-byte aligned, out of the declared bytes; null when they are used up
  uint8_t* p = (uint8_t*)exb_alloc(n + 63);
  return p ? (void*)(((uintptr_t)p + 63) & ~(uintptr_t)63) : nullptr;
}
constexpr uint32_t shared_need(uint32_t part) { return round64(sizeof(Shared)) + 64 + (part ? round64(part) + 64 : 0); }

const void* init(void*) {
  Shared* s = (Shared*)take(sizeof(Shared));
  if (!s) return nullptr;
  s->part = nullptr, s->bytes = 0;
  if (RXB_SHARED_WANT > RXB_SHARED_MIN && (s->part = take(round64(RXB_SHARED_WANT)))) s->bytes = RXB_SHARED_WANT;
  else if (RXB_SHARED_MIN && (s->part = take(round64(RXB_SHARED_MIN)))) s->bytes = RXB_SHARED_MIN;
  if (RXB_SHARED_MIN && !s->part) return nullptr;
  if (rmp_entry.init && rmp_entry.init(&kHost) != 0) return exb_log(RXB_ID ": init refused"), nullptr;
  if (v3() && v3()->setup) {
    rmp3_setup su = {&kHost, &kHost3, s->part, s->bytes, RXB_VOICE_WANT, v3()->states ? v3()->states : 8u, kEffect ? 64 : 1};
    int32_t r = RMP3_SETUP_MORE;
    for (int k = 0; k < 100000 && r == RMP3_SETUP_MORE; ++k) r = v3()->setup(&su);
    if (r) return exb_log(RXB_ID ": setup refused"), nullptr;
  }
  return s;
}

// ---- the transport (API 3), from the box's clock
struct Transport {
  rmp3_transport t = {0, 120.0f, 60e6f / (24.0f * 120.0f), 0.0f, -1, 0.0f, 0, 0};
#if RXB_V3
  uint32_t starts = 0, tempo = 1200;
  uint64_t at = 0;                             // the stream frame t is for
  bool known = false, playing = false;

  // t for a chunk of the block that starts at stream frame `frame`. Its edges are those since the last call.
  void update(uint64_t frame) {
    Clock c;
    memset(&c, 0, sizeof c);
    ::exb_clock(&c);
    if (c.tempo) tempo = c.tempo;
    const double tick = kRate * 25.0 / tempo;                // frames a 24 ppqn tick (the tempo is in tenths of a BPM)
    const bool play = c.state == EXB_PLAY;
    uint32_t f = (play ? RMP3_T_RUNNING | RMP3_T_LOCKED : 0u) | (c.tempo ? (uint32_t)RMP3_T_CLOCKED : 0u);
    if (known && play && (c.starts != starts || !playing)) f |= RMP3_T_START;
    if (known && !play && playing) f |= RMP3_T_STOP;
    // (the frame can go back: the runtime times a new blob on frames of its own)
    const float moved = known && frame > at ? (float)((double)(frame - at) / tick) : 0.0f;
    int32_t song = -1;
    float frac = 0.0f;
    if (play) {                                // from the last mark, six ticks a sixteenth
      const double since = frame > c.step_frame ? (double)(frame - c.step_frame) / tick : 0.0;
      const int32_t whole = (int32_t)since;
      song = (int32_t)(c.step * 6u) + whole, frac = (float)(since - whole);
      if (known && playing && !(f & RMP3_T_START) && t.song_tick >= 0 &&
          (song < t.song_tick || (float)(song - t.song_tick) > moved + 2.0f))
        f |= RMP3_T_JUMP;
      t.free_tick = (float)(song % 2304) + frac;             // the box's instances agree, and run on from here
    } else {
      t.free_tick = fmodf(t.free_tick + moved, 2304.0f);
    }
    t.flags = f, t.bpm = (float)tempo / 10.0f, t.tick_us = 25e6f / (float)tempo;
    t.song_tick = song, t.song_frac = frac > 0.999f ? 0.999f : frac, t.step16 = song >= 0 ? (uint32_t)song / 6u : 0u;
    t.lead_frames = c.lead;
    starts = c.starts, at = frame, playing = play, known = true;
  }
#else   // API 1 and 2 have none
  void update(uint64_t) {}
#endif
};

struct Range { uint8_t lo, hi; };
constexpr Range kRange[16] = RXB_RANGES;
}  // namespace
#ifdef RXB_PRE
#include "presets.h"
#endif
namespace {

// ---- the plugin on one voice, or in one send slot
struct Plugin {
  void* st;
  rmp3_voice at;
  float p[16], was[16];                        // P1..P16 as last set, and as the last block had them (b->p_changed)
  bool dirty = true, live = false;
  uint32_t gen = 0;
  Transport xp;
  const uint64_t* now = nullptr;               // the stream frame of the chunk being rendered (svc::Runner)
#ifdef RXB_PRE
  struct Entry : Presets::Host {
    Plugin* m;
    int load(const uint8_t* b, int n, int16_t values[16]) override {
      const auto f = rmp_load_entry_of(&rmp_entry);
      return f ? f(m->st, b, (int32_t)n, values) : 1;
    }
  } entry;
  Presets presets;
  struct { bool on; uint8_t note, vel; uint64_t at; } held = {};   // a trig that waits for its preset
  static constexpr uint32_t kHold = 96;        // frames at most (upstream's kNoteHoldUs)
#endif

  void enter() {
    memset(st, 0, RXB_STATE_BYTES);
    if (rmp_entry.voice_init) rmp_entry.voice_init(st);
    if (v3() && v3()->voice_attach) v3()->voice_attach(st, &at);
    if (rmp_voice_fn f = RXB_API >= 2 ? rmp_voice_enter_of(&rmp_entry) : nullptr) f(st);
    dirty = true, live = false;
#ifdef RXB_PRE
    presets.reset(), held.on = false;
#endif
  }
  void restart() {                             // the box's stream came back: as a voice that leaves and starts again
    if (rmp_voice_fn f = RXB_API >= 2 ? rmp_voice_leave_of(&rmp_entry) : nullptr) {
      const int c = exb_core();
      if (c >= 0) g_leaving[c] = true;
      f(st);
      if (c >= 0) g_leaving[c] = false;
    }
    enter();
  }
  void play(int note, int vel) {
    live = true;
    if (rmp_entry.note_on) rmp_entry.note_on(st, (float)note, (float)(vel < 1 ? 1 : vel) / 127.0f);
  }
#ifdef RXB_PRE
  void report(bool trig) {
    float q[16];
    presets.report(p, trig, *now, q);
    if (rmp_entry.params) rmp_entry.params(st, q);
    dirty = false;
  }
  void again() {                               // the knobs are as they were, their preset is another
    float q[16];
    presets.params(p, *now, q);
    if (rmp_entry.params) rmp_entry.params(st, q);
  }
  void settle() {
    if (dirty) report(false);
  }
  void trig(int note, int vel) {
    report(true);
    if (presets.loading()) held = {true, (uint8_t)note, (uint8_t)vel, *now}, live = true;
    else held.on = false, play(note, vel);
  }
  void fire() {
    if (held.on) held.on = false, play(held.note, held.vel);
  }
  void tick() {                                // before a block is rendered
    if (presets.tick(p, *now)) again();
    if (held.on && (!presets.loading() || *now - held.at >= kHold)) fire();
  }
#else
  void settle() {                              // upstream's params() of a report; an effect's knobs are b->p only
    if (dirty && !kEffect && rmp_entry.params) rmp_entry.params(st, p);
    dirty = false;
  }
  void trig(int note, int vel) { settle(), play(note, vel); }
  void fire() {}
  void tick() {}
#endif
  void event(const svc::Ev& e) {
    if (e.type == EXB_EV_PARAM) {
      if (e.a < 16) p[e.a] = (float)e.b * (1.0f / 128.0f), dirty = true;
#ifdef RXB_PRE
      presets.knob(e.a);
#endif
    } else if (e.type == EXB_EV_TRIG) {
      trig((int)e.a, (int)e.b);
    } else if (e.type == EXB_EV_RELEASE) {
      settle();
      fire();                                  // (a trig that waits plays first)
      if (live && rmp_entry.note_off) rmp_entry.note_off(st);
    } else if (e.type == EXB_EV_RESET) {
      restart();
    }
  }
  void msg(int, const uint8_t* d, int n) {     // Library's, about presets
#ifdef RXB_PRE
    if (presets.msg(d, n, p, *now)) again();
#else
    (void)d, (void)n;
#endif
  }
#ifdef RXB_PRE
  bool sounding() const { return live || presets.busy(); }
#else
  bool sounding() const { return live; }
#endif

  // n frames of the plugin's own floats; r null: a mono route
  void block(float* l, float* r, int n, const float* const* in) {
#if RXB_V3
    rmp3_block b;
    memset(&b, 0, sizeof b);
    b.size = sizeof b, b.n = n, b.gen = gen++, b.place = at.place, b.transport = &xp.t;
    b.flags = (r ? 0u : (uint32_t)RMP3_B_MONO_OUT) | (kEffect ? (uint32_t)RMP3_B_WET_ONLY : 0u);
    b.out[0] = l, b.out[1] = r;
    for (int k = 0; k < RXB_IN && k < 2; ++k) b.in[k] = in[k];
    for (int k = 0; k < RXB_AUX && k < 2; ++k) b.aux[k] = in[RXB_IN + k];
    if (kEffect) {
      b.p = p;
      for (int k = 0; k < 16; ++k)
        if (p[k] != was[k]) b.p_changed |= 1u << k, was[k] = p[k];
    }
    v3()->render(st, &b);
#else
    (void)in, (void)r;
    rmp_entry.render(st, l, n);
#endif
  }
  static float unit(float x) { return x == x ? (x > 1.0f ? 1.0f : x < -1.0f ? -1.0f : x) : 0.0f; }   // a NaN: 0

  // svc::Runner's: 12 frames of a machine as upstream's rows
  bool render(int16_t* rl, int16_t* rr, bool st_out) {
    tick();
    if (!live) {                               // silent until its first trig
      memset(rl, 0, kBlock * sizeof *rl), memset(rr, 0, kBlock * sizeof *rr);
      return false;
    }
    if (now) xp.update(*now);
    float l[kBlock], r[kBlock];
    const bool two = RXB_STEREO && st_out;
    block(l, two ? r : nullptr, kBlock, nullptr);
    for (int i = 0; i < kBlock; ++i) {
      rl[i] = svc::clip16(unit(l[i]) * 0.7f * 32767.0f);
      rr[i] = two ? svc::clip16(unit(r[i]) * 0.7f * 32767.0f) : rl[i];
    }
    return true;
  }
};

struct Inst {
  svc::Runner<Plugin> run;
};

// Straight into the block: an effect, or a machine with a side input
int process_direct(Inst* x, const exb_block* b) {
  Plugin& m = x->run.m;
  svc::enter(&x->run.ctx);
  const bool two = kEffect ? RXB_STEREO : RXB_STEREO && b->param && b->param[svc::kOutSt] >= 8192.0f;
  const uint32_t most = kEffect ? kMaxBlock : kBlock;
  uint32_t e = 0;
  for (uint32_t f = 0; f < b->frames;) {
    x->run.next = b->frame + f;                // (m.now)
    for (; e < b->n_events && b->events[e].frame <= f; ++e) {
      const exb_event& v = b->events[e];
      if (v.type == EXB_EV_MSG) m.msg(v.a, (const uint8_t*)v.data, (int)v.n);
      else m.event({b->frame + f, v.type, v.a, v.b});
    }
    m.settle();
    m.tick();
    uint32_t n = b->frames - f < most ? b->frames - f : most;
    if (e < b->n_events && b->events[e].frame - f < n) n = b->events[e].frame - f;
    float* l = b->out[0] + f;
    float* r = b->out[1] + f;
    if (kEffect || m.live) {
      const float* in[kInputs + 1];
      for (int k = 0; k < kInputs; ++k) in[k] = b->in[k] + f;
      m.xp.update(b->frame + f);
      m.block(l, two ? r : nullptr, (int)n, in);
      for (uint32_t i = 0; i < n; ++i) {
        l[i] = Plugin::unit(l[i]), r[i] = two ? Plugin::unit(r[i]) : l[i];
        if (!kEffect) l[i] = svc::clip16(l[i] * 0.7f * 32767.0f) * svc::kRow, r[i] = svc::clip16(r[i] * 0.7f * 32767.0f) * svc::kRow;
      }
    }
    f += n;
  }
  return kEffect || m.sounding();
}

int process(void* inst, const exb_block* b) {
  Inst* x = static_cast<Inst*>(inst);
  return kDirect ? process_direct(x, b) : x->run.process(b);
}

const exb_param kParamTable[] = RXB_PARAMS;

constexpr uint32_t inst_need(uint32_t arena) {
  return round64(sizeof(Inst)) + 64 + round64(RXB_STATE_BYTES) + 64 + (arena ? round64(arena) + 64 : 0);
}
constexpr uint32_t kInstLeast = inst_need(RXB_VOICE_MIN), kInstWant = inst_need(RXB_VOICE_WANT);

void* make(const exb_make* m) {
  if (m->rate != (uint32_t)kRate) return exb_log(RXB_ID ": 48000 Hz only"), nullptr;
  void* mem = take(sizeof(Inst));
  if (!mem) return nullptr;
  Inst* x = new (mem) Inst;
  Plugin& g = x->run.m;
  x->run.ctx.seed();
  const Shared* s = (const Shared*)m->shared;
  const uint32_t arena = m->mem_bytes >= kInstWant ? RXB_VOICE_WANT : RXB_VOICE_MIN;
  g.st = take(round64(RXB_STATE_BYTES));
  g.at = {s->part, arena ? take(round64(arena)) : nullptr, s->bytes, arena, kEffect ? 64 : 1, kEffect ? -1 : (int32_t)m->index,
          kEffect ? (int32_t)m->index : -1, kEffect ? RMP3_AT_SEND : RMP3_AT_VOICE};
  if (!g.st || (arena && !g.at.arena)) return nullptr;
  for (int k = 0; k < 16; ++k) g.p[k] = (float)kParamTable[k].def * (1.0f / 128.0f), g.was[k] = -1.0f;
  g.now = &x->run.next;
#ifdef RXB_PRE
  g.entry.m = &g, g.presets.init(&g.entry);
#endif
  g.enter();
  return x;
}

// The dearest state (Q32), as stress/<id>.json gives it: its knobs, a held note, and blocks to render first where a
// plugin fills up slowly (the runtime then times a second from there). Without a file: the defaults and a held note.
void stress(void* inst) {
  static const uint8_t worst[16] = RXB_STRESS_P;
  Plugin& m = static_cast<Inst*>(inst)->run.m;
  for (int k = 0; k < 16; ++k) m.p[k] = worst[k];
  m.dirty = true;
  if (kEffect) return;                         // the runtime feeds noise into its inputs
  m.event({0, EXB_EV_TRIG, RXB_STRESS_NOTE, 127});
  float l[kBlock], r[kBlock];
  const float zero[kBlock] = {}, *in[kInputs + 1];
  for (int k = 0; k < kInputs; ++k) in[k] = zero;
  for (int k = 0; k < RXB_STRESS_BLOCKS; ++k) m.block(l, RXB_STEREO ? r : nullptr, kBlock, in);
}

// ---- view(): the plugin's own views (0..255), and from 0x1000 what an EXB's tables have no room for, so that whoever
// draws the page needs no other file (README.md, "The page"):
//   0x1000          name, short name, id, version, licence, page2, page2_title, preset_ext
//   0x1001          max_voices, pitch (note or none), compatible_from
//   0x1100 + k      P(k+1): short label, look, text, how many names (all text; the numbers as in tools/rmp_pack.py)
//   0x2000 + k*256 + j   P(k+1)'s names 8j .. 8j+7
// and where the manifest has type_labels (mdkit: P1..P8 are named after TYPE, and TYPE's names after ENGINE):
//   0x1200          the TYPE knob's number, the number of the knob that picks its list (0 none), the numbers of the knobs whose
//                   labels follow, then the lists' lengths, six a line
//   0x1300 + s      set s: the followers' labels, one a line: the short name in 5 columns, then the long; empty: no label.
//                   s counts through the names of all the lists, the first list's first
//   0x3000 + l*256 + j   list l's names 8j .. 8j+7
struct Label { char name[8]; uint8_t look, text; uint16_t first, count; };
const char* const kInfo[8] = RXB_INFO;
const Label kLabels[16] = RXB_LABELS;
const char* const kNames[] = RXB_NAMES;

const char* const kInfo2[3] = RXB_INFO2;
#if RXB_TYPE_SETS
const uint8_t kTypeCounts[RXB_TYPE_LISTS] = RXB_TYPE_COUNTS;
const char* const kTypeNames[RXB_TYPE_SETS] = RXB_TYPE_NAMES;
const char* const kTypeLabels[RXB_TYPE_SETS * RXB_TYPE_PARAMS_N] = RXB_TYPE_LABELS;
#endif

void put(View* v, int line, const char* s) {
  int i = 0;
  for (; i < 32 && s[i]; ++i) v->text[line][i] = s[i];
  v->text[line][i] = 0;
}
void put(View* v, int line, unsigned x) {
  char b[8];
  int i = 7;
  b[i] = 0;
  do b[--i] = (char)('0' + x % 10), x /= 10; while (x && i);
  put(v, line, b + i);
}
int view(void* inst, int id, View* v) {
  if (id >= 0 && id < 256) {
#if RXB_V3
    static_assert(sizeof(rmp3_view) == sizeof(View), "the two views are laid out alike");
    if (v3()->view) return v3()->view(static_cast<Inst*>(inst)->run.m.st, id, (rmp3_view*)v);
#endif
    return -1;
  }
  (void)inst;
  v->kind = EXB_VIEW_TEXT, v->selected = 255, v->lines = 0;
  if (id == 0x1000) {
    for (; v->lines < 8; ++v->lines) put(v, v->lines, kInfo[v->lines]);
    return 0;
  }
  if (id >= 0x1100 && id < 0x1110) {
    const Label& k = kLabels[id - 0x1100];
    put(v, 0, k.name), put(v, 1, k.look), put(v, 2, k.text), put(v, 3, k.count);
    v->lines = 4;
    return 0;
  }
  if (id >= 0x2000 && id < 0x3000) {
    const Label& k = kLabels[(id >> 8) & 15];
    for (int j = (id & 255) * 8; v->lines < 8 && j < k.count; ++j, ++v->lines) put(v, v->lines, kNames[k.first + j]);
    return v->lines ? 0 : -1;
  }
  if (id == 0x1001) {
    for (; v->lines < 3; ++v->lines) put(v, v->lines, kInfo2[v->lines]);
    return 0;
  }
#if RXB_TYPE_SETS
  if (id == 0x1200) {
    put(v, 0, (unsigned)RXB_TYPE_KNOB), put(v, 1, (unsigned)RXB_TYPE_FOLLOWS), put(v, 2, RXB_TYPE_PARAMS);
    v->lines = 3;
    int at = 0;
    for (int l = 0; l < RXB_TYPE_LISTS; ++l) {   // "8 9 13": up to 6 a line
      if (l % 6 == 0) at = 0, ++v->lines;
      else v->text[v->lines - 1][at++] = ' ';
      const unsigned n = kTypeCounts[l];
      if (n >= 10) v->text[v->lines - 1][at++] = (char)('0' + n / 10);
      v->text[v->lines - 1][at++] = (char)('0' + n % 10), v->text[v->lines - 1][at] = 0;
    }
    return 0;
  }
  if (id >= 0x1300 && id < 0x1300 + RXB_TYPE_SETS) {
    for (; v->lines < RXB_TYPE_PARAMS_N; ++v->lines) put(v, v->lines, kTypeLabels[(id - 0x1300) * RXB_TYPE_PARAMS_N + v->lines]);
    return 0;
  }
  if (id >= 0x3000 && id < 0x3000 + 256 * RXB_TYPE_LISTS) {
    int first = 0;
    const int l = (id >> 8) & 15;
    for (int k = 0; k < l; ++k) first += kTypeCounts[k];
    for (int j = (id & 255) * 8; v->lines < 8 && j < kTypeCounts[l]; ++j, ++v->lines) put(v, v->lines, kTypeNames[first + j]);
    return v->lines ? 0 : -1;
  }
#endif
  return -1;
}

const exb_render kRender = {EXB_IF, init, make, process, stress, view};

}  // namespace

EXB_DESC = {.name = RXB_NAME, .version = RXB_VERSION, .kind = EXB_KIND_RENDER, .in_count = kInputs, .out_count = 2, .queue = 64,
            .inst_bytes = kInstLeast, .shared_bytes = shared_need(RXB_SHARED_MIN),
            .inst_want = kInstWant > kInstLeast ? kInstWant : 0,
            .shared_want = RXB_SHARED_WANT > RXB_SHARED_MIN ? shared_need(RXB_SHARED_WANT) : 0, .latency = RXB_LATENCY};
EXB_PORTS = {
#if RXB_IN
    {"IN L", 0},
#if RXB_IN > 1
    {"IN R", EXB_PORT_PAIR},
#endif
#endif
#if RXB_AUX
    {"SIDE L", 0},
#if RXB_AUX > 1
    {"SIDE R", EXB_PORT_PAIR},
#endif
#endif
    {"OUT L", 0}, {"OUT R", EXB_PORT_PAIR}};
EXB_PARAMS = RXB_PARAMS;
EXB_ENTRY { return &kRender; }
