// SPDX-License-Identifier: MIT
// Copyright 2012 Emilie Gillet. (Mutable Instruments' stmlib, MIT; see the full notice in upstream/engines/Plaits.)
//
// Fast 16-bit pseudo random number generator: stmlib's, with its state in the calling instance's context
// (services/common/svc.h) instead of a global, for the Sidecar machine services. Upstream (sidecar-firmware ace19d7,
// sim/plaits/shim/stmlib/utils/random.h) keeps one state per render core; the sequence is the same.
#ifndef STMLIB_UTILS_RANDOM_H_
#define STMLIB_UTILS_RANDOM_H_

#include "stmlib/stmlib.h"
#include "svc.h"

namespace stmlib {

class Random {
 public:
  static inline uint32_t state() { return svc::cur()->rng; }
  static inline void Seed(uint32_t seed) { svc::cur()->rng = seed; }
  static inline uint32_t GetWord() {
    uint32_t& s = svc::cur()->rng;
    s = s * 1664525L + 1013904223L;
    return s;
  }
  static inline int16_t GetSample() { return static_cast<int16_t>(GetWord() >> 16); }
  static inline float GetFloat() { return static_cast<float>(GetWord()) / 4294967296.0f; }

 private:
  DISALLOW_COPY_AND_ASSIGN(Random);
};

}  // namespace stmlib

#endif  // STMLIB_UTILS_RANDOM_H_
