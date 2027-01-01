// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/engine.h - of upstream core/engine.h (sidecar-firmware ace19d7) what a sample's overview notes of its time.
#pragma once
#include <stdint.h>

namespace core {
inline uint32_t now_us() { return 0; }
inline void idle_note(const char*, uint32_t) {}
}  // namespace core
