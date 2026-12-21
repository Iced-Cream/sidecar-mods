// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/shim/hooks.h - upstream core/hooks.h: a message for the Rytm goes to the mod (exb_tell, play_svc.cpp).
#pragma once
#include <stdint.h>
namespace core {
void to_rytm(const uint8_t* m, int n);   // F0 7D 52 54 <cmd> ... F7: the mod gets <cmd> ...
}
