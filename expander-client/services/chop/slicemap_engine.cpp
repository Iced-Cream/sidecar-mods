// SPDX-License-Identifier: GPL-3.0-or-later
// services/chop/slicemap_engine.cpp - upstream's core/chop/slicemap.cpp, unchanged, with newlib's name for snprintf
// given to the C library that compiles it. Only GRID, the span, SHUFFLE and NEIGHBOUR CHANCE are reached here; the
// linker leaves the rest (the files, the edits) out.
#include <stdio.h>
#define sniprintf snprintf
#include "../../upstream/core/chop/slicemap.cpp"
