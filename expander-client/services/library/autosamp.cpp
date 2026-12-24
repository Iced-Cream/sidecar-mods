// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/autosamp.cpp - see autosamp.h.
#include "autosamp.h"

#include <math.h>

#include "../../upstream/core/msamp/sfz.h"
#include "../common/requests.h"

extern "C" int sniprintf(char* out, size_t cap, const char* f, ...);

namespace autosamp {
using namespace core::samp;
namespace {
constexpr char kFolder[] = "library/autosamp", kInstruments[] = "/shared/MULTISAMPLE";
constexpr uint64_t kArenaMax = 96ull << 20;   // upstream's most for the takes, kept: what a plan may ask for
constexpr uint32_t kBite = 1024;          // frames a step looks at
constexpr uint64_t kAnswer = 300000;      // a machine says what it plays
constexpr uint64_t kGrant = 15000000;     // the spare comes: the box may have to send its service first
constexpr uint64_t kQuiet = 10000000;     // the last note's end, which the next would cut
constexpr uint32_t kSoon = 10000;
constexpr uint32_t kBefore = 480;         // the spare's note may be heard this much before the step's frame
constexpr float kSilent = 1e-4f;          // -80 dBFS
constexpr int kDevices = 16, kComputer = 0x7F;   // exb_midi_out's: the devices' numbers at most
constexpr uint64_t kRefused = 2000000;    // a note nobody takes
// What the Rytm plays over MIDI (measured): notes 0..11 its tracks, each at its own pitch, 12..59 the selected track two
// octaves above the note, nothing from 60 on
constexpr int kTrackOf = 24, kTrackLo = 12 + kTrackOf, kTrackHi = 59 + kTrackOf;
constexpr uint16_t kNobody = 0x3FFF;
constexpr uint8_t kStem[kATracks] = {0, 1, 2, 2, 3, 4, 5, 5, 6, 6, 7, 7};
constexpr uint8_t kSliders[6] = {5, 6, 7, 11, 12, 14};   // CUT RES ENV ATK DEC REL in a JUNO patch
const char* const kTrackNames[kATracks] = {"BD", "SD", "RS", "CP", "BT", "LT", "MT", "HT", "CH", "OH", "CY", "CB"};
const char* const kPortNames[kAPorts] = {"USB", "DEV", "RYTM"};
const char* const kInNames[3] = {"L+R", "L", "R"};

int scan(const char*& s) {                // upstream's scan_int
  int v = 0, sign = 1;
  if (*s == '-') sign = -1, ++s;
  for (; *s >= '0' && *s <= '9'; ++s)
    if (v < 100000000) v = v * 10 + (*s - '0');
  return v * sign;
}
const char* after(const char* s, const char* with) { return txt::starts(s, with) ? s + strlen(with) : nullptr; }
uint8_t to7(float v) { return (uint8_t)(!(v > 0) ? 0 : v >= 127 ? 127 : (int)(v + 0.5f)); }
float size(float v) { return v < 0 ? -v : v; }
}  // namespace

void Auto::init(pools::Pools* p, presets::Presets* r, sampler::Sampler* s, loopfind::Finder* f) {
  void (*const c)(void*, const char*, bool) = came;
  void* const x = ctx;
  memset(static_cast<void*>(this), 0, sizeof *this);
  came = c, ctx = x, pools = p, pre = r, samp = s, finder = f;
  cfg = run = Plan();
  inst = kNobody;
  changed = true;
}

// ---- a run begins and ends

// What it plays, with its name: "FM_<name>", for the instrument, unless the plan has one
void Auto::sound(int k, const uint8_t* b, const char* what, const char* who) {
  char nm[40];
  kind = (uint8_t)k;
  memcpy(patch, b, k == presets::kJuno ? presets::kJunoBytes : presets::kFmBytes);
  sniprintf(nm, sizeof nm, k == presets::kJuno ? "JUNO_%.20s" : "FM_%.10s", what);
  sampler::safe_name(run.name[0] ? run.name : nm, name, sizeof name);
  sniprintf(from_, sizeof from_, "%s \"%s\"", who, what);
  for (int i = 0; i < 6; ++i) knob[i] = to7(run.knobs[1 + i]);
  knob[6] = 127;                          // LEN: the gate held until the note's end
}
// (asked with the end of a note that is not on)
int Auto::first_device(int channel, int note) {
  for (int k = 0; k < kDevices; ++k)
    if (exb_midi_out(k, 0x80 | (channel & 15), note, 0) == 0) return k;
  return -1;
}
bool Auto::begin(const Plan& p, char* err, int cap) {
  const auto no = [&](const char* f, auto... a) { return sniprintf(err, (size_t)cap, f, a...), false; };
  if (busy()) return no("busy: %s", words);
  if (!samp->free(err, cap)) return false;
  run = p;
  if (run.step < 1) run.step = 1;
  if (run.lo < 0) run.lo = 0;
  if (run.hi > 127) run.hi = 127;
  if (run.src == kATrack && run.chro) {
    while (run.lo < kTrackLo) run.lo += run.step;   // (the notes of the plan it can play)
    if (run.hi > kTrackHi) run.hi = kTrackHi;
    if (run.lo > run.hi) return no("a track plays notes %d to %d", kTrackLo, kTrackHi);
  }
  if (run.hi < run.lo) run.hi = run.lo;
  if (run.nvel < 1) run.nvel = 1, run.vels[0] = 100;
  if (run.nvel > 8) run.nvel = 8;
  for (int i = 1; i < run.nvel; ++i)      // ascending
    for (int j = i; j > 0 && run.vels[j] < run.vels[j - 1]; --j) {
      const uint8_t v = run.vels[j];
      run.vels[j] = run.vels[j - 1], run.vels[j - 1] = v;
    }
  if (run.rr < 1) run.rr = 1;
  if (run.rr > 4) run.rr = 4;
  if (run.hold_ms < 50) run.hold_ms = 50;
  if (run.hold_ms > 20000) run.hold_ms = 20000;
  if (run.tail_ms > 20000) run.tail_ms = 20000;
  if (run.gap_ms > 20000) run.gap_ms = 20000;
  if (run.track < 0 || run.track >= kATracks) run.track = 0;
  if (run.port >= kAPorts) run.port = kPortUsb;
  if (run.in > kInR) run.in = kInLR;
  const int pat = run.pat < 0 ? 0 : run.pat > 127 ? 127 : run.pat;
  char nm[presets::kShown];
  if (run.src == kAFm) {
    const int rows = pre->lists.rows(presets::kFm), e = pat >= rows ? rows - 1 : pat;
    const uint8_t* const b = pre->patch(presets::kFm, e, nm);
    if (!b) return no("FM entry %d: empty or not on the card", e);
    sound(presets::kFm, b, nm, "6-OP FM");
  } else if (run.src == kAJuno) {
    const char* what;
    const uint8_t* const b = presets::Presets::factory(pat, &what);
    for (int j = 0; j < 6; ++j) run.knobs[1 + j] = b[kSliders[j]];   // the patch's own
    sound(presets::kJuno, b, what, "JUNO factory patch");
  } else if (run.src == kATrack) {
    sniprintf(from_, sizeof from_, "the Rytm's track %s (Overbridge IN %d), MIDI channel %d%s", kTrackNames[run.track], 2 + kStem[run.track],
              run.midi_ch + 1, run.chro ? ", chromatic" : "");
    sniprintf(nm, sizeof nm, "RYTM_%s", kTrackNames[run.track]);
  } else if (run.src == kAExt) {
    // An output that is not there says so to a message: the end of a note that is not on
    const int off = 0x80 | (run.midi_ch & 15);
    if (run.port == kPortUsb && exb_midi_out(kComputer, off, run.lo, 0)) return no("no computer on the USB MIDI port");
    dst = kComputer;
    if (run.port == kPortDev) {           // the first there is, as upstream
      const int first = first_device(run.midi_ch, run.lo);
      dst = (uint8_t)first;
      if (first < 0) return no("no USB MIDI device on the USB-A ports");
    }
    sniprintf(from_, sizeof from_, "an external synth: MIDI %s channel %d, AUDIO IN %s", kPortNames[run.port], run.midi_ch + 1, kInNames[run.in]);
    sniprintf(nm, sizeof nm, "EXT_CH%d", run.midi_ch + 1);
  }
  if (!spare()) sampler::safe_name(run.name[0] ? run.name : nm, name, sizeof name);
  if (run.src == kAVoice) name[0] = 0;    // (once it has said what it plays)
  ch = run.src == kAExt && run.in == kInLR ? 2 : 1;
  const bool one = run.src == kATrack && !run.chro;
  const int notes = one ? 1 : (run.hi - run.lo) / run.step + 1;
  takes = 0;
  for (int n = 0; n < notes; ++n)
    for (int v = 0; v < run.nvel; ++v)
      for (int r = 0; r < run.rr; ++r) {
        if (takes >= kMostTakes) return no("more than %d takes", kMostTakes);
        Take& x = t[takes++];
        x = Take{};
        x.note = (uint8_t)(one ? 60 : run.lo + n * run.step), x.vel = run.vels[v], x.layer = (uint8_t)v, x.rr = (uint8_t)r;
      }
  const uint64_t per = (run.hold_ms + run.tail_ms) * (kRate / 1000) + kRate / 10, need = (uint64_t)takes * per * (uint64_t)ch * 4;
  if (need > kArenaMax)
    return no("%d takes need %lu MB (at most %lu): fewer notes, layers or a shorter hold / tail", takes, (unsigned long)(need >> 20), (unsigned long)(kArenaMax >> 20));
  cur = written = loops = moved = 0, best = 0;
  error[0] = sfz[0] = 0;
  gain = 1, gain_db = lat_ms = peak = 0, release = 0;
  job = 0, back = appending = given = sure = sent = false, have = filled = 0;
  while (best + 1 < takes && t[best + 1].note == t[0].note) ++best;   // (the velocities ascend:) the loudest of the first note
  best -= run.rr - 1;                     // its first round robin
  label();
  set(kATaking);
  since = exb_now();
  phase = run.src == kAVoice ? kAsk : spare() ? kSpare : kArm;
  if (phase == kAsk)
    for (int k = 0; k < req::kTracks; ++k)
      if (recmsg::kVoiceOfTrack[k] == run.voice) pre->ask_track(k, since);
  if (phase == kSpare) tell_mod(kind == presets::kJuno ? 2 : 1);
  char line[160];
  sniprintf(line, sizeof line, "asamp: %d takes (%d notes x %d velocities x %d round robins)", takes, notes, run.nvel, run.rr);
  exb_log(line);
  return true;
}
void Auto::tell_mod(int k) {
  const uint8_t m[3] = {'P', 'V', (uint8_t)k};
  told = (uint8_t)k, untold = exb_tell(m, sizeof m) != 0;
}
void Auto::over(int s) {
  if (sent) note(false);
  if (samp->raw_state() != sampler::Sampler::kRawNone) samp->raw_over();
  if (told) tell_mod(0);
  if (job > 0) exb_job_cancel(job);       // (its DONE is nobody's then)
  phase = kRest, tidy = true, job = 0, back = false;
  set(s);
}
void Auto::fail(const char* why) {
  char line[128];
  txt::copy(error, sizeof error, why);
  sniprintf(line, sizeof line, "asamp: %s: %s", name[0] ? name : "-", why);
  exb_log(line);
  over(kAFailed);
}
void Auto::label() {
  char n[8];
  note_name(t[cur].note, n);
  sniprintf(words, sizeof words, "%s v%d %d/%d", n, t[cur].vel, cur + 1, takes);
  changed = true;
}

// ---- the spare machine

bool Auto::msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (inst == kNobody || who != inst || n < 2) return false;
  const uint8_t c = kind == presets::kJuno ? 'J' : 'F';
  if (d[0] != c) return true;             // (the one before it)
  if (d[1] == 'W') {
    given = sure = false;
    uint8_t m[presets::kHead + 1 + presets::kFmBytes] = {c, 'L'};
    const int bytes = kind == presets::kJuno ? presets::kJunoBytes : presets::kFmBytes;
    memcpy(m + 2, &rev, 4), m[6] = 1, m[7] = 0, m[8] = 1, m[9] = 1;
    memcpy(m + presets::kHead + 1, patch, (size_t)bytes);
    if (exb_send(inst, EXB_EV_MSG, 0, 0, m, presets::kHead + 1 + bytes, 0) == 0) given = give();   // (lost: it asks again)
  } else if (d[1] == 'K' && n == 8) {
    exb_send(inst, EXB_EV_MSG, 0, 0, d, 8, 0);   // its knobs are where they should be
  } else if (d[1] == 'V' && n >= 9 && given) {
    sure = sure || (!d[2] && !memcmp(d + 3, knob, 6));
  }
  return true;
}
// PAT 0, the list's one row, and the knobs. JUNO plays a patch's own six until its knobs have been there or move, so they
// go there first
bool Auto::give() {
  bool ok = true;
  const auto param = [&](int i, int v, int late) { ok = ok && exb_send(inst, EXB_EV_PARAM, i, v * 128, nullptr, 0, late) == 0; };
  param(0, 0, 0);
  if (kind == presets::kJuno)
    for (int i = 0; i < 6; ++i) param(1 + i, patch[kSliders[i]] & 127, 0);
  for (int i = 0; i < 7; ++i) param(1 + i, knob[i], kind == presets::kJuno ? 480 : 0);
  return ok;
}
void Auto::spare_step(uint64_t now) {
  int first, count;
  const uint16_t is = exb_part(req::kSpare, 0, &first, &count) == 0 && count > 0 ? (uint16_t)first : kNobody;
  if (is != inst) {
    if (inst != kNobody && phase > kSpare && phase <= kStop) return inst = is, fail("the machine that plays it is gone");
    inst = is, given = sure = false, ++rev;
    if (!rev) rev = 1;
  }
  if (phase != kSpare) return;
  if (sure) return void(phase = kArm);
  if (now - since > kGrant) return fail(inst == kNobody ? "the Expander has no room for the machine that plays it" : "the machine that plays it does not answer");
  if (inst == kNobody || now < at_us) return;
  at_us = now + 50000;
  if (!given) return;                     // (its list first: it asks)
  const uint8_t m[2] = {(uint8_t)(kind == presets::kJuno ? 'J' : 'F'), 'Q'};
  exb_send(inst, EXB_EV_MSG, 0, 0, m, sizeof m, 0);
}

// ---- the takes

bool Auto::note(bool on) {
  const Take& x = t[cur];
  sent = on;
  if (spare()) return exb_send(inst, on ? EXB_EV_TRIG : EXB_EV_RELEASE, x.note, x.vel < 1 ? 1 : x.vel, nullptr, 0, 0) == 0;
  const uint8_t m[3] = {(uint8_t)((on ? 0x90 : 0x80) | (run.midi_ch & 15)), (uint8_t)(run.src == kAExt ? x.note : run.chro ? x.note - kTrackOf : run.track), on ? x.vel : (uint8_t)0};
  if (run.src == kAExt && run.port != kPortRytm) return exb_midi_out(dst, m[0], m[1], m[2]) == 0;
  return exb_box_midi(m, 3) == 0;
}
void Auto::take_step(uint64_t now, uint64_t frame) {
  using S = sampler::Sampler;
  const uint64_t gone = now - since;
  if (phase == kAsk) {
    for (int k = 0; k < req::kTracks; ++k) {
      const presets::Voice* const v = recmsg::kVoiceOfTrack[k] == run.voice ? pre->playing_on(k) : nullptr;
      if (!v) continue;
      char nm[presets::kShown], who[48];
      const uint8_t* const b = pre->patch(v->kind, v->pat, nm);
      if (!b) return fail("its FM voice is empty or not on the card");
      for (int i = 0; i < 7; ++i) run.knobs[1 + i] = v->knob[i];
      sniprintf(who, sizeof who, "Sidecar voice %d, %s", run.voice + 1, v->kind == presets::kJuno ? "JUNO" : "6-OP FM");
      sound(v->kind, b, nm, who);
      tell_mod(v->kind == presets::kJuno ? 2 : 1);
      return since = now, void(phase = kSpare);
    }
    if (gone < kAnswer) return;
    char why[64];
    sniprintf(why, sizeof why, "voice %d plays neither 6-OP FM nor JUNO", run.voice + 1);
    return fail(why);
  }
  if (phase == kSpare) return;
  if (phase == kArm) {
    if (samp->raw_state() == S::kRawNone) {
      const uint8_t l = spare() ? recmsg::kAutoPort : (uint8_t)(run.src == kATrack ? 2 + kStem[run.track] : run.in == kInR ? 11 : 10);
      char why[64];
      if (!samp->record(l, ch == 2 ? 11 : recmsg::kNoPort, 3600, why, sizeof why)) return fail(why);
      return;
    }
    if (samp->raw_state() == S::kRawFailed) return fail(samp->status().error);
    if (samp->raw_state() == S::kRawRuns && samp->messages()) since = now, phase = kNext;
    return;
  }
  if (samp->raw_state() == S::kRawFailed) return fail(samp->status().error);
  if (phase == kStop) {
    if (samp->raw_state() != S::kRawReady) return;
    if (told) tell_mod(0);
    for (int i = 0; i < takes; ++i) {     // (no more than there is)
      const uint32_t n = samp->raw_frames();
      if (t[i].on > n) t[i].on = n;
      if (t[i].end > n) t[i].end = n;
    }
    cur = 0, pos = t[0].on, tops[0] = tops[1] = 0, phase = kPeaks;
    return set(kAWriting);
  }
  if (samp->raw_state() != S::kRawRuns) return fail("the recording is over an hour");
  Take& x = t[cur];
  const uint32_t here = (uint32_t)(frame > samp->raw_start() ? frame - samp->raw_start() : 0);
  switch (phase) {
    case kNext:
      if (!note(true)) {                  // (no room: at the next step)
        sent = false;
        if (gone > kRefused) fail("nothing takes its notes");
        return;
      }
      label();
      x.on = spare() ? here > kBefore ? here - kBefore : 0 : here;
      since = now, phase = kHold;
      break;
    case kHold:
      if (gone < run.hold_ms * 1000ull || !note(false)) return;
      x.off = here, since = now, heard = samp->messages() + 1, quiet = 0, phase = kTail;   // (the message on its way is of the note too)
      break;
    case kTail:
    case kGap:
      if (spare() && samp->messages() != heard && (int32_t)(samp->messages() - heard) > 0) heard = samp->messages(), quiet = samp->level_now() < kSilent ? quiet + 1 : 0;
      if (phase == kTail) {               // upstream's: 100 ms of silence end the spare's
        if (gone < run.tail_ms * 1000ull && !(spare() && quiet >= 2)) return;
        x.end = here, phase = kGap;
        if (cur + 1 == takes) return phase = kStop, samp->stop();
        if (!spare()) since = now;
        return;
      }
      if (spare() ? quiet < 2 && gone < kQuiet : gone < run.gap_ms * 1000ull) return;
      ++cur, since = now, phase = kNext;
      break;
    default: break;
  }
}

// ---- the work

bool Auto::ran(int job_now, uint64_t now) {
  if (job_now > 0) return job = job_now, true;
  return at_us = now + kSoon, false;      // (too many jobs)
}
bool Auto::done(const struct exb_event& e) {
  if (tidy_job > 0 && e.a == (uint32_t)tidy_job) return tidy_job = 0, true;
  if (job <= 0 || e.a != (uint32_t)job) return false;
  return job = 0, back = true, code = (int)e.b, got = e.n, true;
}
bool Auto::data(uint32_t p, uint32_t end, uint64_t now) {
  const uint32_t frame = 4u * (uint32_t)ch;
  if (back) {
    back = false;
    if (code || got != asked * frame) return fail("the recording cannot be read"), false;
    have = asked;
  }
  if (p >= at && p < at + have) return true;
  have = 0, at = p, asked = end - p < kRead / frame ? end - p : kRead / frame;
  ran(exb_file_read(sampler::Sampler::raw_file(), sampler::Sampler::kRawHead + (uint64_t)p * frame, in, (int)(asked * frame)), now);
  return false;
}
// The loudest of all, and where each of the spare's notes begins to sound
void Auto::peaks(uint64_t now) {
  Take& x = t[cur];
  if (pos == x.on) x.a = x.end;
  if (pos < x.end) {
    if (!data(pos, x.end, now)) return;
    const uint32_t left = at + have - pos, n = left < kBite ? left : kBite;
    const float* s = sample(pos);
    for (uint32_t i = 0; i < n; ++i)
      for (int c = 0; c < ch; ++c) {
        const float v = size(*s++);
        if (v > peak) peak = v;
        if (cur == best && v > tops[c]) tops[c] = v;
        if (v > kSilent && x.a == x.end) x.a = pos + i;
      }
    pos += n;
    if (pos < x.end) return;
  }
  if (++cur < takes) return void(pos = t[cur].on);
  if (peak < 1e-6f) return fail("no sound in any take");
  gain = 0.891f / peak;
  if (gain > 1000) gain = 1000;
  gain_db = 20 * log10f(gain), floor = db_to_lin(-60.0f) / gain;
  first[0] = first[1] = ~0u, pos = t[best].on;
  if (!spare() && run.lat_ms < 0) return void(phase = kOnset);
  gains();
}
// Upstream's latency: how long after its note the loudest take of the first note is over a tenth of its peak
void Auto::onset(uint64_t now) {
  const Take& x = t[best];
  if (pos < x.end) {
    if (!data(pos, x.end, now)) return;
    const uint32_t left = at + have - pos, n = left < kBite ? left : kBite;
    const float* s = sample(pos);
    for (uint32_t i = 0; i < n; ++i)
      for (int c = 0; c < ch; ++c)
        if (size(*s++) > tops[c] * 0.1f && first[c] == ~0u) first[c] = pos + i - x.on;
    pos += n;
    if (pos < x.end && first[0] == ~0u && first[1] == ~0u) return;
  }
  gains();
}
void Auto::gains() {
  if (!spare()) {
    const uint32_t on = first[0] < first[1] ? first[0] : first[1];
    const uint32_t lat = run.lat_ms >= 0 ? (uint32_t)run.lat_ms * (kRate / 1000) : on == ~0u ? 0 : on;
    const uint32_t cut = lat > kRate / 500 ? lat - kRate / 500 : 0;
    lat_ms = (float)lat * 1000.0f / (float)kRate;
    for (int i = 0; i < takes; ++i) t[i].a = t[i].on + cut < t[i].end ? t[i].on + cut : t[i].on;
  }
  cur = -1;
  next_take();
}
void Auto::next_take() {
  if (++cur >= takes) return void((phase = kText, region = -1, filled = 0));
  Take& x = t[cur];
  label();
  pos = x.a, last = 0, from = to = 0, phase = kEnds;
  const uint32_t hold = x.off > x.a ? x.off - x.a : 0;
  if (!finder) return;
  finder->clear();
  if (run.loop && hold > kRate / 4) from = x.a + hold / 4, to = x.a + hold - kRate / 50;
}
void Auto::ends(uint64_t now) {
  Take& x = t[cur];
  if (pos < x.end) {
    if (!data(pos, x.end, now)) return;
    const uint32_t left = at + have - pos, n = left < kBite ? left : kBite;
    const float* const s = sample(pos);
    for (uint32_t i = n * (uint32_t)ch; i-- > 0;)
      if (size(s[i]) > floor) {
        last = pos + i / (uint32_t)ch + 1;
        break;
      }
    const uint32_t a = from > pos ? from : pos, b = to < pos + n ? to : pos + n;   // (a loop is found on L)
    if (a < b) finder->feed(sample(a), (uint32_t)ch, b - a);
    pos += n;
    if (pos < x.end) return;
  }
  x.silent = last <= x.a;
  if (x.silent) return next_take();       // left out of the instrument
  const uint32_t e = last + kRate / 100 < x.end ? last + kRate / 100 : x.end;   // 10 ms more, faded
  x.n = e - x.a;
  if (to > from && to <= x.end && finder->sustained()) {
    finder->begin(100, 0.3f);
    return void(phase = kLoop);
  }
  begin_file();
}
// The loop's end is played into what comes before its start, unless it is clean as it is
void Auto::ended() {
  Take& x = t[cur];
  const Loop& l = finder->loop;
  if (l.ok) {
    x.loop = true, x.ls = from + l.s - x.a, x.le = from + l.e - x.a, ++loops;
    if (l.score > 0.003f) {
      const uint32_t third = (l.e - l.s) / 3;
      x.xf = third < kFade ? third : kFade;
      return void((phase = kSeam, pos = 0));
    }
  }
  begin_file();
}
void Auto::seam(uint64_t now) {
  const Take& x = t[cur];
  const bool second = pos != 0;
  const uint32_t p = x.a + (second ? x.le : x.ls) - x.xf;
  if (p + x.xf > at + have) have = 0;     // (all of it at once)
  if (!data(p, p + x.xf, now)) return;
  const float* const s = sample(p);
  for (uint32_t i = 0; i < x.xf; ++i) {
    const float a = 1.5707963f * (((float)i + 0.5f) / (float)x.xf), w = second ? cosf(a) : sinf(a);
    for (int c = 0; c < ch; ++c) {
      float& f = fade[i * (uint32_t)ch + (uint32_t)c];
      f = (second ? f : 0) + s[i * (uint32_t)ch + (uint32_t)c] * w;
    }
  }
  if (second) return begin_file();
  pos = 1;
}
void Auto::file(int i, char* o, int cap) const {
  char n[8];
  note_name(t[i].note, n);
  for (char* c = n; *c; ++c)
    if (*c == '#') *c = 's';
  sniprintf(o, (size_t)cap, "%s_%s_v%d_rr%d.wav", name, n, t[i].vel, t[i].rr + 1);
}
void Auto::begin_file() {
  const Take& x = t[cur];
  filled = (uint32_t)wav_header(out, ch, 24, kRate, x.n, x.loop, x.ls, x.loop ? x.le - 1 : 0, x.note);
  pos = x.a, phase = kWrite;
}
void Auto::write(uint64_t now) {
  Take& x = t[cur];
  const uint32_t end = x.a + x.n, frame = 3u * (uint32_t)ch;
  if (back && appending) {
    back = appending = false;
    if (code) return fail("write failed (card full?)");
    filled = 0;
    if (pos == end) return ++written, next_take();
  }
  if (pos < end && filled + kBite * frame < sizeof out) {
    if (!data(pos, end, now)) return;
    const uint32_t left = at + have - pos, n = left < kBite ? left : kBite, fout = kRate / 100 < x.n / 2 ? kRate / 100 : x.n / 2;
    const float* s = sample(pos);
    uint8_t* o = out + filled;
    for (uint32_t i = 0; i < n; ++i) {
      const uint32_t k = pos + i - x.a;
      const float g = k >= x.n - fout ? gain * ((float)(x.n - k) / (float)fout) : gain;
      const bool seamed = x.xf && k < x.le && k >= x.le - x.xf;
      for (int c = 0; c < ch; ++c, ++s, o += 3) put24(o, (seamed ? fade[(k - (x.le - x.xf)) * (uint32_t)ch + (uint32_t)c] : *s) * g);
    }
    pos += n, filled += n * frame;
    if (pos < end) return;
    if (filled & 1) out[filled++] = 0;    // RIFF's pad byte (the header's bytes are even)
  }
  char f[64], to_[96];
  file(cur, f, sizeof f);
  sniprintf(to_, sizeof to_, "%s/%s", kFolder, f);
  appending = ran(exb_file_append(to_, out, (int)filled), now);
}
// The .sfz, some regions at a time: zones halfway between the notes, layers between the velocities
void Auto::text(uint64_t now) {
  char* const o = reinterpret_cast<char*>(out);
  const auto put = [&](const char* f, auto... a) { filled += (uint32_t)sniprintf(o + filled, sizeof out - filled, f, a...); };
  if (back) {
    back = false;
    if (code) return fail("cannot write the .sfz");
    filled = 0;
    if (region == takes) return samp->raw_over(), void((phase = kMove, moved = 0));
  }
  if (region < 0) {
    region = zones = 0, release = kRate / 4;
    for (int i = 0; i < takes; ++i) {
      if (t[i].silent) continue;
      if (!zones || zone[zones - 1] != t[i].note) zone[zones++] = t[i].note;   // (they ascend)
      if (t[i].a + t[i].n > t[i].off && t[i].a + t[i].n - t[i].off > release) release = t[i].a + t[i].n - t[i].off;
    }
    if (!zones) return fail("no sound in any take");
    if (release > 10 * kRate) release = 10 * kRate;
    put("// Auto-sampled by the Sidecar: %s\n// notes %d..%d every %d, %d velocity layer%s, %d round robin%s, hold %lu ms; normalised %d dB (one gain), %d loops\n",
        from_, run.lo, run.hi, run.step, run.nvel, run.nvel > 1 ? "s" : "", run.rr, run.rr > 1 ? "s" : "", (unsigned long)run.hold_ms, (int)gain_db, loops);
    put("<control> default_path=samples/\n<global> ampeg_release=%d.%02d\n", (int)(release / kRate), (int)(release % kRate * 100 / kRate));
  }
  for (int k = 0; k < 8 && region < takes; ++k, ++region) {
    const Take& x = t[region];
    if (x.silent) continue;
    int z = 0;
    while (zone[z] != x.note) ++z;
    const int v = x.layer;
    char f[64];
    file(region, f, sizeof f);
    put("<region> sample=%s lokey=%d hikey=%d pitch_keycenter=%d lovel=%d hivel=%d", f, z ? (zone[z - 1] + x.note) / 2 + 1 : 0,
        z == zones - 1 ? 127 : (x.note + zone[z + 1]) / 2, x.note, v ? (run.vels[v - 1] + run.vels[v]) / 2 + 1 : 1, v == run.nvel - 1 ? 127 : (run.vels[v] + run.vels[v + 1]) / 2);
    if (run.rr > 1) put(" seq_length=%d seq_position=%d", run.rr, x.rr + 1);
    if (x.loop) put(" loop_mode=loop_sustain loop_start=%lu loop_end=%lu\n", (unsigned long)x.ls, (unsigned long)(x.le - 1));
    else put(" loop_mode=no_loop\n");
  }
  if (region < takes && filled < sizeof out - 8 * 256) return;
  char to_[96];
  sniprintf(to_, sizeof to_, "%s/%s.sfz", kFolder, name);
  ran(exb_file_append(to_, out, (int)filled), now);
}
const char* Auto::target(char* o, int cap) const {
  char f[64];
  if (moved == takes) return sniprintf(o, (size_t)cap, "%s/%s/%s.sfz", kInstruments, name, name), o;
  file(moved, f, sizeof f);
  return sniprintf(o, (size_t)cap, "%s/%s/samples/%s", kInstruments, name, f), o;
}
// Into the instrument's folder, the .sfz last. A file of that name goes, as 0.5.3 writes over it, unless a computer put it there
void Auto::move(uint64_t now) {
  while (moved < takes && t[moved].silent) ++moved;
  char to_[160], from_there[96], f[64];
  target(to_, sizeof to_);
  if (phase == kClear) {
    if (!back) return void(ran(exb_job(EXB_JOB_DELETE, to_, nullptr), now));
    back = false;
    if (code && code != EXB_DONE_ABSENT) return fail(code == EXB_DONE_DENIED ? "a computer put a file of that name there" : "cannot create a sample file");
    phase = kMove;
  }
  if (!back) {
    if (moved == takes) sniprintf(f, sizeof f, "%s.sfz", name);
    else file(moved, f, sizeof f);
    sniprintf(from_there, sizeof from_there, "%s/%s", kFolder, f);
    return void(ran(exb_job(EXB_JOB_MOVE, from_there, to_), now));
  }
  back = false;
  if (code == EXB_DONE_EXISTS) return void(phase = kClear);
  if (code) return fail(moved == takes ? "cannot write the .sfz" : "cannot create a sample file");
  came(ctx, to_, true);
  if (++moved > takes) phase = kAdd;
}
void Auto::add(uint64_t now, bool playing) {
  if (!pools->ready()) return void(at_us = now + kSoon);   // (another project's lists are being read)
  char to_[160], line[240];
  int row = -1;
  moved = takes, target(to_, sizeof to_);
  txt::copy(target_, sizeof target_, to_);
  txt::copy(sfz, sizeof sfz, to_ + 7);    // as the page shows a path: below /shared
  const int r = pools->add_take(pools::kInstr, to_, &row, playing);
  sniprintf(line, sizeof line, "asamp: %s: %d samples (%d silent left out), %d loops, gain %d dB; the INSTRUMENTS pool: %s", sfz, written,
            takes - written, loops, (int)gain_db, pools::result_text(r));
  exb_log(line);
  over(kADone);
}
void Auto::work(uint64_t now, bool playing) {
  if (job > 0 || now < at_us) return;
  switch (phase) {
    case kPeaks: return peaks(now);
    case kOnset: return onset(now);
    case kEnds: return ends(now);
    case kLoop:
      if (finder->step()) ended();
      return;
    case kSeam: return seam(now);
    case kWrite: return write(now);
    case kText: return text(now);
    case kMove:
    case kClear: return move(now);
    case kAdd: return add(now, playing);
    default: return;
  }
}

void Auto::step(uint64_t now, uint64_t frame, bool playing) {
  if (untold) tell_mod(told);
  if (tidy && phase == kRest && !tidy_job) {   // what an earlier run left
    const int j = exb_job(EXB_JOB_DELETE, kFolder, nullptr);
    if (j > 0) tidy_job = j, tidy = false;
  }
  if (tidy_job) return;
  if (state == kATaking) {
    if (spare() && phase != kAsk) spare_step(now);
    if (state == kATaking) take_step(now, frame);
  } else if (state == kAWriting) {
    work(now, playing);
  }
  if (phase == kRest || phase > kStop) inst = kNobody;
}
uint32_t Auto::due() const {
  if (untold || (tidy && phase == kRest)) return kSoon;
  if (state == kATaking) return tidy_job ? ~0u : 1000;
  if (state != kAWriting || job > 0) return ~0u;
  const uint64_t now = exb_now();
  return at_us > now ? (uint32_t)(at_us - now) : 0;
}

// ---- the page

void Auto::cancel() {
  if (busy() && phase < kMove) over(kACancelled), exb_log("asamp: cancelled, nothing kept");   // (moving: it is done in a moment)
}
void Auto::status(core::samp::AStatus* s) const {
  *s = core::samp::AStatus();
  s->state = state, s->done = state == kATaking ? cur : takes, s->total = takes, s->written = written, s->loops = loops;
  s->lat_ms = lat_ms, s->gain_db = gain_db;
  txt::copy(s->label, sizeof s->label, words), txt::copy(s->name, sizeof s->name, name);
  txt::copy(s->sfz, sizeof s->sfz, sfz), txt::copy(s->error, sizeof s->error, error);
  s->layers = run.nvel, s->rr = run.rr;
  if (state != kADone) return;
  uint64_t bytes = 0;
  for (int i = 0; i < takes; ++i)
    if (!t[i].silent) bytes += (uint64_t)t[i].n * 3 * (uint64_t)ch;
  s->zones = zones, s->kb = (uint32_t)(bytes >> 10);
}
int Auto::entries(ASrc s) const {
  return s == kAFm ? pre->lists.rows(presets::kFm) : s == kAJuno ? 128 : s == kATrack ? kATracks : s == kAExt ? 16 * kAPorts : 8;
}
void Auto::names(const Plan& p, char* src, int scap, char* in_, int icap) const {
  char nm[presets::kShown];
  const auto say = [](char* o, int cap, const char* f, auto... a) { sniprintf(o, (size_t)cap, f, a...); };
  if (p.src == kAFm) {
    const int rows = entries(kAFm), e = p.pat < 0 ? 0 : p.pat >= rows ? rows - 1 : p.pat;
    if (!pre->patch(presets::kFm, e, nm)) txt::copy(nm, sizeof nm, "(EMPTY)");
    say(src, scap, "%s", nm), say(in_, icap, "FM_%s", nm);
  } else if (p.src == kAJuno) {
    const char* what;
    presets::Presets::factory(p.pat < 0 ? 0 : p.pat > 127 ? 127 : p.pat, &what);
    say(src, scap, "%.12s", what), say(in_, icap, "JUNO_%.20s", what);
  } else if (p.src == kAVoice) {
    say(src, scap, "VOICE %d", p.voice + 1), say(in_, icap, "VOICE%d", p.voice + 1);
  } else if (p.src == kATrack) {
    const char* const n = kTrackNames[p.track < 0 ? 0 : p.track >= kATracks ? kATracks - 1 : p.track];
    say(src, scap, "%s", n), say(in_, icap, "RYTM_%s", n);
  } else {
    say(src, scap, "%s %d", kPortNames[p.port < kAPorts ? p.port : 0], (p.midi_ch & 15) + 1), say(in_, icap, "EXT_CH%d", (p.midi_ch & 15) + 1);
  }
  if (p.name[0]) say(in_, icap, "%s", p.name);
}

// ---- the words

int Auto::command(const char* line, txt::Out* o) {
  if (!txt::starts(line, "asamp") || (line[5] && line[5] != '=')) return 0;
  char err[100] = "";
  bool ok = true;
  const auto no = [&](const char* why) { ok = false, txt::copy(err, sizeof err, why); };
  if (line[5]) {
    const char *v = line + 6, *a;
    changed = true;
    if ((a = after(v, "src:"))) {
      const char* s;
      if ((s = after(a, "fm:"))) cfg.src = kAFm, cfg.pat = scan(s);
      else if ((s = after(a, "juno:"))) cfg.src = kAJuno, cfg.pat = scan(s);
      else if ((s = after(a, "voice:"))) cfg.src = kAVoice, cfg.voice = (scan(s) - 1) & 7;
      else if ((s = after(a, "track:"))) {
        const int k = scan(s) - 1;
        cfg.src = kATrack, cfg.track = k < 0 ? 0 : k >= kATracks ? kATracks - 1 : k, cfg.midi_ch = cfg.track;
        if (*s == ':') ++s, cfg.midi_ch = (scan(s) - 1) & 15;
        cfg.chro = txt::same(s, ":chro");
      } else if ((s = after(a, "ext")) && (!*s || *s == ':')) {
        cfg.src = kAExt;
        while (*s == ':') {
          const char* e;
          ++s;
          if ((e = after(s, "usb"))) cfg.port = kPortUsb, s = e;
          else if ((e = after(s, "dev"))) cfg.port = kPortDev, s = e;
          else if ((e = after(s, "rytm"))) cfg.port = kPortRytm, s = e;
          else if ((e = after(s, "lr"))) cfg.in = kInLR, s = e;
          else if ((e = after(s, "l"))) cfg.in = kInL, s = e;
          else if ((e = after(s, "r"))) cfg.in = kInR, s = e;
          else if (*s >= '0' && *s <= '9') cfg.midi_ch = (scan(s) - 1) & 15;
          else break;
        }
        if (*s) no("src:ext[:usb|dev|rytm][:CH][:lr|l|r]");
      } else no("src:fm:PAT|juno:PAT|voice:V|track:T[:CH[:chro]]|ext[:PORT][:CH][:IN]");
    } else if ((a = after(v, "notes:"))) {
      char b[3][8] = {"", "", ""};
      for (int k = 0, j = 0; *a && k < 3; ++a) {
        if (*a == ':') ++k, j = 0;
        else if (j < 7) b[k][j++] = *a, b[k][j] = 0;
      }
      const int lo = core::msamp::note_value(b[0]), hi = core::msamp::note_value(b[1]);
      const char* s = b[2];
      if (lo < 0 || hi < 0) no("notes:LO:HI[:STEP] (c2:c6:3 or 36:84:3)");
      else cfg.lo = lo, cfg.hi = hi, cfg.step = *s ? scan(s) : cfg.step;
    } else if ((a = after(v, "vel:"))) {
      int n = 0;
      while (*a && n < 8) {
        const int x = scan(a);
        if (x >= 1 && x <= 127) cfg.vels[n++] = (uint8_t)x;
        if (*a != ',') break;
        ++a;
      }
      if (n) cfg.nvel = n;
      else no("vel:V[,V..] (1..127, up to 8)");
    } else if ((a = after(v, "rr:"))) cfg.rr = scan(a);
    else if ((a = after(v, "hold:"))) cfg.hold_ms = (uint32_t)scan(a);
    else if ((a = after(v, "tail:"))) cfg.tail_ms = (uint32_t)scan(a);
    else if ((a = after(v, "gap:"))) cfg.gap_ms = (uint32_t)scan(a);
    else if ((a = after(v, "loop:"))) cfg.loop = txt::same(a, "on");
    else if ((a = after(v, "lat:"))) cfg.lat_ms = txt::same(a, "auto") ? -1 : scan(a);
    else if ((a = after(v, "knob:"))) {
      const int k = scan(a);
      if (*a == ':' && k >= 1 && k <= 8) ++a, cfg.knobs[k - 1] = (float)scan(a);
      else no("knob:K:V (K 1..8)");
    } else if ((a = after(v, "name:"))) {
      if (txt::same(a, "auto")) cfg.name[0] = 0;
      else sampler::safe_name(a, cfg.name, sizeof cfg.name);
    } else if (txt::same(v, "start")) ok = begin(cfg, err, sizeof err);
    else if (txt::same(v, "cancel")) cancel();
    else no("asamp=src:|notes:|vel:|rr:|hold:|tail:|loop:|lat:|name:|start|cancel");
  }
  static const char* const kNames[] = {"idle", "taking", "writing", "done", "failed", "cancelled"};
  static const char* const kSources[] = {"fm", "juno", "voice", "track", "ext"};
  const Plan& c = cfg;
  const auto put = [o](const char* f, auto... x) {
    char p[200];
    sniprintf(p, sizeof p, f, x...);
    o->raw(p);
  };
  put("asamp%s%s: %s %s, src %s:%d", ok ? "" : ": ", err, kNames[state], busy() ? words : "", kSources[c.src],
      c.src == kAFm || c.src == kAJuno ? c.pat : c.src == kAVoice ? c.voice + 1 : c.src == kATrack ? c.track + 1 : c.midi_ch + 1);
  put(", notes %d..%d step %d, %d vel, %d rr, hold %lu ms, tail %lu ms, loop %s", c.lo, c.hi, c.step, c.nvel, c.rr, (unsigned long)c.hold_ms,
      (unsigned long)c.tail_ms, c.loop ? "on" : "off");
  if (c.src == kAExt) put(", midi %s ch %d, in %s", kPortNames[c.port], c.midi_ch + 1, kInNames[c.in]);
  if (sfz[0]) put(", last %s (%d samples, %d loops, gain %d dB)", sfz, written, loops, (int)gain_db);
  if (error[0]) put(", error: %s", error);
  return ok ? 1 : -1;
}
void Auto::json(txt::Out* o) const {
  char b[96];
  sniprintf(b, sizeof b, "{\"state\":%d,\"done\":%d,\"total\":%d,\"written\":%d,\"label\":", state, state == kATaking ? cur : takes, takes, written);
  o->raw(b).json(words).raw(",\"name\":").json(name).raw(",\"sfz\":").json(sfz);
  sniprintf(b, sizeof b, ",\"loops\":%d,\"latMs\":%d,\"error\":", loops, (int)(lat_ms + 0.5f));
  o->raw(b).json(error).ch('}');
}

}  // namespace autosamp
