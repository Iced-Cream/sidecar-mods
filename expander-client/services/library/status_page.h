// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/status_page.h - the SIDECAR and SYSTEM pages on the box's screen (pages.h): each voice's machine, the send FX,
// a pairing code while there is one; the user slots, the recorder, the network. Upstream's StatusView (sidecar-firmware ace19d7
// core/ui/remote.cpp), which is no file of its own there. YES on SIDECAR: the MENU.
//
//   from the mod: 'P' 'T' m1..m8, fx1, post1, fx2, post2, n5 address, t1..t12
//       m: the machine on each voice, in the order BD SD RS/CP BT LT MT/HT CH/OH CY/CB: its flag (upstream's machines.h), or
//          0x7F none of Sidecar's, 0x01 MIDI, 0x21 SAMPLER. Two tracks on one voice: the first's, if that is Sidecar's
//       fx: a send FX's TYPE as the kit has it, 0 none, 64..67 UFX1..UFX4; post 1: after the Rytm's own effects
//       the Expander's network address, its first number in the top byte, 0 none
//       t: the machine of each track, BD to CB, in the same way. A mod may leave them out
//       At its start, and as any of it changes.
//
// The cores' load, the underruns, the card and the network are the runtime's to say (exb_board).
#pragma once
#include "pages.h"
#include "recorder.h"
#include "index.h"
#include "outside.h"
#include "../common/display_feed.h"
#include "sdtest.h"

namespace status_page {
// The machine a voice plays, by the Rytm's outputs BD SD RS/CP BT LT MT/HT CH/OH CY/CB: its flag, 0x7F none
bool plays(int voice);                       // ... has a machine of Sidecar's
uint8_t machine_of(int voice);
bool machine_on(int track, uint8_t* flag);   // a track's. false: the mod has not said it, and two tracks may share a voice's
int code_of(uint8_t flag);                  // upstream's machine (machines.h) of a flag that is not 0x7F
void home(dpy::Status* v);                   // the touchscreen's HOME: what is known here of it
// ... and its STATUS page, from that and the card's index
void health(sidecar_status_view_t* v, const dpy::Status& home, const card::Index& idx, bool playing);
struct exb_board board();                    // the runtime's figures of the last second
extern const pages::Page kSidecar, kSystem;
void begin(recorder::Recorder* r, const outside::Outside* o, const sdtest::Test* t);           // the instance's first step
bool msg(uint16_t who, const uint8_t* d, uint32_t n);
bool from_play(uint16_t who, const uint8_t* d, uint32_t n);   // ../common/library_link.h's 'K' 'N' and 'K' 'I'. true: it was one
bool keyboard(char* b, int cap);             // "KEYS > SD POLY", or RYTM: where the last key of a keyboard went. false: none yet
bool live(uint16_t who, const uint8_t* d, uint32_t n);   // LIVE IN's level, gate and guard, for STATUS. true: it was that
// The web page's part of it (Tracks, the mixer's names): {"machines":[the short name on each of upstream's voices, in their order],
// "src":[{"m","vb"} of each track]}, RYTM the Rytm's own sound, "?" not said (upstream's pi/engine/bridge.cpp track_src_json)
void json(txt::Out* o);
// The runtime's figures for the web page's Home and Storage: {"engine":{"cores":[busy % of each, null not measured],"blockMax",
// "passMax","budget"},"underruns":n,"sd":{"freeMB","totalMB"}}; times in microseconds, "sd" only with a card
void figures(txt::Out* o);
}  // namespace status_page
