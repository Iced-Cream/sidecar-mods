// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/rec_msg.h - what LIBRARY (../library/recorder.h) and RECORDER (../recorder/recorder_svc.cpp) say to each
// other, as MSG bytes, numbers little endian.
//
//   LIBRARY to RECORDER
//     'R' 'C' seq, want, stereo, 0, u32 mask     take number seq of these sources (rec_names.h), its voices with a bit in
//                              `stereo` in both sides. want: 1 wait for PLAY, STOP ends it; 2 wait for PLAY, one since the
//                              last take ended counts (armed again); 3 now, or if it waits already; 0 end it; 4 drop it
//     'R' 'H' seq, n, n times u16    the take's streams, one a source from the lowest on
//     'R' 'P' seq, width, u16 stream, level, 0, u32 at, u32 frames     play an open stream from this frame on; the file's
//                              length in frames
//     'R' 'Q' seq, what        0 stop, 1 pause, 2 go on
//     'R' 'L' level            0..127
//     'R' '?'                  say how it is
//     'R' 'M'                  say the box's peaks for two seconds from now: the REC page shows
//   RECORDER to LIBRARY, when something changes and every 100 ms while it does something
//     'R' 'S' State             below
//     'R' 'K' first, n, n times u16     the sources' peaks since the last, per mille of full scale
//     'R' 'I' 12 times u16     while asked for by 'R' 'M', every 66 ms: the peaks since the last of the box's channels, IN 0..11,
//                              32767 full scale
#pragma once
#include <stdint.h>

namespace recmsg {

constexpr int kSources = 25, kPorts = 36;      // the inputs: IN 0..11, then upstream's OUT side (rec_names.h kSide..)
constexpr int kSidePort = 12;
constexpr int kPeaks = 13;                     // in one message
constexpr int kBoxPorts = 12;                  // the box's channels
enum Want : uint8_t { kEnd = 0, kArm, kArmAgain, kNow, kDrop };
enum Phase : uint8_t { kIdle = 0, kWaits, kTakes, kEnding, kEnded };   // kEnding: writing what it still holds
enum Play : uint8_t { kNothing = 0, kCue, kPlays, kFades, kPaused, kOver };
enum Fault : uint8_t { kLate = 1, kUnder = 2 };   // no streams came in time; the card was too slow to play from
enum Tell : uint8_t { kStop = 0, kPause, kGoOn };

struct State {                                 // 28 bytes
  uint8_t r, s, seq, phase;
  uint8_t play_seq, play, fault, streams;      // streams: 1 it has the take's
  uint32_t frames, drops, silence;             // of the take: so far, blocks the card was too slow for, their frames
  uint32_t pos;                                // of the playback, a frame of the file
  uint32_t reserved;
};
static_assert(sizeof(State) == 28, "exb_send from process() takes 32 bytes");

}  // namespace recmsg
