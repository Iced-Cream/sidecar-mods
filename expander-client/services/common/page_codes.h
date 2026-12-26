// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/page_codes.h - the numbers of the services' pages in 'P' 'O' (library/pages.h) and the client mod's shortcuts:
// upstream's (upstream/core/ui/page_keys.h). kLfo: upstream has none, its UP + LFO is another message.
// kChop has none either: CHOP's editor, for the track in the byte after it. Nor have kInsert (UP + FX) and kMaster.
#pragma once
#include <stdint.h>

namespace page_codes {
enum : uint8_t { kSong = 6, kMorph = 14, kFill = 16, kLfo = 33, kChop = 34, kInsert = 35, kMaster = 36 };
}  // namespace page_codes
