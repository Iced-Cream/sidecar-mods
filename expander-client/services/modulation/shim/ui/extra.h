// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/shim/ui/extra.h - upstream core/ui/extra.h (sidecar-firmware ace19d7) as LIBRARY's pages have it
// (../../../library/shim/ui/extra.h), with what the LFO and MORPH pages have beside it.
#pragma once
#include "../../../library/shim/ui/extra.h"

namespace core {
namespace ui {
extern const ExtraPage kLfoPage, kMorphPage;
void lfo_page_reset();
void morph_page_reset();
int remote_lfo_track(uint32_t* gen);         // the box's selected track, 12 the FX track; gen: another was selected
int remote_voice_machine(int vi);
}  // namespace ui
}  // namespace core
