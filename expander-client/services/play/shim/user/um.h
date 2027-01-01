// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/shim/user/um.h - upstream core/user/um.h as FILL reads it: the knobs and presets of the machine in a user
// slot (../../user_slots.cpp).
#pragma once
#include <stdint.h>

namespace core {
namespace um {
enum : uint8_t { kFillList = 0, kFillPreset = 1, kFillPool = 2 };
struct FillKnob { uint8_t p, kind, count; char label[13]; };
int fill_knobs(int slot, FillKnob* out, int max);     // those that name their values, in P order
int knob_names(int slot, int p, char (*names)[8]);    // P1..P16's, 36 at most
int presets(int slot);
const char* preset_name(int slot, int i);
}  // namespace um
}  // namespace core
