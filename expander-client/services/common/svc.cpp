// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/svc.cpp - the per-instance context table (svc.h) and newlib's rand() on it. Upstream links newlib's
// rand() on the Pi and core/host/newlib_rand.cpp on the host (next = next * 6364136223846793005 + 1, result
// (next >> 32) & 0x7fffffff, starting at 1); DAISYSP's exciter noise reads it.
#include "svc.h"

namespace svc {
Ctx* g_cur[EXB_CORES];
Ctx g_make = {0x21, 1, nullptr, 0};
}  // namespace svc

extern "C" int rand(void) {
  uint64_t& n = svc::cur()->rand_next;
  n = n * 6364136223846793005ull + 1;
  return (int)((n >> 32) & 0x7fffffff);
}
extern "C" void srand(unsigned seed) { svc::cur()->rand_next = seed; }

// C library functions upstream's engines call that blob/exb.h does not list: the blob's own (hidden) copies.
extern "C" char* strncpy(char* d, const char* s, size_t n) {   // juno::Voice::UsePatch
  size_t i = 0;
  for (; i < n && s[i]; ++i) d[i] = s[i];
  for (; i < n; ++i) d[i] = 0;
  return d;
}
// fminf / fmaxf: one instruction on AArch64 (fminnm / fmaxnm, which the compiler emits there); a call on the host
// build. As C99 says: a NaN argument gives the other.
extern "C" float fminf(float a, float b) { return a != a ? b : b != b ? a : a < b ? a : b; }
extern "C" float fmaxf(float a, float b) { return a != a ? b : b != b ? a : a > b ? a : b; }
