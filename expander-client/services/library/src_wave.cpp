// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/src_wave.cpp - DSP SAMPLE's and SAMPLER's pictures (src_page.h): upstream's page_wave.cpp, and the card it reads a
// sample's overview from. Upstream reads in a request on its card core, which may wait; a service may not, and asks for a file's
// bytes by a job. So a request is run first for what it wants, which is noted, then again once that is here.
#include "src_wave.h"

#include <string.h>

#include "exb.h"
#include "wavetable/wav_read.h"

#define CORE_MSAMP 1
#define CORE_POLY 1
#define RYTM_SENDFX_LARGE 1                  // (an overview a voice, as on upstream's Pi)
#include "../../upstream/core/ui/page_wave.cpp"

namespace {
pools::Pools* lists;
constexpr int kHeader = 4096, kRuns = 4, kRun = 2048;   // the most page_wave.cpp reads for a column

struct { int line, job; uint32_t key; enum : uint8_t { kNo, kAsked, kGood, kBad } st; core::card::FileRec rec; bool be; uint32_t size; } open_;
struct { int line, job; uint32_t at; int want, n; } run[kRuns];   // n: the bytes there are, -1 none yet, -2 the card failed
int runs;
bool missed;                                 // the request asked for a run that was not there
core::cardq::Req* now_;
int kind_;
alignas(8) uint8_t header[kHeader];
alignas(8) uint8_t data[kRuns][kRun];

const pools::Entry& row(int l) { return lists->e[pools::kSamples][voices::code_of(l + 1)]; }
uint32_t key(int l) {
  const pools::Entry& e = row(l);
  return e.type == pools::kSample && e.st != card::kMissing ? lists->key[pools::kSamples][voices::code_of(l + 1)] : 0;
}
void forget() { runs = 0; }
void pump() {
  if (!now_) return;
  for (int k = 0; k < runs; ++k)
    if (run[k].n == -1) return;              // on its way
  missed = false;
  if (kind_ == core::cardq::kFnReq) now_->fn(now_);
  if (missed) {
    bool some = false;
    for (int k = 0; k < runs; ++k) {
      if (run[k].n != -1 || run[k].job >= 0) continue;
      run[k].job = exb_file_read(row(run[k].line).path, run[k].at, data[k], run[k].want);
      if (run[k].job <= 0) run[k].job = -1;
      else some = true;
    }
    return (void)some;                       // (a job refused now is asked for at the next step)
  }
  now_->state = core::cardq::kDone, now_ = nullptr, forget();
}
}  // namespace

namespace core {
PoolLine PoolLines::operator[](int l) const {
  const uint32_t k = l >= 0 && l < npool ? key(l) : 0;
  return k ? PoolLine{(int)(k >> 16 & 0x7FFF), (uint16_t)k} : PoolLine{-1, 0};
}
bool pool_line_open(int l) {
  const uint32_t k = key(l);
  if (open_.st == open_.kAsked) return false;
  if (open_.st != open_.kNo && open_.line == l && open_.key == k) return true;
  const int j = k ? exb_file_read(row(l).path, 0, header, kHeader) : -1;
  if (j > 0) open_.line = l, open_.key = k, open_.job = j, open_.size = (uint32_t)row(l).size, open_.st = open_.kAsked;
  return false;
}
bool PoolOpen::operator[](int) const { return open_.st == open_.kGood; }
const card::FileRec& PoolRecs::operator[](int) const { return open_.rec; }

int File::read(void* b, int n) {
  if (n > kRun) n = kRun;
  for (int k = 0; k < runs; ++k) {
    if (run[k].line != line || run[k].at != at || run[k].want != n) continue;
    if (run[k].n == -1) break;
    if (run[k].n < 0) return -1;
    memcpy(b, data[k], (size_t)run[k].n);
    const int w = open_.rec.bits / 8;
    for (int i = 0; open_.be && i + w <= run[k].n; i += w)   // AIFF's: the other way round
      for (int p = 0; p < w / 2; ++p) {
        uint8_t* q = (uint8_t*)b + i;
        const uint8_t t = q[p];
        q[p] = q[w - 1 - p], q[w - 1 - p] = t;
      }
    return run[k].n;
  }
  missed = true;
  bool noted = false;
  for (int k = 0; k < runs; ++k) noted |= run[k].line == line && run[k].at == at && run[k].want == n;
  if (!noted && runs < kRuns) run[runs].line = line, run[runs].job = -1, run[runs].at = at, run[runs].want = n, run[runs].n = -1, ++runs;
  memset(b, 0, (size_t)n);
  return n;
}
namespace cardq {
void async(Req* r, int kind, File* f, void*, int, void*, int) {
  r->state = kPosted, now_ = r, kind_ = kind, forget();
  if (kind == kCloseReq && f) f->close();
}
}  // namespace cardq
}  // namespace core

namespace src_wave {
void begin(pools::Pools* p) {                // (a job of an earlier instance's is not this one's)
  lists = p, now_ = nullptr, runs = 0, open_.st = open_.kNo, open_.line = -1, open_.job = -1;
  core::ui::wave_reset();
}
bool done(const struct exb_event& e) {
  if (open_.st == open_.kAsked && e.a == (uint32_t)open_.job) {
    core::wavread::Info f;
    const int n = e.b == EXB_DONE_OK ? (int)e.n : 0;
    const bool ok = n > 0 && core::wavread::parse(header, (uint32_t)n, &f, open_.size ? open_.size : ~0u);
    open_.st = ok ? open_.kGood : open_.kBad, open_.be = ok && f.be;
    if (ok) open_.rec = {f.data_off, f.data_len, f.rate, f.format, f.bits, f.ch};
    return true;
  }
  for (int k = 0; now_ && k < runs; ++k)
    if (run[k].job > 0 && e.a == (uint32_t)run[k].job) return run[k].n = e.b == EXB_DONE_OK ? (int)e.n : -2, run[k].job = -1, true;
  return false;
}
void step(uint32_t ms) {
  pump();
  core::ui::wave_idle(ms);
  pump();
}
bool busy() { return now_ || open_.st == open_.kAsked; }
}  // namespace src_wave
