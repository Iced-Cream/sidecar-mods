// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/sfz_engine.cpp - upstream's .sfz and .elmulti readers (../../upstream/core/msamp), with sniprintf from
// ../play/libc.cpp.
#include <stddef.h>

extern "C" int sniprintf(char* out, size_t cap, const char* f, ...);

#include "../../upstream/core/msamp/sfz.cpp"
#include "../../upstream/core/msamp/elmulti.cpp"
