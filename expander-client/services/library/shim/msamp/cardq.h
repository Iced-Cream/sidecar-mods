// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/msamp/cardq.h - of upstream core/msamp/cardq.h (sidecar-firmware ace19d7) what a sample's overview takes:
// its reads off the thread that draws. Here a request is run again once the bytes it read are there (../../src_wave.cpp).
#pragma once
#include <stdint.h>

#include "pool/pool.h"

namespace core {
namespace cardq {
enum State : uint8_t { kFree, kPosted, kDone };
enum Kind : uint8_t { kFnReq, kCloseReq };
struct Req {
  uint8_t state;
  void (*fn)(Req*);
};
inline bool worker() { return true; }
inline bool idle(const Req* r) { return r->state != kPosted; }
void async(Req* r, int kind, File* f, void* buf, int n, void*, int);
inline bool cancel(Req*) { return true; }
inline void wait(Req*) {}
}  // namespace cardq
}  // namespace core
