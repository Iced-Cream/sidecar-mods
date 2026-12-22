// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/shim/rmp_format.h - upstream's user machine package header, for core/inst_alloc.cpp's user_decl. The
// port has no user machines (port plan D13), so nothing calls it.
#pragma once
#include <stdint.h>
enum { RMP_PITCH_NONE = 1 };
inline int rmp_hf_max_voices(uint32_t) { return 1; }
inline int rmp_hf_pitch(uint32_t) { return 0; }
