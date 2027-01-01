// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/look.h - what a voice says of itself for the picture over the Rytm's SRC page (../library/src_page.h).
// LIBRARY asks with 'V' 'L' once a second while the picture shows, and a voice answers for the next 1.5 s, by messages of 32
// bytes at most, one a 12-frame chunk. Asked by nobody, a voice does a compare a chunk. Little endian; floats as they are.
//
//   'V' 'L' u8 all                            the question, to every instance the track has; 1 (every eighth): answer whether it
//                                             changed or not. One that has not is not asked again: it rests
//   DSP SAMPLE, SAMPLER
//     'V' 'H' u16 place                       where it reads, 1 + 0..65534 of the file, 0 nowhere: as it moves, 20 times a second
//   6-OP FM, MULTISAMPLE
//     'V' 'N' u8 notes, u8 note, u32 ms       notes sounding, the last trig's (0xFF: none) and how long ago: as the two change
//   WAVETABLE
//     'V' 'F' u8 tag, 0, u16 frames, u16 table, f32 pos     the table's frames (0: none plays), and POS as it is heard
//     'V' 'C' u8 tag, u8 first, 12 x i16      the frame there, kWtCols of its samples at kWtScale: after 'F', 10 times a second
//   GRANULAR
//     'V' 'S' u8 tag, u8 flags, u8 grains, 0, u16 source, f32 head     kGr...: a picture begins, 12 times a second
//     'V' 'G' u8 tag, u8 first, 7 x (u16 place, u8 level, u8 reversed)     its grains, 0..65535 and 0..255
//     'V' 'O' u8 tag, u8 first, 7 x (i16 low, i16 high)     its source's outline, kGrCols columns at 1 / 32768: a file's once,
//                                             before the first picture of it; a live source's with every one
//     'V' 'E' u8 tag                          the picture is whole
//
// PLAY has a question of its own, 'V' 'P' u8 track, and answers each once:
//     'V' 'P' u8 track, u8 flags, u8 root, u8 CHD, INV, SPR, VOI, u8 loads, 0, u32 ms
//                                             flags 1: the track's notes are the Sidecar's; 2: that chord is what the pads play
//                                             (else the root is the last trig's it heard of); loads: another with each
//                                             pattern; ms since a note of the track's went through it, ~0 none has
#pragma once
#include <stdint.h>
#include <string.h>

#include "svc.h"

namespace look {
constexpr int kWtCols = 124, kWtPiece = 12, kGrCols = 126, kGrPiece = 7;
constexpr float kWtScale = 1.0f / 16384.0f;
enum : uint8_t { kGrSource = 1, kGrLive = 2, kGrFrozen = 4, kGrAnim = 8 };
enum : uint8_t { kPlayOwns = 1, kPlayLive = 2 };

// Who asked, and when the next answer is due; in frames of the box, which go on while the voice rests
struct Asked {
  uint64_t till, next;                       // 0: nobody has asked; the next answer's time
  bool now;                                  // asked just now: the answer goes at once, changed or not
  bool stale;                                // what it would say may have changed with nothing sounding: a resting voice has to run for it
  bool msg(const uint8_t* d, int n) {
    if (n != 3 || d[0] != 'V' || d[1] != 'L') return false;
    now = now || d[2];
    return till = svc::cur()->frame + 72000, true;
  }
  bool on() const { return till > svc::cur()->frame; }
  bool busy() const { return now || (stale && on()); }
  bool due() const { return on() && (now || svc::cur()->frame >= next); }
  void told(int ms) { now = stale = false, next = svc::cur()->frame + 48 * ms; }
};
inline bool say(const void* m, int n) { return exb_send(svc::control_of(), EXB_EV_MSG, 0, 0, m, n, 0) == 0; }

// DSP SAMPLE's and SAMPLER's
struct Head {
  Asked a;
  uint16_t was;
  bool busy() const { return a.now || (was && a.on()); }   // (it is to say that it is nowhere, too)
  void step(float place) {                   // 0..1, below 0 nowhere
    if (!a.due()) return;
    const uint16_t at = place < 0.0f ? 0 : (uint16_t)(1 + (int)(place * 65534.0f));
    if (at == was && !a.now) return;
    uint8_t m[4] = {'V', 'H'};
    memcpy(m + 2, &at, 2);
    if (say(m, sizeof m)) was = at, a.told(50);
  }
};

// 6-OP FM's and MULTISAMPLE's. The note is the last trig's, a chord's root
struct Notes {
  Asked a;
  uint64_t at;                               // the last trig's frame
  uint8_t note, was_note, was;
  bool any, fresh;
  void trig(int n) { note = (uint8_t)n, at = svc::cur()->frame, any = fresh = true; }
  bool busy() const { return a.now || ((fresh || was) && a.on()); }
  void step(int sounding) {
    if (!a.due() || (sounding == was && !fresh && !a.now)) return;
    uint8_t m[8] = {'V', 'N', (uint8_t)sounding, any ? note : (uint8_t)0xFF};
    const uint64_t gone = (svc::cur()->frame - at) / 48;
    const uint32_t ms = !any || gone > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)gone;
    memcpy(m + 4, &ms, 4);
    if (say(m, sizeof m)) was = (uint8_t)sounding, fresh = false, a.told(50);
  }
};
}  // namespace look
