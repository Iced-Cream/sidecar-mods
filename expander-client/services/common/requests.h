// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/requests.h - the client mod's request numbers its services know each other by (exb_part,
// EXB_CONTROL_OF), decided 2026-12-22. The client mod's sc_reqs has to have them in these places. 18 and up are free: the
// inserts, the track outs and the master.
#pragma once

namespace req {
constexpr int kTracks = 12;           // 0..11: the Rytm's tracks, a voice group each
constexpr int kPlay = 12;
constexpr int kModulation = 13;
constexpr int kLibrary = 14;          // samples and presets: SAMPLES, until Library takes it over (D13)
constexpr int kDisplay = 15;
constexpr int kSendFx = 16;           // 16, 17: send FX 1 and 2
}  // namespace req
