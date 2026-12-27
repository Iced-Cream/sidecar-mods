// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/pool/pcache.h - of upstream core/pool/pcache.h (sidecar-firmware ace19d7) what the sample editor takes:
// its private blocks, out of the part of LIBRARY's sample block that is the editor's (../../sedit_live.cpp).
#pragma once
#include <stdint.h>

namespace core {
namespace pcache {
constexpr uint32_t kMaxFrames = 1u << 22;
int alloc_private(uint64_t bytes, void** p);   // -1: no room
void release(int block);
}  // namespace pcache
}  // namespace core
