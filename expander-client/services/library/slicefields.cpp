// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/slicefields.cpp - a slice's fields by name, their ranges and their values: the part of upstream's
// ../../upstream/core/chop/chop.cpp that every build has. The machine itself is ../chop.
#include <stddef.h>

extern "C" int sniprintf(char* out, size_t cap, const char* f, ...);   // ../play/libc.cpp

#include "../../upstream/core/platform.h"
#undef CORE_MSAMP
#define CORE_MSAMP 0
#include "../../upstream/core/chop/chop.cpp"
