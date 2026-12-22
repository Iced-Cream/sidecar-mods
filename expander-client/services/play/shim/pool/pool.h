// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/shim/pool/pool.h - the one thing the pattern writer (upstream core/seq/patwrite.cpp) takes from upstream's
// core/pool/pool.h: a number that moves with every project load. fill.cpp has it.
#pragma once
#include <stdint.h>
namespace core {
uint32_t project_id();
}
