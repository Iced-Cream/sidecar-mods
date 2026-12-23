// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/rec_engine.cpp - upstream's names of the recorder's sources, takes and files
// (../../upstream/core/rec/rec_names.cpp), with sniprintf from ../play/libc.cpp.
#include <stddef.h>

extern "C" int sniprintf(char* out, size_t cap, const char* f, ...);

#include "../../upstream/core/rec/rec_names.cpp"
