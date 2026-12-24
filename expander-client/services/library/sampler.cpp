// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/sampler.cpp - see sampler.h.
#include "sampler.h"

#include <math.h>

#include "../common/requests.h"

extern "C" int sniprintf(char* out, size_t cap, const char* f, ...);

namespace sampler {
using namespace core::samp;
namespace {
constexpr char kFolder[] = "library/sampler", kRaw[] = "library/sampler/take.wav", kNew[] = "library/sampler/new.wav";
constexpr uint32_t kHead = Sampler::kRawHead;   // of a stream's file
constexpr uint32_t kBite = 1024;          // frames a step works on
constexpr int kRegions = 12;              // of a slice map, a step
constexpr uint64_t kAgain = 500000;       // no word from RECORDER: told again
constexpr uint64_t kGone = 2000000;       // it is not there any more
constexpr uint32_t kSoon = 10000, kLook = 250000;

int number_of(const char* name) {         // NNN of "SMP_NNN*.wav", as its next_name(); 0 not one
  if (!txt::starts(name, "SMP_") || !txt::ends_nocase(name, ".wav")) return 0;
  int v = 0;
  for (const char* s = name + 4; *s >= '0' && *s <= '9' && v < 100000000; ++s) v = v * 10 + (*s - '0');
  return v;
}
// upstream's num(): digits as far as they go, a sign before them
bool num(const char* s, int* v) {
  int sign = 1, x = 0;
  if (*s == '-') sign = -1, ++s;
  if (*s < '0' || *s > '9') return false;
  for (; *s >= '0' && *s <= '9' && x < 100000000; ++s) x = x * 10 + (*s - '0');
  return *v = sign * x, true;
}
int within(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
const char* after(const char* s, const char* with) { return txt::starts(s, with) ? s + strlen(with) : nullptr; }
uint32_t tempo_now() {                    // tenths, 0 none
  struct exb_clock c;
  exb_clock(&c);
  return c.tempo;
}
}  // namespace

// upstream's core/samp/out.cpp
void safe_name(const char* in, char* out, int cap) {
  int k = 0;
  for (; *in && k < cap - 1; ++in) {
    const char c = *in;
    const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    out[k++] = ok ? c : '_';
  }
  if (!k && cap > 1) out[k++] = 'X';
  out[k] = 0;
}

void Sampler::init(pools::Pools* p, const recorder::Recorder* r) {
  void (*const c)(void*, const char*, bool) = came;
  void* const x = ctx;
  memset(static_cast<void*>(this), 0, sizeof *this);
  came = c, ctx = x, pools = p, rec = r;
  cfg = run = Config();
  changed = true;
}

// ---- the take

void Sampler::fail(const char* why) {
  char line[128];
  txt::copy(error, sizeof error, why);
  sniprintf(line, sizeof line, "samp: %s: %s", take[0] ? take : "-", why);
  exb_log(line);
  set(kFailed);
  leave();
}
void Sampler::close() {
  if (!stream || closing || !open) return;   // (closed before it is open it would lose what it holds: done())
  closing = true, exb_stream_close(stream);
}
void Sampler::leave() {
  phase = kRest, tidy = true;
  want = recmsg::kSampleDrop, to_tell = true;
  close();
}
bool Sampler::free(char* err, int cap) const {
  if (raw && raw_state() != kRawNone) return sniprintf(err, (size_t)cap, "busy: the auto-sampler records"), false;
  if (live() || state == kCaptured || state == kWriting) {
    sniprintf(err, (size_t)cap, "busy: a take is %s", state == kArmed ? "armed" : state == kRecording ? "recording" : "being written");
    return false;
  }
  if (recorder() < 0) return sniprintf(err, (size_t)cap, "off: the Rytm's Sidecar has not started the recorder"), false;
  return true;
}
void Sampler::begin(const Config& c) {
  raw = false;
  run = c;
  run.max_s = (uint32_t)within((int)run.max_s, 1, 120);
  // A voice whose OUT is PRE or POST is a pair, so its take too
  const bool pair = rec->on_pair(run.sub & 7);
  ch = run.src == kSrcIn || run.src == kSrcMain || (run.src == kSrcVoice && (pair || run.fx)) ? 2 : 1;
  ++seq, heard_it = ending = false;
  frames = before = lost = cut_len = 0, level = peak = 0;
  take[0] = wav[0] = error[0] = row[0] = 0;
  t.slices = 0, t.gain_db = 0;
  want = recmsg::kSampleArm, to_tell = true;   // (once its stream is open: step())
  set(kArmed);
}
bool Sampler::arm(const Config& c, char* err, int cap) {
  if (!free(err, cap)) return false;
  begin(c);
  char b[12], line[160];
  source(b, sizeof b);
  sniprintf(line, sizeof line, "samp: armed: %s, start %s, pre-roll %lu ms, %s%d%s", b,
            run.start == kManual ? "now" : run.start == kThreshold ? "threshold" : run.start == kOnPlay ? "PLAY" : "next bar",
            (unsigned long)run.pre_ms, run.bars ? "" : "free, at most ", run.bars ? run.bars : (int)run.max_s, run.bars ? " bars" : " s");
  exb_log(line);
  return true;
}
const char* Sampler::raw_file() { return kRaw; }
bool Sampler::record(uint8_t left, uint8_t right, uint32_t most_s, char* err, int cap) {
  Config c;
  c.src = kSrcIn, c.start = kManual, c.pre_ms = 0, c.bars = 0, c.trim = c.normalise = false, c.slices = kNoSlices;
  if (!free(err, cap)) return false;
  begin(c);
  raw = true, run.max_s = most_s, raw_port[0] = left, raw_port[1] = right, ch = right == recmsg::kNoPort ? 1 : 2;
  heard_level = 0, heard_n = 0;
  return true;
}
Sampler::Raw Sampler::raw_state() const {
  if (!raw || state == kIdle) return kRawNone;
  return state == kFailed ? kRawFailed : state == kArmed ? kRawArmed : phase == kHeld ? kRawReady : kRawRuns;
}
void Sampler::raw_over() {
  if (!raw) return;
  if (state != kIdle && state != kFailed) set(kIdle), leave();
  raw = false, set(kIdle);
}
void Sampler::stop() {
  if (state == kArmed && run.start == kManual) return void(ending = true);   // (it has begun, only RECORDER has not said so)
  if (state == kArmed) return set(kIdle), leave();
  if (state == kRecording) want = recmsg::kSampleEnd, to_tell = true;
}
void Sampler::cancel() {
  if (live() || state == kCaptured) set(kIdle), leave();   // (writing: it finishes)
}

void Sampler::send(uint64_t now) {
  const int to = recorder();
  if (to < 0) return void(to_tell = want != recmsg::kSampleDrop && to_tell);   // (step() sees to the rest)
  recmsg::Arm m = {'R', 'T', seq, want, 0, recmsg::kNoPort, 0, run.start, (uint16_t)stream, run.bars, 0, 0, 0, 0};
  if (want == recmsg::kSampleArm) {
    const auto port = [this](int side) { return (uint8_t)(recmsg::kSidePort + side); };
    if (raw) m.left = raw_port[0], m.right = raw_port[1];
    else if (run.src == kSrcIn) m.left = 10, m.right = 11;
    else if (run.src == kSrcMain) m.left = 0, m.right = 1;
    else if (run.src == kSrcTrack) m.left = (uint8_t)(2 + (run.sub & 7));
    else {
      m.left = port(run.sub & 7), m.flags = recmsg::kFromVoice | (run.fx ? recmsg::kWithFx : 0);
      if (ch == 2) m.right = rec->on_pair(run.sub & 7) ? port(rec::kSideR + (run.sub & 7)) : m.left;
    }
    m.before = run.pre_ms > 1000 ? kRate : run.pre_ms * kRate / 1000, m.most = run.max_s * kRate;
    m.threshold = db_to_lin(run.thr_db), m.tempo = (uint32_t)(run.bpm * 10.0f + 0.5f);
  }
  if (exb_send(to, EXB_EV_MSG, 0, 0, &m, want == recmsg::kSampleArm ? (int)sizeof m : 4, 0)) return;
  to_tell = false, heard_at = now;
}
void Sampler::heard(const recmsg::Sampled& s, uint64_t now) {
  if (s.seq != seq || !live() || s.phase == recmsg::kIdle) return;
  heard_at = now, heard_it = changed = true;
  frames = s.frames, before = s.before, lost = s.lost, peak = s.peak, begun = s.start;
  heard_level = s.level, ++heard_n;
  if (s.level > level) level = s.level;
  if (state == kArmed && s.phase != recmsg::kWaits) set(kRecording);
  if (ending && s.phase == recmsg::kTakes) ending = false, want = recmsg::kSampleEnd, to_tell = true;
  if (s.phase != recmsg::kEnded) return;
  tempo = tempo_now();
  set(kCaptured);
  close();
}
bool Sampler::msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (n < sizeof(recmsg::Sampled) || d[0] != 'R' || d[1] != 'U' || who != recorder()) return false;
  recmsg::Sampled s;
  memcpy(&s, d, sizeof s);
  return heard(s, exb_now()), true;
}
void Sampler::took() {
  if (raw) return set(kWriting), void(phase = kHeld);
  takedsp::Work w = {ch, frames, before, run.trim && !run.bars, run.normalise, run.start == kThreshold ? run.thr_db - 12.0f : -50.0f,
                     run.slices, run.grid_n, run.sens};
  if (run.bars) {                         // exactly the bars, at the tempo it ended with
    const float bpm = tempo >= 300 && tempo <= 3000 ? (float)tempo / 10.0f : run.bpm;
    const uint32_t exact = before + (uint32_t)(run.bars * 4 * 60.0f / bpm * kRate + 0.5f);
    if (exact < w.frames) w.frames = exact;
  }
  if (cut_len) {
    const uint64_t from = cut_from > begun ? cut_from - begun : 0;
    if (from < w.frames) w.from = (uint32_t)from;
    if (cut_len < w.frames - w.from) w.frames = w.from + cut_len;
  }
  struct exb_project p;
  safe_name(exb_project(&p) == 0 && p.name[0] ? p.name : "Sidecar", project, sizeof project);
  t.begin(w);
  have = used = filled = 0, headed = appending = cleared = back = false, job = 0;
  phase = kWork;
  set(kWriting);
}

bool Sampler::done(const struct exb_event& e) {
  if (tidy_job > 0 && e.a == (uint32_t)tidy_job) return tidy_job = 0, true;
  if (job > 0 && e.a == (uint32_t)job) return job = 0, back = true, code = (int)e.b, got = e.n, true;
  if (!stream || e.a != (uint32_t)stream) return false;
  const int why = (int)(e.b & 0xFF);
  const bool of_now = mine();
  if (e.b == EXB_DONE_OPEN) {
    open = true;
    if (!of_now || !live()) close();
    return true;
  }
  stream = 0, open = closing = false;
  if (!of_now) return true;
  if (live() || (state == kCaptured && why)) fail(recorder::card_words(why));
  else if (state == kCaptured) took();
  return true;
}

// ---- the work

bool Sampler::ran(int job_now, uint64_t now) {
  if (job_now > 0) return job = job_now, true;
  return retry_at = now + kSoon, false;   // (too many jobs)
}
void Sampler::path_of(char* o, int cap, const char* folder, const char* end) const { sniprintf(o, (size_t)cap, "/shared/%s/%s/%s%s", folder, project, take, end); }

// A piece read, worked in bites, what came of it appended; and so on
void Sampler::work(uint64_t now) {
  const uint32_t frame = 4u * ch;
  if (back) {
    back = false;
    if (appending) {
      if (code) return fail("write failed (card full?)");
      appending = false, filled = 0;
    } else {
      if (code || got != have) return fail("the take cannot be read");
      used = 0;
    }
  }
  if (t.pass == takedsp::kSilent) return fail("no sound");
  if (t.pass == takedsp::kWrite && !take[0]) return void((phase = kName, list_from = 0, best = 0));
  if (used < have) {
    const uint32_t left = (have - used) / frame, n = left < kBite ? left : kBite;
    const takedsp::Pass was = t.pass;
    t.feed(reinterpret_cast<const float*>(in + used), n, out + filled);
    if (was == takedsp::kWrite) filled += n * 3 * ch;
    used += n * frame;
    if (t.pass != was) used = have;       // (a pass wants the file from another place)
    if (t.pass == takedsp::kOver && filled & 1) out[filled++] = 0;   // RIFF's pad byte (the header's bytes are even)
    if (used < have) return;
    if (was != takedsp::kWrite) return;
  }
  if (filled) return void(appending = ran(exb_file_append(kNew, out, (int)filled), now));
  if (t.pass == takedsp::kOver) return void(phase = kPlace);
  if (t.pass == takedsp::kWrite && !headed) headed = true, filled = (uint32_t)wav_header(out, ch, 24, kRate, t.len);
  const uint32_t want_n = (t.end - t.at) * frame;
  have = want_n < kRead ? want_n : kRead, used = have;
  if (!ran(exb_file_read(kRaw, kHead + (uint64_t)t.at * frame, in, (int)have), now)) have = used = 0;
}
// The name asked for, or one more than the highest SMP_NNN of the folder
void Sampler::name_it(uint64_t now) {
  if (run.name[0]) {
    safe_name(run.name, take, sizeof take);
  } else {
    auto* const list = reinterpret_cast<struct exb_file*>(in);
    constexpr int kMost = 128;
    static_assert(sizeof(struct exb_file) * kMost <= kRead, "a page of the folder");
    if (back) {
      back = false;
      if (code && code != EXB_DONE_ABSENT) return fail("cannot read the folder of the samples");
      const int n = code ? 0 : (int)got;
      for (int i = 0; i < n; ++i)
        if (!list[i].dir && number_of(list[i].name) > best) best = number_of(list[i].name);
      if (n == kMost) list_from = list[n - 1].at + 1;
      else sniprintf(take, sizeof take, "SMP_%03d", best + 1);
    }
    if (!take[0]) {
      char folder[64];
      sniprintf(folder, sizeof folder, "/shared/Samples/%s", project);
      return void(ran(exb_file_list(folder, list_from, list, kMost), now));
    }
  }
  sniprintf(wav, sizeof wav, "/Samples/%s/%s.wav", project, take);
  have = used = 0;
  phase = kWork, changed = true;
}
// Into the shared folder. A sample of that name goes, as 0.5.3 writes over it, unless a computer put it there
void Sampler::place(uint64_t now) {
  char to[128];
  path_of(to, sizeof to, "Samples", ".wav");
  if (phase == kClear) {
    if (!back) return void(ran(exb_job(EXB_JOB_DELETE, to, nullptr), now));
    back = false;
    if (code == EXB_DONE_DENIED) return fail("a computer put a file of that name there");
    if (code && code != EXB_DONE_ABSENT) return fail("cannot create the WAV");
    phase = kPlace, cleared = true;
  }
  if (!back) return void(ran(exb_job(EXB_JOB_MOVE, kNew, to), now));
  back = false;
  if (code == EXB_DONE_EXISTS && !cleared) return void(phase = kClear);
  if (code) return fail("cannot create the WAV");
  came(ctx, to, true);
  txt_n = region = 0, sliced = false;
  phase = t.slices > 0 ? kMap : kInstrument;
}
bool Sampler::regions(const char* sample) {
  const auto put = [this](const char* f, auto... a) {
    if (txt_n < (int)kText - 1) txt_n += sniprintf(text + txt_n, kText - (size_t)txt_n, f, a...);
    if (txt_n > (int)kText - 1) txt_n = (int)kText - 1;
  };
  if (!region) {
    put("// Sidecar sample %s: %d slices (%s), 48 kHz; key 36 (C1) is the first\n", take, t.slices, run.slices == kGrid ? "grid" : "transients");
    put("<global> loop_mode=one_shot ampeg_attack=0.001 ampeg_release=0.02\n");
  }
  for (int k = 0; k < kRegions && region < t.slices; ++k, ++region) {
    const uint32_t a = t.slice[region], b = region + 1 < t.slices ? t.slice[region + 1] : t.len;
    put("<region> sample=%s key=%d pitch_keycenter=%d offset=%lu end=%lu\n", sample, 36 + region, 36 + region, (unsigned long)a, (unsigned long)(b - 1));
  }
  return region == t.slices;
}
// The three texts, one after the other
void Sampler::texts(uint64_t now) {
  char to[128], beside[40];
  path_of(to, sizeof to, phase == kMap ? "Samples" : "MULTISAMPLE", phase == kSliceMap ? "-slices.sfz" : ".sfz");
  if (back) {
    back = false;
    if (code) {                           // (the sample is there all the same)
      char line[160];
      sniprintf(line, sizeof line, "samp: cannot write %s", to + 7);
      exb_log(line);
    } else {
      came(ctx, to, true);
      sliced = phase == kSliceMap;
    }
    txt_n = region = 0;
    phase = phase == kMap ? kInstrument : phase == kInstrument && t.slices > 1 ? kSliceMap : kAdd;
    return;
  }
  if (phase == kInstrument) {
    if (!txt_n)
      txt_n = sniprintf(text, sizeof text,
                        "// Sidecar sample %s (%s): one zone over every key, the sample's pitch at C4\n"
                        "<region> sample=%s lokey=0 hikey=127 pitch_keycenter=60 loop_mode=no_loop ampeg_release=0.05\n", take, wav, wav);
  } else if (region < t.slices) {
    sniprintf(beside, sizeof beside, "%s.wav", take);
    if (!regions(phase == kMap ? beside : wav)) return;
  }
  ran(exb_file_write(to, text, txt_n), now);
}
// Into the pools, the bank last shown; the instrument's row comes once its file is read
void Sampler::add(uint64_t now, bool playing) {
  if (!pools->ready()) return void(retry_at = now + kSoon);   // (another project's lists are being read)
  char to[128], line[200];
  int at = -1;
  path_of(to, sizeof to, "Samples", ".wav");
  const int r = pools->add_take(pools::kSamples, to, &at, playing);
  row[0] = 0;
  if ((r == pools::kOk || r == pools::kExisting) && at >= 0) pools::row_text(at, row);
  sniprintf(line, sizeof line, "samp: TAKE -> %s (%s)", row[0] ? row : "-", pools::result_text(r));
  exb_log(line);
  if (sliced) {
    int none = -1;
    path_of(to, sizeof to, "MULTISAMPLE", "-slices.sfz");
    pools->add_take(pools::kInstr, to, &none, playing);
  }
  const int tenths = (int)(fabsf(t.gain_db) * 10);
  int n = sniprintf(line, sizeof line, "samp: %s: %lu.%02lu s %s, %d slices, gain %s%d.%d dB", wav, (unsigned long)(t.len / kRate),
                    (unsigned long)(t.len % kRate * 100 / kRate), ch == 2 ? "stereo" : "mono", t.slices, t.gain_db < 0 ? "-" : "",
                    tenths / 10, tenths % 10);
  if (lost) sniprintf(line + n, sizeof line - (size_t)n, ", %lu ms lost: the card was too slow", (unsigned long)(lost / 48));
  exb_log(line);
  phase = kRest, tidy = true;
  set(kDone);
}

// ---- the step

void Sampler::step(uint64_t now, bool playing) {
  if (tidies() && !job) {
    tidy_job = exb_job(EXB_JOB_DELETE, kFolder, nullptr);
    if (tidy_job > 0) tidy = false;
    else tidy_job = 0;
  }
  if (state == kArmed && !stream && !tidy && !tidy_job) {
    stream = exb_stream_open(kRaw, 1, ch, 32), stream_of = seq;
    open = closing = false, heard_at = now;
    if (stream <= 0) return stream = 0, fail("cannot create a file");
  }
  if (live() && mine() && !to_tell && now - heard_at > kAgain && !heard_it) to_tell = true, want = recmsg::kSampleArm;
  if (live() && mine() && now - heard_at > kGone) return fail(recorder() >= 0 ? "no audio from the Rytm" : "the recorder is not there any more");
  if (to_tell && (want != recmsg::kSampleArm || mine())) send(now);
  if (!working() || phase == kHeld || job || now < retry_at) return;
  if (phase == kWork) work(now);
  else if (phase == kName) name_it(now);
  else if (phase == kClear || phase == kPlace) place(now);
  else if (phase == kAdd) add(now, playing);
  else texts(now);
}
uint32_t Sampler::due(uint64_t now) const {
  if (working() && phase != kHeld && !job) return now < retry_at ? (uint32_t)(retry_at - now) : 0;
  if (to_tell && (want != recmsg::kSampleArm || mine())) return 2000;
  if (tidies() || (state == kArmed && !stream)) return kSoon;
  return live() ? kLook : ~0u;
}

// ---- the console and the page

void Sampler::source(char* b, int cap) const {
  static const char* const kTracks[8] = {"BD", "SD", "RS/CP", "BT", "LT", "MT/HT", "CH/OH", "CY/CB"};
  const Config& c = shown() == kIdle ? cfg : run;
  if (c.src == kSrcVoice) sniprintf(b, (size_t)cap, "VOICE %d", c.sub + 1);
  else txt::copy(b, (size_t)cap, c.src == kSrcIn ? "IN L/R" : c.src == kSrcMain ? "MAIN" : kTracks[c.sub & 7]);
}
int Sampler::command(const char* line, char* o, int cap) {
  if (!txt::starts(line, "samp") || (line[4] && line[4] != '=')) return 0;
  char err[80] = "";
  bool ok = true;
  const auto no = [&](const char* why) { ok = false, txt::copy(err, sizeof err, why); };
  if (line[4]) {
    const char *v = line + 5, *a;
    int n = 0;
    if ((a = after(v, "src:"))) {
      const char* s;
      if (txt::same(a, "in")) cfg.src = kSrcIn;
      else if (txt::same(a, "main")) cfg.src = kSrcMain;
      else if ((s = after(a, "track:")) && num(s, &n) && n >= 1 && n <= 8) cfg.src = kSrcTrack, cfg.sub = (uint8_t)(n - 1);
      else if ((s = after(a, "voice:")) && num(s, &n) && n >= 1 && n <= 8) cfg.src = kSrcVoice, cfg.sub = (uint8_t)(n - 1);
      else no("src:in|main|track:1..8|voice:1..8");
    } else if ((a = after(v, "start:"))) {
      if (txt::same(a, "now")) cfg.start = kManual;
      else if (txt::starts(a, "thr")) {
        cfg.start = kThreshold;
        if (a[3] == ':' && num(a + 4, &n)) cfg.thr_db = (float)(n > 0 ? -n : n);
      } else if (txt::same(a, "play")) cfg.start = kOnPlay;
      else if (txt::same(a, "bar")) cfg.start = kOnBar;
      else no("start:now|thr[:DB]|play|bar");
    } else if ((a = after(v, "pre:")) && num(a, &n)) cfg.pre_ms = (uint32_t)within(n, 0, 1000);
    else if ((a = after(v, "len:")) && num(a, &n)) cfg.bars = (uint8_t)within(n, 0, 64);
    else if ((a = after(v, "max:")) && num(a, &n)) cfg.max_s = (uint32_t)within(n, 1, 120);
    else if ((a = after(v, "bpm:")) && num(a, &n)) cfg.bpm = (float)within(n, 30, 300);
    else if ((a = after(v, "slices:"))) {
      if (txt::same(a, "off")) cfg.slices = kNoSlices;
      else if (txt::starts(a, "trans")) {
        cfg.slices = kTransients;
        if (a[5] == ':' && num(a + 6, &n)) cfg.sens = n < 15 ? 1.5f : n > 80 ? 8.0f : (float)n / 10.0f;   // tenths
      } else if (txt::starts(a, "grid:") && num(a + 5, &n) && n >= 1) cfg.slices = kGrid, cfg.grid_n = (uint8_t)within(n, 1, takedsp::kMaxSlices);
      else no("slices:off|trans[:SENSx10]|grid:N");
    } else if ((a = after(v, "norm:"))) cfg.normalise = txt::same(a, "on");
    else if ((a = after(v, "trim:"))) cfg.trim = txt::same(a, "on");
    else if ((a = after(v, "name:"))) {
      if (txt::same(a, "auto")) cfg.name[0] = 0;
      else safe_name(a, cfg.name, sizeof cfg.name);
    } else if (txt::same(v, "arm")) ok = arm(cfg, err, sizeof err);
    else if (txt::same(v, "stop")) raw ? (void)0 : stop();
    else if (txt::same(v, "cancel")) raw ? (void)0 : cancel();
    else no("samp=src:|start:|len:|slices:|arm|stop|cancel ...");
    changed = true;
  }
  static const char* const kNames[] = {"idle", "armed", "recording", "captured", "writing", "done", "failed"};
  const Config& c = shown() == kIdle ? cfg : run;
  char b[12], thr[16] = "";
  source(b, sizeof b);
  if (c.start == kThreshold) sniprintf(thr, sizeof thr, " %d dB", (int)c.thr_db);
  txt::Out w(o, cap);
  const auto put = [&w](const char* f, auto... x) {
    char p[160];
    sniprintf(p, sizeof p, f, x...);
    w.raw(p);
  };
  put("samp%s%s: %s, src %s, start %s%s", ok ? "" : ": ", ok ? "" : err, kNames[shown()], b,
      c.start == kManual ? "now" : c.start == kThreshold ? "thr" : c.start == kOnPlay ? "PLAY" : "bar", thr);
  put(", pre %lu ms, %s%d%s, slices %s, clock %lu bpm, %lu.%lu s", (unsigned long)c.pre_ms, c.bars ? "" : "free <= ", c.bars ? c.bars : (int)c.max_s,
      c.bars ? " bars" : " s", c.slices == kNoSlices ? "off" : c.slices == kGrid ? "grid" : "trans", (unsigned long)((tempo_now() + 5) / 10),
      (unsigned long)(frames / kRate), (unsigned long)(frames % kRate * 10 / kRate));
  if (wav[0]) put(", last %s (%d slices, gain %d dB)", wav, t.slices, (int)t.gain_db);
  if (error[0]) put(", error: %s", error);
  return ok ? 1 : -1;
}
void Sampler::status(core::samp::Status* s) const {
  *s = core::samp::Status();
  s->state = shown(), s->cfg = run, s->bpm = (float)tempo_now() / 10.0f;
  if (raw) return;
  s->frames = frames, s->peak = peak, s->level = level, s->slices = t.slices, s->gain_db = t.gain_db;
  txt::copy(s->take, sizeof s->take, take), txt::copy(s->wav, sizeof s->wav, wav);
  txt::copy(s->row, sizeof s->row, row), txt::copy(s->error, sizeof s->error, error);
}
void Sampler::json(txt::Out* o) {
  const Config& c = shown() == kIdle ? cfg : run;
  char b[320];
  sniprintf(b, sizeof b, "{\"state\":%d,\"src\":%d,\"sub\":%d,\"start\":%d,\"thr\":%d,\"preMs\":%lu,\"bars\":%d,\"maxS\":%lu,\"slices\":%d,\"grid\":%d,"
            "\"ms\":%lu,\"level\":%d,\"peak\":%d,\"bpm\":%lu,\"nSlices\":%d,\"gainDb\":%d", shown(), c.src, c.sub, c.start, (int)c.thr_db,
            (unsigned long)c.pre_ms, c.bars, (unsigned long)c.max_s, c.slices, c.grid_n, (unsigned long)(frames / 48), (int)(level * 1000),
            (int)(peak * 1000), (unsigned long)((tempo_now() + 5) / 10), t.slices, (int)t.gain_db);
  o->raw(b).raw(",\"wav\":").json(wav).raw(",\"row\":").json(row).raw(",\"error\":").json(error).ch('}');
  level *= 0.5f;                          // (a meter: it falls between two reads)
}

}  // namespace sampler
