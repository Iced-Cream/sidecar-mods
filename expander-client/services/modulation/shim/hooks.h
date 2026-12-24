// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/shim/hooks.h - of upstream core/hooks.h (sidecar-firmware ace19d7), what page_lfo.cpp names. A user
// machine's labels are its service's parameter names here (../lfo.h), so nothing is behind it.
#pragma once
namespace core {
struct Hooks {
  const char* (*user_label)(int vi, int k, char* b, int cap);
};
inline constexpr Hooks hooks = {nullptr};
}  // namespace core
