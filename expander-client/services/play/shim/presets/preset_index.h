// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/shim/presets/preset_index.h - upstream core/presets/preset_index.h as FILL reads it: the preset lists of
// JUNO and 6-OP FM, a project's own (../../pool_rows.cpp) or else the built-in ones (../../fill_names.cpp).
#pragma once
namespace core {
namespace presets {
enum : int { kIxJuno = 0, kIxFm = 1 };
int rows(int kind);
bool row_used(int kind, int r);
const char* row_name(int kind, int r, char* b, int cap);
int built_in_rows(int kind);
const char* built_in_name(int kind, int r, char* b, int cap);
}  // namespace presets
}  // namespace core
