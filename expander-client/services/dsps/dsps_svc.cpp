// SPDX-License-Identifier: GPL-3.0-or-later
// services/dsps/dsps_svc.cpp - DSP SAMPLE and SAMPLER as render services (port plan WP1.1), one source, two EXBs:
// built with SVC_SAMPLER it is SAMPLER (the Rytm's DSP SAMPLE report with SAMPLER's sound tag, machines.h kSmplTag).
// Replaces, for these machines, sidecar-firmware ace19d7 core/voices.cpp: trigger_stream's RAM path, play_of,
// sample_params, the DSP SAMPLE trig (the daisy branch of play_mono), voice_note_off's DSP SAMPLE part and
// render_voices' DSP SAMPLE render. The engines are upstream's, unchanged: rytm::SampleModes (upstream/engines/Sampler)
// and rytm::DaisyEngine (the resonator, upstream/engines/DaisySP).
//
// Every sample plays through upstream's sample RAM engine, SampleModes (decided 2026-12-17): upstream's card stream
// (StreamVoice), which it used for a sample not yet in RAM, is not ported. The sample comes from expander-core's box sample
// pool, read as a guest (Q37): exb_pool_pcm gives a wholly resident slot's int16 frames for the current block (agreed
// with the runtime work 2026-12-17). A trig whose sample is not in yet waits for it, up to a second, as upstream's RAM
// path does (ram_wait, kRamLateMs).
//
// Which slot: SMP names a row of Sidecar's SAMPLES pool (bank and row), and the request's control instance (SAMPLES,
// samples/samples_svc.cpp, which has the messages) says in which pool slot that row is. The voice tells it the row it has
// and the slot it plays, keeps every answer, so a row it had before plays at once, and asks again when a slot it was
// told no longer holds that sample (gone, or of another length).
//
// Parameters, as the Rytm's page: P1..P8 ENG STR BRI DMP MIX FB TUN LEV (the resonator; SAMPLER reads none of them),
// P9..P16 TUN FIN SMP MOD STA END LOP LEV (SAMPLER: PLAY for MOD, LOOP for LOP). OUT ST (16), and DEC (17): the
// OUT page's decay for a PRE / POST pair (0 OFF, 1..127), upstream's out::control.dec.
#include <new>
#include <math.h>
#include <string.h>

#include "svc.h"
#include "sample_rows.h"
#include "daisy_engine.h"
#include "sample_modes.h"

#ifdef SVC_SAMPLER
constexpr bool kSampler = true;
#else
constexpr bool kSampler = false;
#endif

extern "C" int rytm_render_core() {   // SampleModes' grain budget per render core, as on upstream's Pi
  int c = exb_core();
  return c < 0 ? 0 : c;
}

namespace {

using rytm::SampleModes;
constexpr int kDecParam = 17;
constexpr int kPool = 127;                  // pool/pool.h: rows a bank
using rows::kNoSlot;
using rows::kRows;
constexpr int kDspsPlays = 9;               // voices.h
enum { kPlayFwd, kPlayRev, kPlayFlp, kPlayRlp };
constexpr uint32_t kRamLateFrames = 48000;  // kRamLateMs

inline int eng_zone(float p, int n) {   // machines.h
  int v = (int)p;
  v = v < 0 ? 0 : v > 127 ? 127 : v;
  int z = (v * n) >> 7;
  return z >= n ? n - 1 : z;
}
inline int pool_row(float p11) {   // pool.cpp pool_slot (CORE_MSAMP): the SMP word's bank and row; 0 off
  if (!(p11 > 0)) return 0;
  int i = (int)p11;
  if (i > 127) i = 127;
  int lo = (int)((p11 - (float)i) * 128.0f + 0.5f);
  int c = (lo > 127 ? 7 : lo >> 4) * 128 + i, row = c & 127;
  return row ? ((c >> 7) & 7) * kPool + row : 0;
}
float dec_coef(int v) {   // fx/out.cpp
  if (v <= 0) return 1.0f;
  float t60 = 0.02f * powf(500.0f, (float)(v - 1) / 126.0f);
  return expf(-6.9078f / (t60 * 48000.0f));
}
int play_zone(float play) { return kSampler ? SampleModes::Zone(play, kDspsPlays) : -1; }
int mode_of(float play) {
  int z = play_zone(play);
  if (z < 0) return SampleModes::Zone(play, SampleModes::kModes);
  return z <= kPlayRev ? SampleModes::kOneShot : z <= kPlayRlp ? SampleModes::kLoop : z - 2;
}
struct PlayOf {
  bool swap, loop;
  float lpt;
};
PlayOf play_of(const float* p) {
  int z = play_zone(p[11]);
  if (z < 0 || z > kPlayRlp) return {false, false, 0.0f};
  bool lp = z >= kPlayFlp;
  float lo = p[12] < p[13] ? p[12] : p[13], hi = p[12] < p[13] ? p[13] : p[12], l = p[14];
  return {(z & 1) != 0, lp, lp && l >= 1.0f && l > lo && l < hi ? l : 0.0f};
}
const float* sample_params(const float* p, float* t) {
  int z = play_zone(p[11]);
  if (z < 0) return p + 8;
  for (int k = 0; k < 8; ++k) t[k] = p[8 + k];
  t[3] = (float)((mode_of(p[11]) * 128 + 6) / 7);
  if (z <= kPlayRlp) {
    t[6] = 0;
    if (z & 1) t[4] = p[13], t[5] = p[12];
  }
  return t;
}

struct Dsps {
  SampleModes eng;
  rytm::DaisyEngine daisy;
  float pluck[SampleModes::kPluckLen];
  float p[16];
  int dec;
  float note, level;
  bool trig, live, trig_seen;
  bool from_ram;            // a note plays from the pool (trigger_stream's kPathRam)
  int slot;                 // the slot it plays
  uint32_t slot_frames;     // the frames it holds
  int control;              // SAMPLES, -1 none
  int sel;                  // the row SMP has
  bool ask;                 // to be told to SAMPLES: the row it has
  uint16_t held, held_told; // the slot it holds, and the one SAMPLES knows of
  uint16_t slot_of[kRows + 1];      // where each row is, as SAMPLES said
  uint32_t frames_of[kRows + 1];
  bool wait_on, wait_off;   // ram_wait: a trig waiting for its sample, its gate closed meanwhile
  uint8_t wait_note;
  uint32_t wait_frames;
  float trig_note;
  uint32_t env_trig, env_off, r_env_trig, r_env_off;   // the PRE / POST pair's envelope (g_env_trig, g_env_off)
  float r_env_g;
  bool r_env_rel;

  void init() {
    static const float kInit[16] = {45, 64, 64, 64, 64, 64, 64, 100, 64, 64, 0, 0, 0, 120, 0, 100};   // voices_init's
    for (int k = 0; k < 16; ++k) p[k] = kInit[k];
    dec = 0;
    note = 48, level = 0.8f;
    trig = live = trig_seen = from_ram = wait_on = wait_off = false;
    slot = 0, slot_frames = 0;
    control = svc::control_of(), sel = 0, ask = false, held = held_told = kNoSlot;
    for (int k = 0; k <= kRows; ++k) slot_of[k] = kNoSlot, frames_of[k] = 0;
    trig_note = 60;
    env_trig = env_off = r_env_trig = r_env_off = 0;
    r_env_g = 0, r_env_rel = false;
    daisy.Init(48000.0f);
    eng.Init(1);   // (voice 0's seed: voices_init's i + 1)
    memset(pluck, 0, sizeof pluck);
    eng.AttachPluck(pluck);
  }
  // the row's frames in the pool, null when they are not (then SAMPLES is asked)
  const int16_t* row_pcm(int row, struct exb_pool_info* in) {
    if (row < 1 || slot_of[row] == kNoSlot) return nullptr;
    const int16_t* pcm = exb_pool_pcm(slot_of[row], in);
    if (pcm && in->frames == frames_of[row]) return pcm;
    slot_of[row] = kNoSlot, ask = true;   // gone, its slot perhaps another sample's by now
    return nullptr;
  }
  bool to_tell() const { return control >= 0 && (ask || held != held_told); }
  void tell() {   // once a chunk; what the runtime has no room for waits for the next
    if (!to_tell()) return;
    uint8_t m[4] = {'S', 'P'};
    rows::put14(m + 2, held);
    if (held != held_told && exb_send(control, EXB_EV_MSG, 0, 0, m, 4, 0) == 0) held_told = held;
    m[1] = 'W', rows::put14(m + 2, (uint32_t)sel);
    if (ask && exb_send(control, EXB_EV_MSG, 0, 0, m, 4, 0) == 0) ask = false;
  }
  // trigger_stream's RAM path: true when it played (or nothing will), false when its sample is not in yet
  bool trigger(int n) {
    int s = pool_row(p[10]);
    if (s < 1 && kSampler) {   // SAMPLER's SMP OFF: nothing plays, nothing waits
      eng.Stop(), from_ram = false, held = kNoSlot;
      return true;
    }
    struct exb_pool_info in;
    const int16_t* pcm = row_pcm(s, &in);
    if (!pcm) {
      if (from_ram) eng.Stop();
      from_ram = false, held = kNoSlot;
      return false;
    }
    from_ram = true, slot = held = slot_of[s], slot_frames = in.frames;
    trig_note = (float)n;
    eng.Set(pcm, in.frames, in.rate, (int)in.channels);
    eng.SetFrames(-1, -1);
    eng.SetSnap(kSampler);
    float gp[8];
    eng.SetSpray(0.25f);
    eng.SetLoop(play_of(p).lpt);
    eng.Trigger((float)n, sample_params(p, gp));
    return true;
  }
  void play(int n, int vel) {   // the daisy branch's DSP SAMPLE trig
    note = n + roundf(p[6] - 64);
    float l = (vel < 1 ? 1 : vel) / 127.0f * p[7] / 127.0f;
    level = l < 0 ? 0 : (l > 1 ? 1 : l);
    trig = true;
    live = true;
    ++env_trig;
    wait_on = false;
    if (!trigger(n)) {
      if (pool_row(p[10]) >= 1) wait_on = true, wait_off = false, wait_note = (uint8_t)n, wait_frames = 0;
    }
  }
  void wait_step() {   // ram_wait_step, once a block
    if (!wait_on) return;
    if (wait_frames > kRamLateFrames) {
      wait_on = false;
      return;
    }
    bool off = wait_off;
    if (trigger(wait_note)) {
      wait_on = false;
      if (off && from_ram) eng.NoteOff();
    }
  }
  void event(const svc::Ev& e) {
    switch (e.type) {
      case EXB_EV_PARAM:
        if (e.a < 16) p[e.a] = (float)e.b / 128.0f;
        else if (e.a == kDecParam) dec = (int)(e.b / 128);
        break;
      case EXB_EV_TRIG:
        trig_seen = ask = true;   // (SAMPLES: used now)
        play(e.a, (int)e.b);
        break;
      case EXB_EV_RELEASE:   // voice_note_off
        if (wait_on) wait_off = true;
        ++env_off;
        if (from_ram) eng.NoteOff();
        break;
      case EXB_EV_RESET:   // the voice leaves the machine: ram_release
        eng.Stop();
        from_ram = wait_on = false, held = kNoSlot;
        live = trig = false;
        break;
      default:
        break;
    }
  }
  void settle() {   // a 0x03 report: prepare_stream (no sample with the slot: the RAM note goes)
    const int row = pool_row(p[10]);
    if (!trig_seen && row < 1 && from_ram) eng.Stop(), from_ram = false, held = kNoSlot;
    if (row != sel) sel = row, ask = true;
    trig_seen = false;
  }
  void msg(int, const uint8_t* d, int n) {   // SAMPLES: where a row is
    if (n < 11 || d[0] != 'S' || d[1] != 'S') return;
    const uint32_t row = rows::get14(d + 2);
    if (row >= 1 && row <= (uint32_t)kRows) slot_of[row] = (uint16_t)rows::get14(d + 4), frames_of[row] = rows::get5(d + 6);
  }
  bool sounding() const { return live || to_tell(); }
  bool render(int16_t* l, int16_t* r, bool st) {
    wait_step();
    wait_frames += svc::kBlock;
    tell();
    if (!live) {
      for (int s = 0; s < svc::kBlock; ++s) l[s] = r[s] = 0;
      return false;
    }
    float in[svc::kBlock], o[svc::kBlock], inr[svc::kBlock];
    float* rr = st ? inr : nullptr;
    const PlayOf pl = play_of(p);
    if (from_ram) {
      struct exb_pool_info info;   // the slot's frames, this block's (the pool may move them between blocks)
      const int16_t* pcm = exb_pool_pcm(slot, &info);
      if (pcm && info.frames == slot_frames) eng.Set(pcm, info.frames, info.rate, (int)info.channels);
      else eng.Stop();
      float gp[8];
      eng.SetLoop(pl.lpt);
      eng.Render(sample_params(p, gp), in, svc::kBlock, rr);
    } else {   // (upstream streams here; the port does not: silent until the sample is in)
      for (int s = 0; s < svc::kBlock; ++s) in[s] = 0.0f;
      if (rr)
        for (int s = 0; s < svc::kBlock; ++s) rr[s] = 0.0f;
    }
    float mix = kSampler ? 0.0f : p[4] / 127.0f;
    if (mix > 0.0f) {
      int model = eng_zone(p[0], rytm::DaisyEngine::MODELS);
      float ms[svc::kBlock];
      if (rr)
        for (int s = 0; s < svc::kBlock; ++s) ms[s] = 0.5f * (in[s] + inr[s]);
      daisy.Render(model, note, p[1] / 127.0f, p[2] / 127.0f, p[3] / 127.0f, 0.8f, 0.25f, trig, level, o, svc::kBlock,
                   rr ? ms : in);
    } else {
      for (int s = 0; s < svc::kBlock; ++s) o[s] = 0.0f;
    }
    trig = false;
    if (rr) {   // PRE / POST: the pair, DEC and a 2 ms release
      if (env_trig != r_env_trig) r_env_trig = env_trig, r_env_off = env_off, r_env_g = 1.0f, r_env_rel = false;
      if (env_off != r_env_off) r_env_off = env_off, r_env_rel = true;
      float g = r_env_g;
      const float dk = dec_coef(dec);
      for (int s = 0; s < svc::kBlock; ++s) {
        g = r_env_rel ? g - 1.0f / 96.0f : g * dk;
        g = g < 0.0f ? 0.0f : g;
        float wet = mix * o[s];
        l[s] = svc::clip16(tanhf((1 - mix) * in[s] + wet) * g * 0.7f * 32767.0f);
        r[s] = svc::clip16(tanhf((1 - mix) * inr[s] + wet) * g * 0.7f * 32767.0f);
      }
      r_env_g = g;
      return true;
    }
    for (int s = 0; s < svc::kBlock; ++s) l[s] = r[s] = svc::clip16(tanhf((1 - mix) * in[s] + mix * o[s]) * 0.7f * 32767.0f);
    return true;
  }
};

using Inst = svc::Runner<Dsps>;

// The shared part: SampleModes' Hann table. The engine builds it once (Window(), a function-static pointer, new[]) at
// its first Init; built here, it comes out of the shared part, which lives as long as the loaded copy, instead of the
// first instance's memory.
constexpr uint32_t kSharedBytes = 8192;
const void* init(void* mem) {
  SampleModes scratch;
  scratch.Init(1);
  return mem;
}

void* make(const exb_make* m) {
  if (m->rate != 48000 || m->mem_bytes < sizeof(Inst)) return nullptr;
  void* mem = exb_alloc(sizeof(Inst));
  if (!mem) return nullptr;
  Inst* x = new (mem) Inst();
  x->ctx.seed();
  x->m.init();
  x->ctx.seed();
  return x;
}
int process(void* inst, const exb_block* b) { return static_cast<Inst*>(inst)->process(b); }
// The worst state (Q32), the stress table's dearest (tests/refs/stress.py): STRCH on the stereo sample (slot 2),
// struck hard, with RESON at full MIX (DSP SAMPLE; SAMPLER has no resonator). stress() runs outside process(), where
// no pool slot can be read: it sets the knobs and leaves the trig waiting, so the timed blocks start it as soon as
// row 2 is in.
void stress(void* inst) {
  Inst* x = static_cast<Inst*>(inst);
  svc::Ctx* saved = svc::cur();
  svc::enter(&x->ctx);
  Dsps& d = x->m;
  // ENG RESON, SMP 2, MOD STRCH (SAMPLER: PLAY's STRCH zone)
  const float k[16] = {87, 127, 127, 0, 127, 64, 64, 127, 64, 64, 2, kSampler ? 87.0f : 75.0f, 0, 120, 64, 100};
  for (int i = 0; i < 16; ++i) d.p[i] = k[i];
  d.note = 60, d.level = 1.0f, d.trig = true, d.live = true;
  d.wait_on = true, d.wait_off = false, d.wait_note = 60, d.wait_frames = 0;
  svc::enter(saved);
}

const exb_render kRender = {EXB_IF, init, make, process, stress, nullptr};

}  // namespace

#ifdef SVC_SAMPLER
EXB_DESC = {.name = "SAMPLER", .version = 1, .kind = EXB_KIND_RENDER, .out_count = 2, .queue = 64,
            .inst_bytes = sizeof(Inst) + 64, .shared_bytes = kSharedBytes};
#else
EXB_DESC = {.name = "DSP SAMPLE", .version = 1, .kind = EXB_KIND_RENDER, .out_count = 2, .queue = 64,
            .inst_bytes = sizeof(Inst) + 64, .shared_bytes = kSharedBytes};
#endif
#ifdef SVC_SAMPLER
#define kModName "PLAY"
#define kLopName "LOOP"
#else
#define kModName "MOD"
#define kLopName "LOP"
#endif
EXB_PORTS = {{"OUT L", 0}, {"OUT R", EXB_PORT_PAIR}};
#define P(n, d) {.name = n, .def = (uint16_t)((d) * 128), .mod = EXB_MOD_CONT, .lo = 0, .hi = 16383}
EXB_PARAMS = {P("ENG", 45), P("STR", 64), P("BRI", 64), P("DMP", 64), P("MIX", 64), P("FB", 64), P("TUN", 64),
              P("LEV", 100), P("STUN", 64), P("FIN", 64), P("SMP", 0), P(kModName, 0), P("STA", 0),
              P("END", 120), P(kLopName, 0), P("SLEV", 100),
              {.name = "OUT ST", .def = 0, .mod = EXB_MOD_OFF, .steps = 2, .lo = 0, .hi = 16383},
              {.name = "DEC", .def = 0, .mod = EXB_MOD_OFF, .lo = 0, .hi = 16383}};
EXB_ENTRY { return &kRender; }
