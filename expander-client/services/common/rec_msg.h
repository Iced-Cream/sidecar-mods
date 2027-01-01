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
//     'R' 'X' tag, left, right, shift     for two seconds from now, the wave of these two inputs (the same one twice: that one, else
//                              their mean) as 'R' 'W', a column the least and the most of 8 << shift frames. Another tag: from the start.
//                              Two at once: the touchscreen's has tags 0 to 127, the SCOPE page's on the box 128 to 255
//     'R' 'T' seq, what, ..    the sampler's take: 0 drop it, 1 it ends now, 2 Arm below (said again: nothing new)
//     'R' 'B' Preview          below: a file the browser plays, from LIBRARY's own pool (../library/file_preview.h)
//     'R' 'D' ReadAsk          below: read a stretch of a file as a voice does, for the card's speed test (../library/sdtest.h)
//   RECORDER to LIBRARY, when something changes and every 100 ms while it does something
//     'R' 'S' State             below
//     'R' 'K' first, n, n times u16     the sources' peaks since the last, per mille of full scale
//     'R' 'I' 12 times u16     while asked for by 'R' 'M', every 66 ms: the peaks since the last of the box's channels, IN 0..11,
//                              32767 full scale
//     'R' 'W' tag, n, n times i16 least, i16 most     while asked for by 'R' 'X': the next columns, n 1 to 7, 32767 full scale
//     'R' 'U' Sampled          the sampler's take, when it changes and every 100 ms while it waits or runs
//     'R' 'D' ReadDone         how long that took
#pragma once
#include <stdint.h>

namespace recmsg {

constexpr int kSources = 25, kPorts = 37;      // the inputs: IN 0..11, then upstream's OUT side (rec_names.h kSide..),
constexpr int kAutoPort = 36;                  // then what the auto sampler plays (../library/autosamp.h)
constexpr int kSidePort = 12;
constexpr int kPeaks = 13;                     // in one message
constexpr int kBoxPorts = 12;                  // the box's channels
constexpr int kWaveCols = 7, kWaveFrames = 8, kWaveShifts = 7;   // columns in one message; frames in a column of shift 0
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

// ---- the sampler's take
constexpr float kVoiceGain = 0.35f;            // what a Sidecar voice comes at (sidecar-firmware ace19d7 core/voices.h)
constexpr uint8_t kNoPort = 0xFF;
enum Sample : uint8_t { kSampleDrop = 0, kSampleEnd, kSampleArm };
enum SampleFlags : uint8_t { kFromVoice = 1, kWithFx = 2 };   // its gain undone and full scale kept; the send FX returns added

struct Arm {                                   // 28 bytes
  uint8_t r, t, seq, what;
  uint8_t left, right;                         // the inputs; right kNoPort: mono. Both the same: that one on both sides
  uint8_t flags, start;                        // SampleFlags; upstream's samp::Start
  uint16_t stream, bars;                       // 32-bit float, as many channels; 0 bars: until it is ended
  uint32_t before, most;                       // frames kept from before the start; of the take at most
  float threshold;
  uint32_t tempo;                              // tenths, when the box says none
};
static_assert(sizeof(Arm) == 28, "no padding");

struct Sampled {                               // 32 bytes. phase: kIdle, kWaits, kTakes, kEnding, kEnded
  uint8_t r, u, seq, phase;
  uint32_t frames, before;                     // in the file so far, those before the start with them; how many those are
  uint32_t lost;                               // frames the card was too slow for: silence in the file
  float level, peak;                           // of the source since the last message; of the take
  uint64_t start;                              // the take's first frame, of exb_block's frames
};
static_assert(sizeof(Sampled) == 32, "exb_send from process() takes 32 bytes");

// ---- one read of the card, timed
struct ReadAsk {                               // 16 bytes
  uint8_t r, d, seq, zero;
  uint16_t slot, zero2;                        // of LIBRARY's own pool (exb_pool_from), a file's head
  uint32_t pos, frames;                        // kReadFrames at most
};
struct ReadDone {                              // 8 bytes
  uint8_t r, d, seq, ok;
  uint32_t us;
};
constexpr uint32_t kReadFrames = 16384;
static_assert(sizeof(ReadAsk) == 16 && sizeof(ReadDone) == 8, "no padding");

// ---- a file heard from the browser, once, beside the rest
enum PreviewDo : uint8_t { kPreviewStop = 0, kPreviewPlay, kPreviewLevel };
struct Preview {                               // 16 bytes
  uint8_t r, b, what, zero;
  uint16_t slot, zero2;                        // of the pool it was given to read (exb_pool_from)
  uint32_t frames;                             // at most
  float gain;
};
static_assert(sizeof(Preview) == 16, "no padding");

// The input of each of the Rytm's tracks' machine, kSidePort + this: upstream's voices, BD BT SD LT CH/OH MT/HT CY/CB RS/CP
constexpr uint8_t kVoiceOfTrack[12] = {0, 2, 7, 7, 1, 3, 5, 5, 4, 4, 6, 6};

}  // namespace recmsg
