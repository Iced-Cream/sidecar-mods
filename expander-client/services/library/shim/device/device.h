// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/device/device.h - of upstream core/device/device.h (sidecar-firmware ace19d7), what the MENU's code
// asks: is the box another than the Rytm. The port's client mod is the Rytm's.
#pragma once
namespace core {
namespace device {
inline bool foreign() { return false; }
}  // namespace device
}  // namespace core
