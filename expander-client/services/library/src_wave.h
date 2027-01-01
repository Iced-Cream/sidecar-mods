// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/src_wave.h - a sample's overview for the picture over the SRC page (src_page.h): 128 columns, upstream's, from at
// most 8 KB of the file each. Eight are kept.
#pragma once
#include "pools.h"
#include "voices.h"

namespace src_wave {
void begin(pools::Pools* lists);
bool done(const struct exb_event& e);
void step(uint32_t ms);                      // while the picture shows
bool busy();                                 // it waits for the card: the job's end wakes the service
}  // namespace src_wave
