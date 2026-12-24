// SPDX-License-Identifier: GPL-3.0-or-later
// services/shim/core/msamp/cardq.h - upstream's card queue (sidecar-firmware ace19d7 core/msamp/cardq.h) as StreamVoice
// uses it, on the runtime's exb_pool_fetch: a read of what the pool's slot holds is copied at once, any other is the
// runtime's, which reads the card for every voice of every box, the read that is needed first before the others. So there
// is no queue here, and no read a voice could take back and run itself.
#pragma once
#include <string.h>

#include "../pool/card_index.h"
#include "exb.h"

namespace core {

inline uint32_t now_us() { return 0; }   // (only for take_back's waits)

namespace cardq {

enum Kind : uint8_t { kReadReq, kCloseReq };
enum State : uint32_t { kFree = 0, kPosted, kDone, kCancelled };
constexpr uint32_t kTakeBackUs = 200000;

struct Req {
  uint32_t state = kFree;
  Kind kind;
  File* f;
  char path[1];
  uint64_t off;
  uint8_t* buf;
  uint32_t len;
  int32_t got;
  uint32_t posted_us;
  int fetch = -1;       // the runtime's number of the read
  uint32_t bpf;
};

inline bool worker() { return true; }
// false: not now (the slot is being changed, or every number is in use): asked again at the voice's next step
inline bool post(Req* r) {
  r->posted_us = 0, r->fetch = -1;
  if (r->kind == kCloseReq) {
    r->f->close();
    r->state = kDone;
    return true;
  }
  const PoolFile* p = r->f->file();
  if (!p || p->slot < 0) return false;
  struct exb_pool_info in;
  const int16_t* d = exb_pool_head(p->slot, &in);
  if (!d || in.frames != p->frames || (int)in.channels != p->ch) return false;
  r->bpf = in.channels * 2;
  const uint32_t at = (uint32_t)r->off / r->bpf, n = r->len / r->bpf;
  if (at + n <= in.head_frames) {
    memcpy(r->buf, d + (size_t)at * in.channels, r->len);
    r->got = (int32_t)r->len, r->state = kDone;
    return true;
  }
  r->fetch = exb_pool_fetch(p->slot, at, n, (int16_t*)r->buf, p->within);
  if (r->fetch < 0) return false;
  r->state = kPosted;
  return true;
}
inline bool cancel(Req* r) {
  if (r->state != kPosted || exb_pool_fetch_end(r->fetch) != 0) return false;   // (being written: asked again next time)
  r->state = kCancelled;
  return true;
}
inline bool idle(Req* r) {
  if (r->state != kPosted) return true;
  const int n = exb_pool_fetched(r->fetch);
  if (!n) return false;
  r->got = n < 0 ? -1 : n * (int32_t)r->bpf, r->state = kDone;
  return true;
}
inline bool idle(const Req* r) { return r->state != kPosted; }   // (overdue's look)
inline bool take_back(Req*) { return false; }
inline void run_here(Req*) {}

}  // namespace cardq
}  // namespace core
