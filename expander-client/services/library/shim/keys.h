// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/keys.h - of upstream core/keys.h (sidecar-firmware ace19d7), what the AUTO page asks: is there a MIDI
// device on the USB-A ports. ../samp_page.cpp has it.
#pragma once
namespace core {
namespace keys {
struct View {
  int present;                               // 0: none
};
View view();
}  // namespace keys
}  // namespace core
