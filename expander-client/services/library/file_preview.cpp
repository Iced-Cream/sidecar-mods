// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/file_preview.cpp - see file_preview.h.
#include "file_preview.h"

#include <math.h>
#include <string.h>

#include "../../upstream/core/wavetable/wav_read.h"
#include "../common/rec_msg.h"
#include "../common/requests.h"
#include "index.h"
#include "samp/preview.h"
#include "text.h"

namespace {
using namespace core::preview;
constexpr int kBox = 1, kKey = 0x33;
constexpr uint8_t kVersion = 1;
constexpr uint32_t kQuiet = 20000, kAgain = 2000, kHead = 4096;   // us: a sound that was stopped is over, and nobody reads it any more

uint32_t at;                                     // of the memory, in the block; 0 none
struct { bool on, play; char path[card::kPath]; } next;   // asked for, and not begun
enum : uint8_t { kRest, kRead, kLook, kHeadJob } phase;   // kLook: what the file is, by the pool; kHeadJob: and its bits
int job;
Status st;
bool plays;                                      // RECORDER was told to
uint64_t ends, quiet;                            // it ends by itself then; nothing sounds from then on
uint64_t retry;
bool owes_stop;                                  // RECORDER had no room for it
int level;
bool known, dirty, locked;                       // the record was read; to be written; a newer Sidecar's
uint8_t head[kHead + 1];

int part(int req, int which, int* inst) {
  int n;
  return exb_part(req, which, inst, &n) == 0 && (which < 0 || n > 0) ? 0 : -1;
}
bool tell(uint8_t what) {
  int to, me;
  if (part(req::kRecorder, 0, &to) || part(req::kLibrary, -1, &me)) return false;
  recmsg::Preview m = {'R', 'B', what, 0, file_preview::kSlot, 0, 0, powf(10.0f, (float)level / 20.0f)};
  if (what == recmsg::kPreviewPlay) {
    if (exb_pool_from(to, me) != 0) return false;
    m.frames = kMaxSeconds * st.rate;
  }
  return exb_send(to, EXB_EV_MSG, 0, 0, &m, sizeof m, 0) == 0;
}
void quieten() {
  if (!plays) return;
  const uint64_t now = exb_now();
  plays = false;
  if (now >= ends) return;
  owes_stop = !tell(recmsg::kPreviewStop);
  quiet = now + kQuiet;
}
void drop() {                                    // what is being read is not wanted
  if (phase == kRead || phase == kLook) exb_pool_set(file_preview::kSlot, nullptr, 0, 0, 0);
  if (!job) phase = kRest;                       // (a job's memory is its own until it ends)
}
int ask(const char* path, bool play) {
  if (!at || path[0] != '/') return -1;
  if (strlen(path) >= sizeof next.path) return -1;
  int to;
  if (play && part(req::kRecorder, 0, &to)) return -1;
  quieten(), drop();
  next.on = true, next.play = play;
  txt::copy(next.path, sizeof next.path, path);
  st = Status{}, st.st = kOpening, st.play = play;
  return 0;
}
void read_level() {
  uint8_t r[2];
  const int n = exb_rec_get(kBox, kKey, r, sizeof r);
  if (n == -2) return;
  known = true;
  if (n > 0 && r[0] > kVersion) locked = true;
  else if (n == (int)sizeof r && r[1] >= -kLevelMaxDb && r[1] <= -kLevelMinDb && !dirty) level = -(int)r[1];
}
uint16_t bits_of(int n) {                        // from the file's first bytes: the pool does not say
  core::wavread::Info a;
  head[n < 0 ? 0 : n] = 0;
  if (n > 0 && core::wavread::parse(head, (uint32_t)n, &a, 0xFFFFFFFFu)) return a.bits;
  for (int k = 12; k + 24 <= n;) {               // (its data further on: the chunks before)
    const uint32_t size = core::wavread::le32(head + k + 4);
    if (!memcmp(head + k, "fmt ", 4)) return (uint16_t)(head[k + 22] | head[k + 23] << 8);
    if (size >= (uint32_t)n) break;
    k += 8 + (int)(size + (size & 1));
  }
  return 0;
}
}  // namespace

namespace core {
namespace preview {
int start(const char* path) { return ask(path, true); }
int info(const char* path) { return ask(path, false); }
void stop() {
  next.on = false;
  quieten(), drop();
  if (st.st != kFailed) st.st = kIdle;
}
bool sounding() {
  if (!st.play || st.st == kFailed || st.st == kIdle) return false;
  return st.st != kDone || (plays && exb_now() < ends);
}
const Status& status() { return st; }
void set_level_db(int db) {
  db = db < kLevelMinDb ? kLevelMinDb : db > kLevelMaxDb ? kLevelMaxDb : db;
  if (db == level) return;
  level = db, dirty = true;
  if (plays) tell(recmsg::kPreviewLevel);
}
int level_db() { return level; }
}  // namespace preview
}  // namespace core

namespace file_preview {
void begin(uint32_t sample_bytes, uint32_t before) {
  at = sample_bytes >= before + kBytes ? (sample_bytes - kBytes) & ~63u : 0;
  next.on = plays = owes_stop = known = dirty = locked = false, phase = kRest, job = 0, st = Status{}, ends = quiet = retry = 0, level = kLevelDefDb;
}
bool done(const struct exb_event& e) {
  if (e.b & EXB_DONE_POOL) {
    if (e.a != (uint32_t)kSlot) return false;
    if (phase != kRead && phase != kLook) return true;
    struct exb_pool_info i;
    const bool good = e.b == EXB_DONE_POOL && exb_pool_info(kSlot, &i) >= 0 && i.rate > 0 && i.frames > 0;
    if (!good) return st.st = kFailed, phase = kRest, true;
    st.rate = (uint32_t)i.rate, st.frames = i.frames, st.ch = (uint16_t)i.channels;
    if (phase == kLook) return phase = kHeadJob, job = 0, retry = 0, true;
    phase = kRest;
    if (!tell(recmsg::kPreviewPlay)) return st.st = kFailed, true;
    uint32_t n = i.head_frames < i.frames ? i.head_frames : i.frames;
    if (n > kMaxSeconds * st.rate) n = kMaxSeconds * st.rate;
    st.st = kDone, plays = true, ends = exb_now() + (uint64_t)n * 1000000 / st.rate + 2 * kAgain;
    return true;
  }
  if (job <= 0 || e.a != (uint32_t)job) return false;
  job = 0, phase = kRest;
  if (!next.on && st.st == kHeader) st.bits = e.b ? 0 : bits_of((int)e.n), st.st = kDone;
  return true;
}
void step(uint64_t now) {
  if (!known) read_level();
  if (known && dirty && !locked) {
    const uint8_t r[2] = {kVersion, (uint8_t)-level};
    dirty = exb_rec_put(kBox, kKey, r, sizeof r) != 0;
  }
  if (owes_stop) owes_stop = !tell(recmsg::kPreviewStop);
  if (phase == kHeadJob && !job && now >= retry) {
    job = exb_file_read(next.path, 0, head, (int)kHead);
    if (job <= 0) job = 0, retry = now + kAgain;
  }
  if (!next.on || phase != kRest || owes_stop || now < quiet || now < retry) return;
  next.on = false;
  st.st = kHeader;
  phase = next.play ? kRead : kLook;
  if (exb_pool_set(kSlot, next.path, at, next.play ? kBytes : 0, next.play ? EXB_POOL_HEAD : 0) != 0) st.st = kFailed, phase = kRest;
}
uint32_t due(uint64_t now) {
  if (!known || (dirty && !locked)) return 100000;
  if (owes_stop || (phase == kHeadJob && !job)) return kAgain;
  return next.on && phase == kRest ? (now < quiet ? (uint32_t)(quiet - now) : 0) : ~0u;
}
}  // namespace file_preview
