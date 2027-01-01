// SPDX-License-Identifier: GPL-3.0-or-later
// services/dsps/dsps_svc.cpp - DSP SAMPLE and SAMPLER as render services (port plan WP1.1), one source, two EXBs:
// built with SVC_SAMPLER it is SAMPLER (the Rytm's DSP SAMPLE report with SAMPLER's sound tag, machines.h kSmplTag).
// Replaces, for these machines, sidecar-firmware ace19d7 core/voices.cpp: trigger_stream's RAM path, play_of,
// sample_params, the DSP SAMPLE trig (the daisy branch of play_mono), voice_note_off's DSP SAMPLE part and
// render_voices' DSP SAMPLE render. The engines are upstream's, unchanged: rytm::SampleModes (upstream/engines/Sampler)
// and rytm::DaisyEngine (the resonator, upstream/engines/DaisySP).
//
// The sample comes from expander-core's box sample pool, read as a guest (Q37). As upstream chooses (rytm::ChoosePath),
// a trig plays one of two ways:
//   - from the pool, with upstream's sample RAM engine, SampleModes, when the whole sample is in (exb_pool_head gives its
//     int16 frames for the current block);
//   - from the card, with upstream's StreamVoice (upstream/core/engines/stream_voice.h, unchanged), when it is not, or is
//     longer than the pool holds, and the mode is ONE or LOOP without a loop point. LIBRARY has the start of a long sample
//     loaded first and tells its slot; StreamVoice reads what follows with exb_pool_fetch into its ring, which is in the
//     instance's memory (../shim/core: the "file" and the card queue it sees). Decided 2026-12-24.
// Any other trig whose sample is not in yet waits for it, up to a second (ram_wait, kRamLateMs).
//
// Which slot: SMP names a row of Sidecar's SAMPLES pool (bank and row), and LIBRARY, the control service of every track
// (library/library_svc.cpp, which has the messages), says in which pool slot that row is. The voice's side is
// common/row_slots.h: it tells LIBRARY the row it has and the slot it plays, keeps every answer, so a row it had before
// plays at once, and asks again when a slot it was told no longer holds that sample (gone, or of another length).
//
// The sample editor (library/sedit_live.cpp): the row it has open plays its buffer instead, from the next trig on, out of
// LIBRARY's own block (exb_pool_also). A note goes on with the buffer it began with, which LIBRARY leaves alone until this voice
// says that it plays another slot. Upstream's dsps_override and dsps_preview.
//
// Parameters, as the Rytm's page: P1..P8 ENG STR BRI DMP MIX FB TUN LEV (the resonator; SAMPLER reads none of them),
// P9..P16 TUN FIN SMP MOD STA END LOP LEV (SAMPLER: PLAY for MOD, LOOP for LOP). OUT ST (16), and DEC (17): the
// OUT page's decay for a PRE / POST pair (0 OFF, 1..127), upstream's out::control.dec.
#include <new>
#include <math.h>
#include <string.h>

#include "svc.h"
#include "look.h"
#include "row_slots.h"
#include "daisy_engine.h"
#include "sample_modes.h"
#include "../../upstream/core/engines/stream_voice.h"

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
using rytm::StreamVoice;
constexpr int kDecParam = 17;
using rows::kNoSlot;
constexpr int kDspsPlays = 9;               // voices.h
enum { kPlayFwd, kPlayRev, kPlayFlp, kPlayRlp };
constexpr uint32_t kRamLateFrames = 48000;  // kRamLateMs
constexpr int kRevKey = 1000;               // a stream's start: STA 0..127, + this when it plays backwards from it
constexpr int kNotPrepared = -1;
constexpr int kPrepTries = 200;             // a head that cannot be read: its slot may have changed under it
constexpr uint32_t kAheadMax = 48000;
constexpr uint32_t kTrigWaits = 240;        // a head a trig waits for is due so soon, any other in a second (frames)

inline int eng_zone(float p, int n) {   // machines.h
  int v = (int)p;
  v = v < 0 ? 0 : v > 127 ? 127 : v;
  int z = (v * n) >> 7;
  return z >= n ? n - 1 : z;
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
  rows::RowSlots rs;        // SMP's row, and where each row is, as LIBRARY said
  bool wait_on, wait_off;   // ram_wait: a trig waiting for its sample, its gate closed meanwhile
  uint8_t wait_note;
  uint32_t wait_frames;
  float trig_note;
  uint32_t env_trig, env_off, r_env_trig, r_env_off;   // the PRE / POST pair's envelope (g_env_trig, g_env_off)
  float r_env_g;
  bool r_env_rel;

  // The sample editor's: which row's trigs play its slot, the frames there, and whether that is all of STA..END
  struct Edit {
    int row, slot;            // slot kNoSlot: none
    uint32_t frames;
    bool whole;
  } edit;
  look::Head pic;             // LIBRARY's picture of it (look.h)
  bool pv, pv_next;           // the note that plays is a preview; the trig in hand is one
  uint32_t pv_a, pv_b;

  // The stream (upstream's streams[vi], prepared, want_prep, prep_pending, prep_deferred, trig_pending, pending_note)
  StreamVoice stream;
  core::PoolFile src;       // the file it reads
  int src_row, src_gen;     // the row that is, and the count of files the voice has met: another file, the same row
  int prep_row, prep_sta;   // what its head is of
  int want_row, want_sta;
  bool prep_pending, prep_deferred, trig_pending;
  bool pend_off;            // the gate closed meanwhile
  uint8_t pend_note;
  int prep_fails;
  uint32_t gaps_told;       // frames of silence LIBRARY has heard of
  int gap_wait;             // chunks until it may hear of more
  alignas(16) uint8_t head[StreamVoice::kHead];
  alignas(16) uint8_t ring[StreamVoice::kRingBytes];

  void init() {
    static const float kInit[16] = {45, 64, 64, 64, 64, 64, 64, 100, 64, 64, 0, 0, 0, 120, 0, 100};   // voices_init's
    for (int k = 0; k < 16; ++k) p[k] = kInit[k];
    dec = 0;
    note = 48, level = 0.8f;
    trig = live = trig_seen = from_ram = wait_on = wait_off = false;
    slot = 0, slot_frames = 0;
    rs.init();
    trig_note = 60;
    env_trig = env_off = r_env_trig = r_env_off = 0;
    r_env_g = 0, r_env_rel = false;
    daisy.Init(48000.0f);
    eng.Init(1);   // (voice 0's seed: voices_init's i + 1)
    memset(pluck, 0, sizeof pluck);
    eng.AttachPluck(pluck);
    pic = look::Head{};
    edit = Edit{0, kNoSlot, 0, false}, pv = pv_next = false, pv_a = pv_b = 0;
    src_row = src_gen = 0;
    prep_row = kNotPrepared, prep_sta = 0, want_row = want_sta = 0;
    prep_pending = prep_deferred = trig_pending = pend_off = false;
    pend_note = 60, prep_fails = 0;
    gaps_told = stream.underruns(), gap_wait = 0;
    stream.attach(head, ring);
  }
  // ---- the stream
  // stream_mode: ONE or LOOP, no loop point (a stream loops back to its start only)
  bool stream_mode() const {
    const int m = mode_of(p[11]);
    return (m == SampleModes::kOneShot || m == SampleModes::kLoop) && play_of(p).lpt <= 0.0f;
  }
  bool in_pool(int row) {   // all of it
    rows::Pcm q;
    return rs.pcm(row, &q) && !rs.cut(row);
  }
  void prepare() {   // prepare_stream: what the stream is to start from, for the knobs as they are
    const PlayOf pl = play_of(p);
    const float a = pl.swap ? p[13] : p[12], b = pl.swap ? p[12] : p[13];
    want_row = rows::row_of(p[10]), want_sta = (int)a + (kSampler && b < a ? kRevKey : 0);
    prep_deferred = false;
    if (edit.slot != kNoSlot && edit.row == want_row) {   // the editor's buffer plays it
      prep_pending = false, prep_deferred = true;
      return;
    }
    if (want_row < 1) {
      if (prep_row != kNotPrepared) stream.clear();
      prep_row = kNotPrepared;
      prep_pending = trig_pending = false;
      return;
    }
    prep_pending = prep_row != want_row || prep_sta != want_sta;
    if (prep_pending && !trig_pending && (in_pool(want_row) || !stream_mode())) prep_pending = false, prep_deferred = true;
  }
  void prepare_step() {   // prepare_one
    if (!prep_pending) return;
    if (!trig_pending && in_pool(want_row)) {   // whole meanwhile
      prep_pending = false, prep_deferred = true;
      return;
    }
    struct exb_pool_info in;
    int slot;
    if (!rs.file(want_row, &slot, &in)) return;
    src_row = want_row;
    src.slot = slot, src.frames = in.frames, src.ch = (int)in.channels;
    src.within = trig_pending ? kTrigWaits : kAheadMax;
    card::FileRec r = {"", (uint16_t)in.channels, 16, 0, in.frames * in.channels * 2, (uint32_t)in.rate};
    const StreamVoice::Prep res = stream.prepare_q(r, core::File(&src), src_gen, want_row, (want_sta % kRevKey) / 120.0f,
                                                   trig_pending, want_sta >= kRevKey);
    if (res == StreamVoice::kPrepWait) {
      prep_row = kNotPrepared - 1;
      return;
    }
    if (res == StreamVoice::kPrepFail && ++prep_fails < kPrepTries) return;
    prep_fails = 0;
    prep_pending = false, prep_row = want_row, prep_sta = want_sta;
    if (!trig_pending) return;
    trig_pending = false;
    start_stream(pend_note);
    if (pend_off && mode_of(p[11]) == SampleModes::kLoop) stream.stop();
  }
  void start_stream(int n) {
    trig_note = (float)n;
    stream.trigger();
    rs.held = (uint16_t)src.slot;
  }
  void stream_step() {   // streams_step and refill_neediest, for this voice, before each chunk
    int slot;
    struct exb_pool_info in;
    if (src_row && rs.file(src_row, &slot, &in) && in.frames == src.frames && slot != src.slot) {   // loaded anew: read on there
      if (rs.held == src.slot && !from_ram) rs.held = (uint16_t)slot;
      src.slot = slot;
    }
    prepare_step();
    src.within = trig_pending ? kTrigWaits : stream.ahead(kAheadMax);   // (step may post what was refused before)
    stream.step(0, false);
    if (!trig_pending) src.within = stream.ahead(kAheadMax);   // a read taken in just now is ahead too
    stream.refill();
  }
  // The silence there was where the card was late: LIBRARY adds it up, and hears of it once a second at most
  void tell_gaps() {
    if (gap_wait && --gap_wait) return;
    const uint32_t n = stream.underruns() - gaps_told;
    if (!n) return;
    uint8_t m[7] = {'S', 'G'};
    rows::put5(m + 2, n);
    if (exb_send(svc::control_of(), EXB_EV_MSG, 0, 0, m, sizeof m, 0) == 0) gaps_told += n, gap_wait = 48000 / svc::kBlock;
  }
  void file_gone(int row) {   // the row has another file, or none
    if (row != prep_row && row != src_row) return;
    ++src_gen, src_row = 0;
    stream.clear();
    prep_row = kNotPrepared;
    prepare();
  }
  void leave_ram() {
    if (from_ram) eng.Stop();
    from_ram = false;
  }
  // P9..P16 as the engine reads them; a preview's are ONE's without a loop
  const float* params(float* t) const {
    if (!pv) return sample_params(p, t);
    memcpy(t, p + 8, 8 * sizeof *t);
    return t[3] = 0, t[6] = 0, t;
  }
  bool trigger_edit(int n, bool preview) {   // false: the buffer cannot be read
    rows::Pcm in;
    if (!rows::RowSlots::slot_pcm(edit.slot, edit.frames, &in)) return false;
    wait_on = false;
    stream.stop(), trig_pending = false;
    from_ram = true, slot = rs.held = (uint16_t)edit.slot, slot_frames = in.frames;
    pv = preview, trig_note = (float)n;
    eng.Set(in.data, in.frames, in.rate, in.ch);
    if (pv) eng.SetFrames((int32_t)pv_a, (int32_t)pv_b);
    else eng.SetFrames(edit.whole ? 0 : -1, edit.whole ? (int32_t)edit.frames : -1);
    eng.SetSnap(false);
    float gp[8];
    eng.SetSpray(0.25f);
    eng.SetLoop(pv ? 0.0f : play_of(p).lpt);
    eng.Trigger((float)n, params(gp));
    return true;
  }
  // 'S' 'E' and 'S' 'H'
  void edited(const uint8_t* d, int n) {
    if (n == 12 && d[1] == 'E') {
      edit = Edit{(int)rows::get14(d + 2), (int)rows::get14(d + 4), rows::get5(d + 6), d[11] != 0};
      prepare();
    } else if (n == 12 && d[1] == 'H' && edit.slot != kNoSlot) {
      pv_a = rows::get5(d + 2), pv_b = rows::get5(d + 7);
      pv_next = live = true, ++env_trig;
      trigger(60);
    }
  }
  // trigger_stream: true when it played (or nothing will, or the stream starts it), false when its sample is not in yet
  bool trigger(int n) {
    int s = rows::row_of(p[10]);
    const bool preview = pv_next;
    pv = pv_next = false;
    if (edit.slot != kNoSlot && (edit.row == s || preview) && trigger_edit(n, preview)) return true;
    if (s < 1 && kSampler) {   // SAMPLER's SMP OFF: nothing plays, nothing waits
      eng.Stop(), from_ram = false, rs.held = kNoSlot;
      stream.stop(), trig_pending = false;
      return true;
    }
    rows::Pcm in;
    const bool res = rs.pcm(s, &in);
    const int mode = mode_of(p[11]);
    const bool cut = res && rs.cut(s);   // ONE and LOOP stream it whole, a loop point ignored
    if ((!res && stream_mode()) || (cut && (mode == SampleModes::kOneShot || mode == SampleModes::kLoop))) {
      if (!cut && (s < 1 || rs.file_of[s] == kNoSlot)) {   // not even its start is in
        leave_ram(), stream.stop(), trig_pending = false, rs.held = kNoSlot;
        return false;
      }
      leave_ram();
      if (prep_deferred) prep_pending = true, prep_deferred = false;
      if (prep_pending) trig_pending = true, pend_off = false, pend_note = (uint8_t)n;
      else start_stream(n);
      return true;
    }
    stream.stop(), trig_pending = false;
    if (!res) {
      leave_ram(), rs.held = kNoSlot;
      return false;
    }
    from_ram = true, slot = rs.held = rs.slot_of[s], slot_frames = in.frames;
    trig_note = (float)n;
    eng.Set(in.data, in.frames, in.rate, in.ch);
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
    prepare();
    if (!trigger(n)) {
      if (rows::row_of(p[10]) >= 1) wait_on = true, wait_off = false, wait_note = (uint8_t)n, wait_frames = 0;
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
      if (off) gate_closed();
    }
  }
  void gate_closed() {   // voice_note_off: LOOP GRAIN STRCH WAVE fade out, a streamed LOOP ends
    if (trig_pending) pend_off = true;
    else if (from_ram) eng.NoteOff();
    else if (mode_of(p[11]) == SampleModes::kLoop) stream.stop();
  }
  void event(const svc::Ev& e) {
    switch (e.type) {
      case EXB_EV_PARAM:
        if (e.a < 16) p[e.a] = (float)e.b / 128.0f;
        else if (e.a == kDecParam) dec = (int)(e.b / 128);
        break;
      case EXB_EV_TRIG:
        trig_seen = rs.ask = true;   // (LIBRARY: used now)
        play(e.a, (int)e.b);
        break;
      case EXB_EV_RELEASE:   // voice_note_off
        if (wait_on) wait_off = true;
        ++env_off;
        gate_closed();
        break;
      case EXB_EV_RESET:   // the voice leaves the machine: ram_release
        eng.Stop();
        stream.stop(), trig_pending = false;
        from_ram = wait_on = false, rs.held = kNoSlot;
        live = trig = false;
        break;
      default:
        break;
    }
  }
  void settle() {   // a 0x03 report: prepare_stream (no sample with the slot: the RAM note goes)
    prepare();
    const int row = rows::row_of(p[10]);
    if (!trig_seen && row < 1 && from_ram) eng.Stop(), from_ram = false, rs.held = kNoSlot;
    rs.select(row);
    trig_seen = false;
  }
  void msg(int, const uint8_t* d, int n) {   // LIBRARY: where a row is
    if (n >= 2 && d[0] == 'S') {
      if (d[1] == 'N') edit.slot = kNoSlot;
      edited(d, n);
    }
    if (pic.a.msg(d, n)) return;
    const int row = rs.msg(d, n);
    if (row && rs.file_of[row] == kNoSlot) file_gone(row);
  }
  bool sounding() const { return live || pic.busy() || rs.to_tell() || stream.underruns() != gaps_told || (prep_pending && rs.file_of[want_row] != kNoSlot); }
  bool render(int16_t* l, int16_t* r, bool st) {
    wait_step();
    wait_frames += svc::kBlock;
    stream_step();
    rs.tell();
    tell_gaps();
    pic.step(!live ? -1.0f : from_ram ? eng.Progress() : stream.progress());
    if (!live) {
      for (int s = 0; s < svc::kBlock; ++s) l[s] = r[s] = 0;
      return false;
    }
    float in[svc::kBlock], o[svc::kBlock], inr[svc::kBlock];
    float* rr = st ? inr : nullptr;
    const PlayOf pl = play_of(p);
    if (from_ram) {
      struct exb_pool_info info;   // the slot's frames, this block's (the pool may move them between blocks)
      const int16_t* pcm = exb_pool_head(slot, &info);
      if (pcm && info.head_frames == slot_frames) eng.Set(pcm, info.head_frames, info.rate, (int)info.channels);
      else eng.Stop();
      float gp[8];
      eng.SetLoop(pv ? 0.0f : pl.lpt);
      eng.Render(params(gp), in, svc::kBlock, rr);
      if (slot >= EXB_POOL_SLOTS && !eng.playing()) rs.held = kNoSlot;   // LIBRARY may write there again
    } else {
      const float semis = (p[8] - 64) + (p[9] - 64) / 64.0f + (trig_note - 60);
      const bool loop = kSampler ? pl.loop : p[14] >= 1 || mode_of(p[11]) == SampleModes::kLoop;
      const float a = pl.swap ? p[13] : p[12], b = pl.swap ? p[12] : p[13];
      stream.render(semis, a / 120.0f, b / 120.0f, loop, p[15] / 100.0f, in, svc::kBlock, rr);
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
