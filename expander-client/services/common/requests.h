// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/requests.h - the client mod's request numbers its services know each other by (exb_part,
// EXB_CONTROL_OF). The client mod's sc_reqs has to have them in these places.
#pragma once

namespace req {
constexpr int kTracks = 12;           // 0..11: the Rytm's tracks, a voice group each
constexpr int kLibrary = 14;          // the control service of samples and presets: SAMPLES, later Library (D13)
}  // namespace req
