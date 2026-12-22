// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/shim/ui/remote.h - upstream core/ui/remote.h: what the Rytm's 33 said of its tracks (voice.cpp).
#pragma once
namespace core {
namespace ui {
int remote_track_voice(int r);     // the voice 0..7 of Rytm track r, -1 not known
int remote_track_machine(int r);   // its machine (machines.h), 0x7F not a Sidecar one, -1 not reported yet
}  // namespace ui
}  // namespace core
