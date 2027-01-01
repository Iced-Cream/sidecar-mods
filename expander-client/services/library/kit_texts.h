// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/kit_texts.h - a kit's LFOs, scenes, XY pad and INSERT settings and the project's sequencer settings between the records
// Modulation and Play keep and the text files 0.5.3 has for them (kNNN.txt, tracks.txt), which a project bundle carries.
// Writes what sidecar-firmware ace19d7 core/lfo.cpp to_line, core/mod/scene.cpp and xypad.cpp to_text and core/seq/seq.cpp
// tracks_text do, and reads what their load() does. Checked against them: ../../tests/library/check_texts.cpp.
#pragma once
#include <stdint.h>

namespace kit_texts {

enum What : uint8_t { kLfo = 0, kScene, kXy, kInserts, kKitTexts, kTracks = kKitTexts, kTexts };
constexpr const char* kName[kTexts] = {"lfo", "scene", "xy", "ins", "seqtracks"};   // the bundle's formats
constexpr int kFormat[kTexts] = {1, 1, 1, 1, 1};   // ... and versions, as 0.5.3 says them (a scenes' text has 2 in its own first line)
constexpr int kRecord = 4096, kText = 32768;   // the most a record and a text take

// The record's key: a kit's (scope 3), or the project's (scope 0); kTracks has the project's alone
int key(What w);
// Its text into out: the length, 0 for a record this build cannot read. kInserts: with ins_text.h's `kit`, which is the Rytm's part
// of it, and n 0 for a kit that has only that
int text(What w, const uint8_t* rec, int n, char* out, int cap);
// The record of a text into rec: its length, 0 for a text with a line this build cannot read (0.5.3 locks such a file).
// kInserts: its other part is in ins_text.h's `kit` after it, and in `left` what the port has no place for
int record(What w, const char* text, uint32_t n, uint8_t rec[kRecord]);

// 0.5.3's learn.txt, the learned controllers, which are no project's: Modulation's record of the box (kLearnKey) into rec,
// its length, 0 for one of a newer Sidecar's. qp: what it says of QPERF FADER (kQperfKey), -1 nothing. bad: the lines this build
// cannot read, or has no room for; 0.5.3 takes the others too
constexpr int kLearnKey = 0x21, kQperfKey = 0x20, kLearnBytes = 4 + 32 * 8;
int learned(const char* text, uint32_t n, uint8_t rec[kLearnBytes], int* qp, int* bad);

}  // namespace kit_texts
