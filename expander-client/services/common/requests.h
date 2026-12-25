// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/requests.h - the client mod's request numbers its services know each other by (exb_part,
// EXB_CONTROL_OF), decided 2026-12-22. The client mod's sc_reqs has to have them in these places. 34 to 47 are
// set aside for the inserts and the master, which it does not ask for yet; 48 and up are free.
#pragma once

namespace req {
constexpr int kTracks = 12;           // 0..11: the Rytm's tracks, a voice group each
constexpr int kPlay = 12;
constexpr int kModulation = 13;
constexpr int kLibrary = 14;          // the pool lists and what is in the box pool of them (D13)
constexpr int kDisplay = 15;
constexpr int kSendFx = 16;           // 16, 17: send FX 1 and 2
constexpr int kTrackOut = 18;         // 18..29: each track's TRACK OUT, part 0 (parameters 0 LEV, 1 PAN, 2 WID)
constexpr int kRecorder = 30;         // the recorder's taps and the playback of its takes (part 0, one instance)
constexpr int kSendFxUser = 31;       // 31, 32: the plugin of send FX 1 and 2 while a user slot plays there
constexpr int kSpare = 33;            // the auto sampler's own 6-OP FM or JUNO, there only while it records one
constexpr int kInsert = 34;           // 34..45: each track's insert chain, INSERT or INSERT AMP (part 0)
constexpr int kInsertBus = 46;        // bus 3's chain, INSERT BUS (part 0)
constexpr int kMaster = 47;           // the master FX, one of its three builds (part 0)
}  // namespace req
