// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/samp_engine.cpp - upstream's sampler maths (../../upstream/core/samp/dsp.cpp), with sniprintf from
// ../play/libc.cpp.
#include <stddef.h>

extern "C" int sniprintf(char* out, size_t cap, const char* f, ...);

#include "../../upstream/core/samp/dsp.cpp"
