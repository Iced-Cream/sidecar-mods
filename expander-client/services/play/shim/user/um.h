// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/shim/user/um.h - upstream core/user/um.h as FILL reads it: the knobs and presets of the machine in a user
// slot. The slots are not here yet: none is known, and FILL has VELOCITY for such a track.
#pragma once
#include <stdint.h>

namespace core {
namespace um {
enum : uint8_t { kFillList = 0, kFillPreset = 1, kFillPool = 2 };
struct FillKnob { uint8_t p, kind, count; char label[13]; };
inline int fill_knobs(int, FillKnob*, int) { return 0; }
inline int knob_names(int, int, char (*)[8]) { return 0; }
inline int presets(int) { return 0; }
inline const char* preset_name(int, int) { return ""; }
}  // namespace um
}  // namespace core
