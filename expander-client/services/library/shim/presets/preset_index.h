// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/presets/preset_index.h - of upstream core/presets/preset_index.h (sidecar-firmware ace19d7) what JUNO's and
// 6-OP FM's list on knob A takes (../../bank_list.h): the card's folders of presets and the project's lists, ../../presets.h's.
#pragma once
#include <stdint.h>

namespace core {
namespace presets {
enum { kIxJuno = 0, kIxFm = 1 };                 // the two roots: folders 0 and 1
enum { kAddRead = -4, kAddBusy = -3, kAddFull = -2, kAddNo = -1 };
bool full(int kind);
bool ready();
uint32_t gen();
int count(int folder);
const char* name(int folder, int row);
bool is_dir(int folder, int row);
int child(int folder, int row);
int parent(int folder);
int row_in_parent(int folder);
const char* folder_name(int folder);
int rows(int kind);
const char* row_name(int kind, int row, char* b, int cap);
bool built_ins(int kind);
int add(int kind, int folder, int row, bool* was_there, int at = -1);
bool add_poll(int* slot, bool* was_there);       // true once: a kAddRead's end
}  // namespace presets
}  // namespace core
