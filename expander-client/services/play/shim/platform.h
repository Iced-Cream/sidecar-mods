// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/shim/platform.h - what upstream's sequencer sources (../../../upstream/core/seq, arp; unchanged) take
// from core/platform.h: the clock and the log, on the runtime's imports (play_svc.cpp).
#pragma once
#include "core_port.h"

namespace core {
uint32_t now_us();   // the runtime's clock
uint32_t now_ms();   // the same, as this step began
void log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));   // a line in the runtime's log
}  // namespace core
