// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/shim/presets/preset_index.h - upstream core/presets/preset_index.h as FILL reads it: the preset lists of
// JUNO and 6-OP FM. A project's own lists are not here yet, so they are the built-in ones (../../fill_names.cpp).
#pragma once
namespace core {
namespace presets {
enum : int { kIxJuno = 0, kIxFm = 1 };
int rows(int kind);
inline bool row_used(int kind, int r) { return r >= 0 && r < rows(kind); }
const char* row_name(int kind, int r, char* b, int cap);
}  // namespace presets
}  // namespace core
