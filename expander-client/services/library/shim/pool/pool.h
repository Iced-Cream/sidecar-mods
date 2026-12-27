// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/pool/pool.h - of upstream core/pool/pool.h (sidecar-firmware ace19d7) what the sample editor takes.
#pragma once
#include <stdint.h>

#include "../../../common/row_slots.h"

namespace core {
constexpr int kPool = 127;                    // rows a bank
inline int pool_slot(float smp) { return rows::row_of(smp); }
// (a new file is in the card's index, ../../index.h, as soon as it is written)
inline int pool_card_add(const char*, int, int, uint32_t, uint32_t, uint32_t) { return 0; }
}  // namespace core
