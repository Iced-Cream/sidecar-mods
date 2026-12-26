// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/shim/mod/mod.h - of upstream core/mod/mod.h, target.h's functions and rytm_param.h (sidecar-firmware
// ace19d7), what the pages ask of a target. Behind it are ../../targets.h and the service (../../page_state.h).
#pragma once
#include "mod/target.h"

namespace core {
namespace mod {
float base(Tid t);                           // what t plays without MORPH, in steps
void manual_knob(Tid t);                     // a page turned the knob: it plays, not MORPH, until the fader moves
bool rp_on();                                // the box has said which machines its tracks play
bool rp_word_active(int track, int word);
}  // namespace mod
}  // namespace core
