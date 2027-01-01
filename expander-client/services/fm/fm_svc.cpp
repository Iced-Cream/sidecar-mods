// SPDX-License-Identifier: GPL-3.0-or-later
// services/fm/fm_svc.cpp - 6-OP FM as a render service (port plan WP1.1). Replaces, for this machine,
// sidecar-firmware ace19d7: core/voices.cpp (voices_init's FM setup, fm_select, voice_report's FM path, fm_note_on,
// voice_note_off's and render_voices' FM parts, soft_out) and core/poly.cpp's chord pool (set_voice, knobs, start,
// play_trig, take_trig's trig part, note_off, silence, render_add). The engine (rytm::FmMachine over Plaits' six-op
// engine) is upstream's, unchanged, in upstream/engines/Plaits.
//
// Parameters, as the Rytm's 6-OP FM page: P1 PAT P2 TIM P3 MOR P4 DEC P5 LPG P6 TUN P7 LEV P8 LEN / P13 CHD P14 INV
// P15 SPR P16 VOI (the chord, core/poly.h); P9..P12 unused.
//
// Chords. Upstream's pool holds 24 notes for all voices, 6 a voice at most. Here each instance has its own 6 when the
// runtime grants the instance's wanted memory (inst_want: the six notes' engines and their Plaits scratch); with the
// least (inst_bytes), a chord trig plays its root as the mono note, as upstream with no pool. Steals within the
// instance follow upstream's order (the same pitch, then a free note, then the oldest released, then the oldest).
// The pool's live binding (the Rytm's CHRO pads on MIDI), the sequencer's and the arpeggiator's notes are the control
// services' (WP3.2a); they reach this service as TRIG and RELEASE events.
//
// The project's FM list (upstream's dxlib) is LIBRARY's; each instance asks it for the whole (../common/preset_list.h; a row
// is a packed DX7 voice, an empty one or one whose bank is not on the card is silent). A new instance's first events wait for
// it, 200 ms at most.
//   'F' 'Q'                   LIBRARY asks what plays; answered with 'F' 'V' PAT k1..k7, P2..P8 as they sound
#include <new>

#include "preset_list.h"
#include "svc.h"
#include "look.h"
// the shim's user_data.h first: fm_machine.h's own quoted include would find the engines' copy beside it, a second
// fm_user_bank the six-op engine never sees (the service then plays ROM voice 0 whatever PAT says)
#include "plaits/user_data.h"
#include "fm_machine.h"
#include "plaits/resources.h"
#include "stmlib/utils/buffer_allocator.h"

namespace {

constexpr int kRomVoices = 96;     // presets/dx7_lib.h
constexpr int kPerVoice = 6;       // core/poly.h
constexpr float kHeadAtkMs = 3.0f, kHeadRelMs = 15.0f;

// core/poly.cpp's chords
constexpr int kChords = 16, kInvs = 4, kSprs = 3, kVoiMax = 6;
struct Def {
  uint8_t n;
  int8_t iv[5];
};
const Def kDefs[kChords] = {
    {1, {0}},           {3, {0, 4, 7}},      {3, {0, 3, 7}},         {3, {0, 2, 7}},
    {3, {0, 5, 7}},     {4, {0, 4, 7, 10}},  {4, {0, 4, 7, 11}},     {4, {0, 3, 7, 10}},
    {3, {0, 3, 6}},     {3, {0, 4, 8}},      {4, {0, 4, 7, 9}},      {4, {0, 3, 7, 9}},
    {5, {0, 4, 7, 10, 14}}, {4, {0, 4, 7, 14}}, {5, {0, 3, 7, 10, 14}}, {2, {0, 7}},
};
struct Chord {
  int chd, inv, spr, voi;
};
int idx(float p, int n) {
  int v = (int)p;
  return v >= 0 && v < n ? v : 0;
}
void sort_unique(int* t, int* m) {
  for (int i = 1; i < *m; ++i)
    for (int j = i; j > 0 && t[j - 1] > t[j]; --j) {
      int x = t[j];
      t[j] = t[j - 1], t[j - 1] = x;
    }
  int k = 0;
  for (int i = 0; i < *m; ++i)
    if (k == 0 || t[i] != t[k - 1]) t[k++] = t[i];
  *m = k;
}
int pattern(const Chord& c, int* t) {
  const Def& d = kDefs[c.chd >= 0 && c.chd < kChords ? c.chd : 0];
  int n = d.n;
  if (c.chd == 0) {
    t[0] = 0;
    return 1;
  }
  int b[5];
  for (int i = 0; i < n; ++i) b[i] = d.iv[i];
  int inv = c.inv % n;
  for (int i = 0; i < inv; ++i) b[i] += 12;
  int nb = n;
  sort_unique(b, &nb);
  int m = c.voi >= 1 && c.voi <= kVoiMax ? c.voi : n;
  for (int k = 0; k < m; ++k) t[k] = b[k % n] + 12 * (k / n);
  sort_unique(t, &m);
  for (int k = 0; k < m; ++k) t[k] += 12 * ((k * (c.spr + 1)) / m);
  sort_unique(t, &m);
  return m;
}
Chord chord_of(const float* p) { return {idx(p[12], kChords), idx(p[13], kInvs), idx(p[14], kSprs), idx(p[15], kVoiMax + 1)}; }
int expand(int root, const Chord& c, uint8_t* out) {
  int t[kVoiMax + 2];
  int m = pattern(c, t), k = 0;
  for (int i = 0; i < m; ++i) {
    int x = root + t[i];
    if (x >= 0 && x <= 127) out[k++] = (uint8_t)x;
  }
  return k;
}

struct Note {   // poly.cpp Slot
  alignas(32) char scratch[16384];
  plaits::Voice voice;
  plaits::Patch patch;
  plaits::Modulations mod;
  rytm::FmMachine fm;
  bool on, held, used;
  uint8_t note;
  uint16_t quiet;
  uint32_t order;
  float gain, ref;
};

struct Fm {
  static constexpr int kGainParam = 17;
  svc::Gain gain;
  bool pooled() const { return !mono || gain.now != 1.0f; }   // (a trig without a chord is the voice's own, as upstream)
  alignas(32) char scratch[16384];   // voices.cpp shared[vi]
  plaits::Voice voice;
  plaits::Patch patch;
  plaits::Modulations mod;
  rytm::FmMachine fm;
  uint8_t stage[rytm::FmMachine::kStageBytes];   // voices.cpp fm_stage, this instance's
  float p[16];
  presets::List<presets::kFmBytes, presets::kFmPiece> list;
  bool asked;            // LIBRARY wants to know what plays
  int gen, key, pat;
  bool fresh, live, trig_seen;
  uint8_t vbytes[128];   // poly.cpp vbytes / vhas / vknobs: what the chord notes play
  bool vhas;
  float vknobs[8];
  Note* notes;           // kPerVoice, or null: no pool granted
  uint32_t order_n;
  float head_g;
  look::Notes pic;       // LIBRARY's picture of it (look.h)
  bool mono, mono_held;  // the mono note sounds
  int mono_quiet;

  void init(Note* pool) {
    stmlib::BufferAllocator allocator(scratch, sizeof scratch);
    voice.Init(&allocator);
    memset(&patch, 0, sizeof patch);
    memset(&mod, 0, sizeof mod);
    static const float kInit[16] = {45, 64, 64, 64, 64, 64, 64, 100, 64, 64, 0, 0, 0, 120, 0, 100};   // voices_init's
    for (int k = 0; k < 16; ++k) p[k] = kInit[k];
    mod.trigger_patched = true;
    fm.Init();
    list.init();
    asked = false;
    gen = 0;
    key = -1;
    pat = 0;
    fresh = true;
    live = trig_seen = false;
    vhas = false;
    for (int k = 0; k < 8; ++k) vknobs[k] = k == 3 || k == 7 ? 127.0f : k == 6 ? 100.0f : 64.0f;   // poly reset()
    notes = pool;
    order_n = 0;
    head_g = 1.0f;
    pic = look::Notes{}, mono = mono_held = false, mono_quiet = 0;
    if (notes)
      for (int i = 0; i < kPerVoice; ++i) {
        Note& s = notes[i];
        stmlib::BufferAllocator a(s.scratch, sizeof s.scratch);
        s.voice.Init(&a);
        memset(&s.patch, 0, sizeof s.patch);
        memset(&s.mod, 0, sizeof s.mod);
        s.mod.trigger_patched = true;
        s.fm.Init();
        s.on = s.held = s.used = false;
      }
  }
  void select(int pt) {   // fm_select
    pt = pt < 0 ? 0 : pt > 127 ? 127 : pt;
    pat = pt;
    int total = list.rows ? list.rows : kRomVoices;
    int e = pt >= total ? total - 1 : pt;
    int k = gen << 8 | e;
    if (k == key) return;
    key = k;
    const uint8_t* bytes = nullptr;
    if (!list.rows) {
      const uint8_t* bank = e / 32 == 0 ? plaits::syx_bank_0 : e / 32 == 1 ? plaits::syx_bank_1 : plaits::syx_bank_2;
      bytes = bank + 128 * (e % 32);
    } else if (list.used[e]) {
      bytes = list.b[e];
    }
    fm.SetVoice(bytes);
    vhas = bytes != nullptr;   // poly::set_voice
    if (bytes) memcpy(vbytes, bytes, 128);
  }
  // poly.cpp: the pool
  int count() const {
    int k = 0;
    for (int i = 0; i < kPerVoice; ++i) k += notes[i].on;
    return k;
  }
  int oldest(bool released_only) const {
    int b = -1;
    for (int i = 0; i < kPerVoice; ++i) {
      const Note& s = notes[i];
      if (!s.on || (released_only && s.held)) continue;
      if (b < 0 || (int32_t)(s.order - notes[b].order) < 0) b = i;
    }
    return b;
  }
  int alloc(int n) {
    for (int i = 0; i < kPerVoice; ++i)
      if (notes[i].on && notes[i].note == n) return i;   // the same pitch: retriggered
    for (int i = 0; i < kPerVoice; ++i)
      if (!notes[i].on) return i;
    int b = oldest(true);
    return b >= 0 ? b : oldest(false);
  }
  void start(int n, int vel) {
    int i = alloc(n);
    if (i < 0) return;
    Note& s = notes[i];
    if (!s.on && s.used) {   // a free note starts from rest (poly.cpp start's comment)
      stmlib::BufferAllocator a(s.scratch, sizeof s.scratch);
      s.voice.Init(&a);
      memset(&s.patch, 0, sizeof s.patch);
      memset(&s.mod, 0, sizeof s.mod);
      s.mod.trigger_patched = true;
      s.fm.Init();
    }
    s.used = s.on = s.held = true;
    s.note = (uint8_t)n;
    s.quiet = 0;
    s.order = ++order_n;
    s.gain = gain.now;
    s.ref = 0;
    s.fm.SetVoice(vhas ? vbytes : nullptr);
    s.fm.SetKnobs(vknobs);
    s.fm.NoteOn((float)n, (vel < 1 ? 1 : vel) / 127.0f);
    live = true;
  }
  void release_all() {
    if (!notes) return;
    for (int i = 0; i < kPerVoice; ++i)
      if (notes[i].on && notes[i].held) notes[i].held = false, notes[i].fm.NoteOff();
  }
  void knobs() {   // fms SetKnobs, poly::knobs
    fm.SetKnobs(p);
    for (int k = 0; k < 8; ++k) vknobs[k] = p[k];
    if (notes)
      for (int i = 0; i < kPerVoice; ++i)
        if (notes[i].on) notes[i].fm.SetKnobs(p);
  }
  void report(int note, int vel) {   // voice_report's FM path
    if (note >= 0 || fresh) select((int)p[0]);
    else pat = (int)p[0];
    fresh = false;
    knobs();
    if (note < 0) return;
    pic.trig(note);
    Chord c = chord_of(p);
    if (notes && c.chd != 0) {   // poly::take_trig -> play_trig
      release_all();
      fm.NoteOff(), mono_held = false;
      uint8_t ns[kVoiMax];
      int n = expand(note, c, ns);
      for (int k = 0; k < n; ++k) start(ns[k], vel);
      return;
    }
    fm.NoteOn(note, (vel < 1 ? 1 : vel) / 127.0f);   // fm_note_on
    mono = mono_held = true, mono_quiet = 0;
    live = true;
  }
  void event(const svc::Ev& e) {
    switch (e.type) {
      case EXB_EV_PARAM:
        if (e.a < 16) p[e.a] = (float)e.b / 128.0f;
        break;
      case EXB_EV_TRIG:
        trig_seen = true;
        report(e.a, (int)e.b);
        break;
      case EXB_EV_RELEASE:   // voice_note_off: the mono note and the chord's notes
        fm.NoteOff(), mono_held = false;
        release_all();
        break;
      case EXB_EV_RESET:     // every note gone (voice_silence), the next report the voice's first
        fm.NoteOff(), mono = mono_held = false;
        if (notes)
          for (int i = 0; i < kPerVoice; ++i) notes[i].on = notes[i].held = false;
        fresh = true;
        break;
      default:
        break;
    }
  }
  void settle() {
    if (!trig_seen) report(-1, 0);
    trig_seen = false;
  }
  void msg(int, const uint8_t* d, int n) {
    if (pic.a.msg(d, n)) return;
    const int r = list.take('F', d, n);
    if (r > 0) {             // fm_relist
      ++gen;
      if (!fresh) select(pat);
    } else if (r < 0 && n == 2 && d[0] == 'F' && d[1] == 'Q') {
      asked = true;
    }
  }
  bool waits() const { return list.waits(); }
  bool sounding() const { return live || pic.busy() || asked || list.asking; }
  void render_add(float* out) {   // poly::render_add, one kBlock
    const float atk = 1.0f - expf(-1000.0f * svc::kBlock / (48000.0f * kHeadAtkMs));
    const float rel = 1.0f - expf(-1000.0f * svc::kBlock / (48000.0f * kHeadRelMs));
    float peak[kPerVoice] = {0};
    float acc[svc::kBlock] = {0}, o[svc::kBlock];
    float e = 0;
    bool any = false;
    for (int i = 0; i < kPerVoice; ++i) {
      Note& s = notes[i];
      if (!s.on) continue;
      any = true;
      s.fm.Render(&s.voice, &s.patch, &s.mod, stage, o, svc::kBlock);
      float pb = 0;
      for (int k = 0; k < svc::kBlock; ++k) {
        float y = o[k] * s.gain;
        acc[k] += y;
        float a = y < 0 ? -y : y;
        if (a > pb) pb = a;
      }
      if (pb > peak[i]) peak[i] = pb;
      if (s.held) {
        if (pb > s.ref) s.ref = pb;
        e += 1.0f;
      } else {
        e += s.ref > 0 ? (pb < s.ref ? pb / s.ref : 1.0f) : 0.0f;
      }
    }
    float g0 = head_g;
    float target = e > 1.0f ? 1.0f / sqrtf(e) : 1.0f;
    float g1 = g0 + (target - g0) * (target < g0 ? atk : rel);
    if (fabsf(g1 - target) < 1e-5f) g1 = target;
    head_g = g1;
    if (any) {
      float dg = (g1 - g0) / (float)svc::kBlock;
      for (int k = 0; k < svc::kBlock; ++k) out[k] += acc[k] * (g0 + dg * (float)(k + 1));
    }
    for (int i = 0; i < kPerVoice; ++i) {
      Note& s = notes[i];
      if (!s.on || s.held) continue;
      s.quiet = peak[i] < 1e-4f ? s.quiet + 1 : 0;
      if (s.quiet >= 40) s.on = false;   // released and quiet for 10 ms: free
    }
  }
  bool render(int16_t* l, int16_t* r, bool) {
    list.ask('F', (int)p[0]);
    if (asked) {
      uint8_t m[10] = {'F', 'V', (uint8_t)(pat < 0 ? 0 : pat > 127 ? 127 : pat)};
      for (int i = 0; i < 7; ++i) m[3 + i] = (uint8_t)(!(p[1 + i] > 0.0f) ? 0 : p[1 + i] >= 127.0f ? 127 : (int)(p[1 + i] + 0.5f));
      asked = exb_send(svc::control_of(), EXB_EV_MSG, 0, 0, m, sizeof m, 0) != 0;
    }
    pic.step((notes ? count() : 0) + mono);
    if (!live) {
      for (int s = 0; s < svc::kBlock; ++s) l[s] = r[s] = 0;
      return false;
    }
    float o[svc::kBlock];
    fm.Render(&voice, &patch, &mod, stage, o, svc::kBlock);
    if (mono && !mono_held) {   // released: over once it is quiet for 10 ms, as the chord's are
      float pk = 0;
      for (const float y : o) pk = y > pk ? y : -y > pk ? -y : pk;
      mono_quiet = pk < 1e-4f ? mono_quiet + 1 : 0, mono = mono_quiet < 40;
    }
    if (mono && gain.now != 1.0f)
      for (float& y : o) y *= gain.now;
    if (notes) render_add(o);
    svc::soft_rows(o, l, r, svc::kBlock);
    return true;
  }
};

using Inst = svc::Runner<Fm>;
constexpr uint32_t kPoolBytes = sizeof(Note) * kPerVoice;

void* make(const exb_make* m) {
  if (m->rate != 48000 || m->mem_bytes < sizeof(Inst)) return nullptr;
  void* mem = exb_alloc(sizeof(Inst));
  if (!mem) return nullptr;
  Inst* x = new (mem) Inst();
  Note* pool = nullptr;
  if (m->mem_bytes >= sizeof(Inst) + kPoolBytes + 64) {   // the wanted memory: the chord notes
    void* pm = exb_alloc(kPoolBytes + 32);
    if (pm) pool = new ((void*)(((uintptr_t)pm + 31) & ~(uintptr_t)31)) Note[kPerVoice];
  }
  x->ctx.seed();
  x->m.init(pool);
  x->ctx.seed();
  return x;
}
int process(void* inst, const exb_block* b) { return static_cast<Inst*>(inst)->process(b); }
// The worst state (Q32): a six-note chord (VOI 6) held on the costliest ROM voice in the stress table
// (tests/refs/stress.py: ROM 47 of the 96; a voice in a project's FM list can cost a little more or less, as its
// algorithm and envelopes do), DEC below 127 so the low-pass gate runs too; without the pool, the mono note alone
void stress(void* inst) {
  Inst* x = static_cast<Inst*>(inst);
  svc::Ctx* saved = svc::cur();
  svc::enter(&x->ctx);
  Fm& f = x->m;
  float k[16] = {47, 127, 64, 100, 127, 64, 127, 127, 64, 64, 0, 0, 1, 0, 2, 6};   // ROM 47, MAJ, SPR 2, VOI 6
  for (int i = 0; i < 16; ++i) f.p[i] = k[i];
  f.report(48, 127);
  svc::enter(saved);
}

const exb_render kRender = {EXB_IF, nullptr, make, process, stress, nullptr};

}  // namespace

EXB_DESC = {.name = "6-OP FM", .version = 1, .kind = EXB_KIND_RENDER, .out_count = 2, .queue = 64,
            .inst_bytes = sizeof(Inst) + 64, .inst_want = sizeof(Inst) + kPoolBytes + 160};
EXB_PORTS = {{"OUT L", 0}, {"OUT R", EXB_PORT_PAIR}};
#define P(n, d) {.name = n, .def = (uint16_t)((d) * 128), .mod = EXB_MOD_CONT, .lo = 0, .hi = 16383}
#define S(n, d, k) {.name = n, .def = (uint16_t)((d) * 128), .mod = EXB_MOD_STEP, .steps = k, .lo = 0, .hi = 16383}
EXB_PARAMS = {S("PAT", 45, 128), P("TIM", 64), P("MOR", 64), P("DEC", 64), P("LPG", 64), P("TUN", 64), P("LEV", 100),
              P("LEN", 64), P("P9", 64), P("P10", 64), P("P11", 0), P("P12", 0), S("CHD", 0, 16), S("INV", 120, 4),
              S("SPR", 0, 3), S("VOI", 100, 7), {.name = "OUT ST", .def = 0, .mod = EXB_MOD_OFF, .steps = 2, .lo = 0, .hi = 16383},
              {.name = "NOTE GAIN", .def = 16383, .mod = EXB_MOD_OFF, .lo = 0, .hi = 16383}};
EXB_ENTRY { return &kRender; }
