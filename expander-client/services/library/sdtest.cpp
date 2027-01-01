// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/sdtest.cpp - see sdtest.h.
#include "sdtest.h"

#include "../common/rec_msg.h"
#include "../common/requests.h"
#include "status_page.h"

namespace sdtest {

namespace {
const char* const kFiles[2] = {"shared/sdtest.wav", "shared/sdtest2.bin"};
const char kResult[] = "shared/sdtest.txt";
constexpr uint32_t kRandSize[kSizes] = {4096, 32768, 65536};
constexpr int kMinVoices = 8;
constexpr uint64_t kAgain = 2000, kSilent = 10000000;   // us: the card's queue is full; RECORDER does not answer

void tenths(txt::Out* o, float v, int places) {
  const uint32_t k = places == 2 ? 100 : 10, x = (uint32_t)(v * (float)k);
  o->num(x / k).ch('.');
  if (places == 2 && x % k < 10) o->ch('0');
  o->num(x % k);
}
uint32_t number(const char* text, const char* key) {   // of "key=12.34" hundredths, 0 when it is not there
  const size_t n = strlen(key);
  for (const char* p = text; p; p = txt::find(p, '\n'), p = p ? p + 1 : p) {
    if (!txt::starts(p, key) || p[n] != '=') continue;
    uint32_t v = 0;
    int left = -1;
    for (p += n + 1; ((*p >= '0' && *p <= '9') || *p == '.') && left != 0 && v < 10000000; ++p) {
      if (*p == '.') left = 2;
      else v = v * 10 + (uint32_t)(*p - '0'), left -= left > 0;
    }
    for (left = left < 0 ? 2 : left; left; --left) v *= 10;
    return v;
  }
  return 0;
}
int recorder() {
  int inst, n;
  return exb_part(req::kRecorder, 0, &inst, &n) == 0 && n > 0 ? inst : -1;
}
}  // namespace

Verdict judge(const Measured& m) {
  Verdict v = {};
  constexpr float kVoiceMBps = 0.288f, kReadsPerVoice = 9.0f, kShare = 0.6f, kRecMBps = 1.97f;
  const auto least = [](float a, float b) { return a < b ? a : b; };
  const auto count = [](float n) { return n < 0 ? 0 : n > 999 ? 999 : (int)n; };
  const float mean = m.rand[1].mean_ms > 0 ? m.rand[1].mean_ms : 1000.0f, mixed = m.mixed.mean_ms > 0 ? m.mixed.mean_ms : mean;
  const float left = kShare - (m.write_mbps > 0 ? kRecMBps / m.write_mbps : 1.0f);
  v.voices = count(least(kShare / (kReadsPerVoice * mean / 1000.0f), kShare * m.read_mbps / kVoiceMBps));
  v.voices_rec = count(least(left / (kReadsPerVoice * mixed / 1000.0f), left * m.read_mbps / kVoiceMBps));
  const float worst = m.rand[1].max_ms > m.rand[2].max_ms ? m.rand[1].max_ms : m.rand[2].max_ms;
  const float worst_rec = m.mixed.max_ms > worst ? m.mixed.max_ms : worst;
  const auto covered = [](float ms) { return ms * 1.5f + 30 <= 600; };
  v.level = v.voices_rec >= kMinVoices && covered(worst_rec) ? 2 : v.voices >= kMinVoices && covered(worst) ? 1 : 0;
  txt::Out o(v.text, sizeof v.text);
  if (v.level == 2) o.raw("OK for ").num((uint32_t)v.voices_rec).raw(" stereo streaming voices + recorder (").num((uint32_t)v.voices).raw(" without)");
  else if (v.level) o.raw("OK for ").num((uint32_t)v.voices).raw(" stereo streaming voices without the recorder (").num((uint32_t)v.voices_rec).raw(" with it)");
  else o.raw("too slow for streaming (").num((uint32_t)v.voices).raw(" voices): use RAM mode or a faster card (A1/A2, U3/V30)");
  return v;
}

// ---- the result, upstream's lines
void Test::save() {
  txt::Out o(text_, sizeof text_);
  const Measured& m = meas_;
  o.raw("# the SD card test (services/library/sdtest.h)\n");
  const struct { const char* key; float v; } kLines[] = {
      {"write_mbps", m.write_mbps}, {"read_mbps", m.read_mbps}, {"rand4k_iops", m.rand[0].iops}, {"rand32k_iops", m.rand[1].iops},
      {"rand32k_mean_ms", m.rand[1].mean_ms}, {"rand32k_p99_ms", m.rand[1].p99_ms}, {"rand32k_max_ms", m.rand[1].max_ms},
      {"rand64k_max_ms", m.rand[2].max_ms}, {"mixed32k_mean_ms", m.mixed.mean_ms}, {"mixed32k_p99_ms", m.mixed.p99_ms},
      {"mixed32k_max_ms", m.mixed.max_ms}};
  for (const auto& l : kLines) o.raw(l.key).ch('='), tenths(&o, l.v, 2), o.ch('\n');
  const int j = exb_file_write(kResult, text_, o.n);   // (without it only this start knows the result)
  if (j > 0) load_job_ = j;
}
void Test::load() {
  if (have_ || load_job_ || state_ != kIdle) return;
  const int j = exb_file_read(kResult, 0, text_, sizeof text_ - 1);
  if (j > 0) load_job_ = j;
}

// ---- the run
uint32_t Test::random() { return rnd_ = rnd_ * 1664525u + 1013904223u, rnd_ >> 4; }
void Test::line(char* b, int cap) const {
  const int n = ver_.level == 2 ? ver_.voices_rec : ver_.voices;
  if (state_ == kRunning) sniprintf(b, cap, "SD %d%%", progress());
  else if (!have_) sniprintf(b, cap, "SD -");
  else if (ver_.level == 2) sniprintf(b, cap, "SD OK %d", n > 99 ? 99 : n);
  else if (ver_.level == 1) sniprintf(b, cap, "SD %d NR", n > 99 ? 99 : n);
  else sniprintf(b, cap, "SD SLOW");
}
int Test::progress() const {
  if (state_ == kDone) return 100;
  if (state_ != kRunning) return 0;
  const auto part = [&](int of) { return (int)((uint64_t)of * pos_ / (size_ ? size_ : 1)); };
  switch (phase_) {
    case pClear: case pHead: return 0;
    case pWrite: return part(40);
    case pOpen: return 40;
    case pRead: return 40 + part(25);
    case pRand: return 65 + 15 * (sub_ * kReads + n_) / (kSizes * kReads);
    case pMixed: return 80 + 15 * n_ / kReads;
    default: return 95;
  }
}
void Test::next_phase(Phase p, const char* word) {
  phase_ = p, pos_ = busy_us_ = 0, sub_ = n_ = writes_ = 0, go_ = true, changed_ = true;
  if (word) txt::copy(why_, sizeof why_, word);
}
bool Test::start(uint32_t most_mb, txt::Out* o) {
  const auto no = [&](const char* why) { return o->raw(why), false; };
  if (state_ == kRunning) return no("already running");
  if (!at_) return no("the Expander has no memory for it");
  if (recorder() < 0) return no("the Rytm's Sidecar has not started the recorder, which reads for it");
  const struct exb_board b = status_page::board();
  if (!b.card_mb) return no("there is no card, or it is not read yet");
  if (b.card_free_mb < 128) return o->raw("only ").num(b.card_free_mb).raw(" MB free (128 MB needed)"), false;
  uint32_t mb = (b.card_free_mb - 64) / 4;
  if (mb < 32) mb = 32;
  if (mb > most_mb) mb = most_mb;
  size_ = (uint64_t)mb << 20, rnd_ = (uint32_t)exb_now() | 1;
  uint32_t r = 12345;
  for (uint8_t& x : buf_) r = r * 1664525u + 1013904223u, x = (uint8_t)(r >> 24);
  now_ = {}, state_ = kRunning, waits_ = stop_ = false, retry_at_ = 0, said_ = -1;
  next_phase(pClear, "sequential write");
  txt::Out t(text_, sizeof text_);
  exb_log(t.raw("sdtest: started: ").num(mb).raw(" MB test file (").num(b.card_free_mb).raw(" MB free)").b);
  return true;
}
void Test::end(State s, const char* why) {
  ends_ = s;
  next_phase(pClean, why);
  if (s != kFailed) return;
  txt::Out t(text_, sizeof text_);
  exb_log(t.raw("sdtest: failed: ").raw(why).b);
}
void Test::over() {
  state_ = ends_, changed_ = true;
  if (state_ == kCancelled) return exb_log("sdtest: cancelled");
  if (state_ != kDone) return;
  meas_ = now_, ver_ = judge(meas_), have_ = true;
  save();
  char line[240];
  txt::Out t(line, sizeof line);
  tenths(&t.raw("sdtest: write "), meas_.write_mbps, 1), tenths(&t.raw(" MB/s, read "), meas_.read_mbps, 1);
  t.raw(" MB/s, 32 KB reads ").num((uint32_t)meas_.rand[1].iops).raw(" IOPS p99 ").num((uint32_t)meas_.rand[1].p99_ms);
  exb_log(t.raw(" ms worst ").num((uint32_t)meas_.rand[1].max_ms).raw(" ms, with writes worst ").num((uint32_t)meas_.mixed.max_ms).raw(" ms").b);
  txt::Out v(line, sizeof line);
  exb_log(v.raw("sdtest: ").raw(ver_.text).b);
}
void Test::ran(int job, uint64_t now) {          // a job was asked for
  if (job <= 0) return (void)(retry_at_ = now + kAgain);
  job_ = job, t0_ = now, go_ = false, retry_at_ = 0;
}
void Test::read(uint64_t at, uint32_t bytes, uint64_t now) {
  const int to = recorder();
  int me, n;
  if (to < 0 || exb_part(req::kLibrary, -1, &me, &n) || exb_pool_from(to, me)) return end(kFailed, "the recorder is gone");
  const recmsg::ReadAsk a = {'R', 'D', ++seq_, 0, kSlot, 0, (uint32_t)(at / 4), bytes / 4};
  if (exb_send(to, EXB_EV_MSG, 0, 0, &a, sizeof a, 0)) return (void)(retry_at_ = now + kAgain);
  waits_ = true, go_ = false, t0_ = now, retry_at_ = 0;
}
bool Test::msg(const uint8_t* d, uint32_t n) {
  if (n < sizeof(recmsg::ReadDone) || d[0] != 'R' || d[1] != 'D') return false;
  recmsg::ReadDone r;
  memcpy(&r, d, sizeof r);
  if (waits_ && r.seq == seq_) waits_ = false, took(r.us, r.ok);
  return true;
}
void Test::measured(Lat* to) {
  for (int i = 1; i < n_; ++i)
    for (int j = i; j > 0 && lat_[j - 1] > lat_[j]; --j) {
      const float t = lat_[j];
      lat_[j] = lat_[j - 1], lat_[j - 1] = t;
    }
  float sum = 0;
  for (int i = 0; i < n_; ++i) sum += lat_[i];
  *to = {busy_us_ ? (float)n_ * 1e6f / (float)busy_us_ : 0, lat_[n_ * 99 / 100], lat_[n_ - 1], sum / (float)n_};
}
void Test::took(uint32_t us, bool ok) {          // a read is over
  if (phase_ == pClean) return;
  if (!ok) return end(kFailed, phase_ == pRead ? "a read failed" : "a random read failed");
  busy_us_ += us, go_ = true;
  if (phase_ == pRead) {
    if ((pos_ += kSeqChunk) < size_) return;
    now_.read_mbps = busy_us_ ? (float)size_ / 1048576.0f * 1e6f / (float)busy_us_ : 0;
    return next_phase(pRand, "random reads");
  }
  lat_[n_++] = (float)us / 1000.0f;
  if (n_ < kReads) return;
  if (phase_ == pMixed) return measured(&now_.mixed), end(kDone, "cleaning up");
  measured(&now_.rand[sub_]);
  n_ = 0, busy_us_ = 0;
  if (++sub_ == kSizes) next_phase(pMixed, "reads while writing");
}
bool Test::done(const struct exb_event& e) {
  if (e.b & EXB_DONE_POOL) {
    if (e.a != (uint32_t)kSlot) return false;
    if (state_ != kRunning || phase_ != pOpen) return true;
    if (e.b != EXB_DONE_POOL) return end(kFailed, "cannot read the test file back"), true;
    return next_phase(pRead, "sequential read"), true;
  }
  if (load_job_ > 0 && e.a == (uint32_t)load_job_) {
    load_job_ = 0;
    if (have_ || e.b) return true;
    text_[e.n < sizeof text_ ? e.n : 0] = 0;
    const auto v = [&](const char* k) { return (float)number(text_, k) / 100.0f; };
    Measured& m = meas_;
    m.write_mbps = v("write_mbps"), m.read_mbps = v("read_mbps"), m.rand[0].iops = v("rand4k_iops"), m.rand[1].iops = v("rand32k_iops");
    m.rand[1].mean_ms = v("rand32k_mean_ms"), m.rand[1].p99_ms = v("rand32k_p99_ms"), m.rand[1].max_ms = v("rand32k_max_ms");
    m.rand[2].max_ms = v("rand64k_max_ms"), m.mixed.mean_ms = v("mixed32k_mean_ms"), m.mixed.p99_ms = v("mixed32k_p99_ms"), m.mixed.max_ms = v("mixed32k_max_ms");
    have_ = m.write_mbps > 0 && m.read_mbps > 0 && m.rand[1].mean_ms > 0;
    if (have_) ver_ = judge(m), changed_ = true;
    return true;
  }
  if (job_ <= 0 || e.a != (uint32_t)job_) return false;
  job_ = 0, go_ = true;
  const uint32_t us = (uint32_t)(exb_now() - t0_);
  if (phase_ == pClear || phase_ == pClean) {    // (a file that was not there is as good as gone)
    if (++sub_ < 2) return true;
    if (phase_ == pClean) return over(), true;
    return next_phase(pHead, nullptr), true;
  }
  if (e.b) return end(kFailed, e.b == EXB_DONE_NO_ROOM ? "a write failed (card full?)" : "a write failed"), true;
  if (phase_ == pHead) next_phase(pWrite, nullptr);
  else if (phase_ == pWrite) {
    busy_us_ += us, pos_ += e.n;
    if (pos_ < size_) return true;
    now_.write_mbps = busy_us_ ? (float)size_ / 1048576.0f * 1e6f / (float)busy_us_ : 0;
    next_phase(pOpen, nullptr);
  }
  return true;
}
void Test::step(uint64_t now) {
  if (state_ != kRunning) return;
  if (waits_ && now - t0_ > kSilent) waits_ = false, end(kFailed, "the recorder does not answer");
  if (job_ > 0 || waits_) return;
  if (stop_ && phase_ != pClean) stop_ = false, end(kCancelled, "cancelled");   // (between two operations)
  if (const int p = progress(); p != said_) said_ = p, changed_ = true;
  if (!go_ || now < retry_at_) return;
  switch (phase_) {
    case pClean:
      if (slot_) slot_ = false, exb_pool_set(kSlot, nullptr, 0, 0, 0);
      [[fallthrough]];
    case pClear: return ran(exb_job(EXB_JOB_DELETE, kFiles[sub_], nullptr), now);
    case pHead: {                                // a stereo 16-bit WAV, its frames from a sector on
      static uint8_t h[kHead];
      const auto w32 = [&](int at, uint32_t v) { h[at] = (uint8_t)v, h[at + 1] = (uint8_t)(v >> 8), h[at + 2] = (uint8_t)(v >> 16), h[at + 3] = (uint8_t)(v >> 24); };
      memset(h, 0, sizeof h);
      memcpy(h, "RIFF", 4), w32(4, kHead - 8 + (uint32_t)size_), memcpy(h + 8, "WAVEfmt ", 8), w32(16, 16);
      w32(20, 1 | 2 << 16), w32(24, 48000), w32(28, 192000), w32(32, 4 | 16 << 16);
      memcpy(h + 36, "JUNK", 4), w32(40, kHead - 8 - 44), memcpy(h + kHead - 8, "data", 4), w32(kHead - 4, (uint32_t)size_);
      return ran(exb_file_append(kFiles[0], h, kHead), now);
    }
    case pWrite: return ran(exb_file_append(kFiles[0], buf_, (int)(size_ - pos_ < kRecChunk ? size_ - pos_ : kRecChunk)), now);
    case pOpen:
      if (exb_pool_set(kSlot, kFiles[0], at_, kBlock, EXB_POOL_HEAD)) return end(kFailed, "cannot read the test file back");
      return slot_ = true, go_ = false, void();
    case pRead: return read(pos_, kSeqChunk, now);
    case pRand: case pMixed: {
      if (phase_ == pMixed && n_ % 4 == 0 && writes_ <= n_ / 4) {   // the recorder's write
        ran(exb_file_append(kFiles[1], buf_, kRecChunk), now);
        if (job_ > 0) ++writes_;
        return;
      }
      const uint32_t bytes = phase_ == pMixed ? kRandSize[1] : kRandSize[sub_];
      return read((uint64_t)(random() % (uint32_t)((size_ - bytes) / 4096)) * 4096, bytes, now);
    }
  }
}
uint32_t Test::due(uint64_t now) const {
  if (state_ != kRunning) return ~0u;
  if (waits_) return now - t0_ > kSilent ? 0 : (uint32_t)(kSilent - (now - t0_)) + 1;
  if (job_ > 0 || (!go_ && !stop_)) return ~0u;
  return now < retry_at_ ? (uint32_t)(retry_at_ - now) : 0;
}

// ---- what it says
void Test::json(txt::Out* o) const {
  static const char* const kState[] = {"idle", "running", "done", "failed", "cancelled"};
  const Measured& m = meas_;
  o->raw(",\"sdtest\":{\"state\":\"").raw(kState[state_]).raw("\",\"progress\":").num((uint32_t)progress()).raw(",\"phase\":").json(why_);
  o->raw(",\"have\":").num(have_).raw(",\"level\":").num((uint32_t)ver_.level).raw(",\"voices\":").num((uint32_t)ver_.voices);
  tenths(&o->raw(",\"voicesRec\":").num((uint32_t)ver_.voices_rec).raw(",\"writeMBps\":"), m.write_mbps, 2);
  tenths(&o->raw(",\"readMBps\":"), m.read_mbps, 2);
  o->raw(",\"rand32Iops\":").num((uint32_t)m.rand[1].iops).raw(",\"rand32P99Ms\":").num((uint32_t)m.rand[1].p99_ms);
  o->raw(",\"rand32MaxMs\":").num((uint32_t)m.rand[1].max_ms).raw(",\"mixedMaxMs\":").num((uint32_t)m.mixed.max_ms);
  o->raw(",\"verdict\":").json(ver_.text).ch('}');
}
int Test::command(const char* line, bool busy, txt::Out* o) {
  if (!txt::starts(line, "sdtest") || (line[6] && line[6] != '=')) return 0;
  const char* a = line[6] ? line + 7 : "";
  o->raw("sdtest: ");
  if (txt::starts(a, "start")) {
    const bool sure = a[5] == '!';
    uint32_t mb = 256;
    a += sure ? 6 : 5;
    if (*a == ':') {
      for (mb = 0, ++a; *a >= '0' && *a <= '9' && mb < 1000; ++a) mb = mb * 10 + (uint32_t)(*a - '0');
      if (*a || !mb || mb > 256) return o->raw("a file of 1 to 256 MB"), -1;
    }
    if (*a) return o->raw("start, start! or cancel"), -1;
    if (busy && !sure) return o->raw("the pattern plays (or a take records): sdtest=start! runs it anyway (audio may drop)"), -1;
    return start(mb, o) ? o->raw("running (sdtest=cancel stops it)"), 1 : -1;
  }
  if (txt::same(a, "cancel")) {
    if (state_ != kRunning || phase_ == pClean) return o->raw(state_ == kRunning ? why_ : "not running"), 1;
    return stop_ = true, o->raw("cancelled"), 1;
  }
  if (*a) return o->raw("start, start! or cancel"), -1;
  if (state_ == kRunning) return o->raw(why_).raw(", ").num((uint32_t)progress()).raw(" %"), 1;
  if (!have_) {
    o->raw("not run yet (sdtest=start)");
    return why_[0] ? o->raw("; last: ").raw(why_) : *o, 1;
  }
  tenths(&o->raw("write "), meas_.write_mbps, 1), tenths(&o->raw(" MB/s, read "), meas_.read_mbps, 1);
  return o->raw(" MB/s: ").raw(ver_.text), 1;
}

}  // namespace sdtest
