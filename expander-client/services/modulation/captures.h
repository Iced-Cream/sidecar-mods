// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/captures.h - AMP's captures: the files of the card's /shared/NAM, and which of them each AMP slot of the
// kit plays. In place of the control side of sidecar-firmware ace19d7 core/fx/amp.cpp (the list, the load job, MODL's text).
// The engine is in the insert's and the master's services, which get the weights as messages (../fx/amp_svc.h).
//
// One capture is read at a time, and each instance is sent one at a time: the next waits for its answer. So a knob that runs
// over many files plays the one it stops at. The folder is listed when the first AMP slot shows up, when a slot is set to AMP
// on a page, and when MODL is turned while nothing is there.
//
// Different from upstream: no MAX 6. The runtime asks each INSERT AMP what it costs and refuses one there is no room for; the
// track then has the INSERT without AMP and MODL says NO ROOM. The master's MAX 2 is its service's.
//
// The blob has one instance, so this is in its globals, as chains.h's settings are.
#pragma once
#include <stdint.h>

#include "../common/requests.h"

namespace captures {

constexpr int kNameMax = 48;                    // a file's name (longer: left out of the list), upstream's
constexpr int kInsts = req::kTracks + 1, kSlots = 4;   // the tracks' inserts with two slots each, the master with four

void begin();
void look();                                    // list the folder again
bool amp_on();                                  // a slot of the kit is AMP

struct Target { int inst; uint8_t serial; };    // -1 none; serial: another value is another instance, on the same handle too
// settled: the instances have all their parameters (a slot's PAIR must be there before its capture). plays(chain, slot): MODL
// as it plays, moved by an LFO or MORPH. The microseconds until it wants the next step, ~0 none
uint32_t step(uint32_t ms, const Target* t, const uint8_t* voice_of, bool settled, int (*plays)(const void*, int, int), const void* of);
template <class P>
uint32_t step(uint32_t ms, const Target* t, const uint8_t* voice_of, bool settled, const P& plays) {
  return step(ms, t, voice_of, settled, [](const void* p, int c, int s) { return (*static_cast<const P*>(p))(c, s); }, &plays);
}
bool done(int job, int code, int n);            // EXB_EV_DONE; false: not a job of this
bool answer(int inst, const uint8_t* d, int n);  // an effect's; false: not one

const char* file_for(int v);                    // the file MODL picks at v, "" none
int knob_for(const char* file, int v);          // MODL for that file: v itself when it picks it, -1 it is not there
void text(int c, int s, int v, char* b, int cap);   // MODL's: the file's short name, or why it does not play
bool take_changed();                            // the texts may be others
}  // namespace captures
