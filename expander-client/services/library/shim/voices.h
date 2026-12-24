// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/voices.h - of upstream core/voices.h (sidecar-firmware ace19d7) what page_chop.cpp takes: which voices play
// CHOP, for a page that no track was named for. In the port one always is.
#pragma once
#include "machines.h"

namespace core {
struct NoVoice { const void* cp; };
inline constexpr NoVoice v[kVoices] = {};
}  // namespace core
