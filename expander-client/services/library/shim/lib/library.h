// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/lib/library.h - of upstream core/lib/library.h (sidecar-firmware ace19d7) what the sample editor takes:
// whether a file's content is known, for a pool that finds the same audio in another row (../../sedit_live.cpp). The list on knob A
// looks a file up in its pool, which goes by the file's name here (../../lists_page.cpp).
#pragma once
#include <stdint.h>

namespace core {
namespace lib {
struct Ref { const char* path; };
bool ref_for_path(const char* path, Ref* out);   // it is; else it is worked out next
uint32_t gen();                                  // another once the file last asked for is known
}  // namespace lib
}  // namespace core
