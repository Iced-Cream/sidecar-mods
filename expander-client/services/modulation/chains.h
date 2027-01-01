// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/chains.h - the settings of the insert effects, of bus 1 to 3's chains and of the master, a kit's: what the
// INSERT and MASTER pages set, kept here with the kit's LFOs and scenes (decided 2026-12-26) and sent to the effects' own
// services as parameters. In place of the control halves of sidecar-firmware ace19d7 core/fx/insert.cpp, insert_card.cpp and
// master.cpp, whose defaults, limits and texts these are; the pages call them by upstream's names (shim/fx/).
//
// Thirteen chains, as upstream numbers them: 0..7 the voices', 8..10 the buses', 11 and 12 the master's. A knob of one goes by
// its number in ../fx/chain.h: 0 A TYPE, 1..4 P1..P4, 5 MIX, 6..11 B's, 12..15 HPF LPF LOW HIGH, 16 SC MODE, 17 SRC, 18..23
// S1..S6, 24 MON. kGlobal is a fourteenth, the master's own: 0 BYP, 1 SRC, 2 LEV, 3 TRIM (dB down), 4..7 its slots' PAIR, and 8
// bus 3's ROUTE. The voices' levels into buses 1 to 3 are beside them, by core::ins::set_send
// and send_knob; set() takes them too, as chain kLevels: voice x 3 + bus.
//
// Different from upstream:
//   AMP's MODL is kept with its file's name (captures.h), as in upstream's files, so it stays the same capture when others come
//   into the folder.
//   Bus 1 and 2's HPF and LPF are the Rytm's own knobs BASE and WIDTH on its SEND FX pages, and so are the kit's there. Here
//   they are what the box last said, and a turn here is told to it. An HPF and an LPF that cross have no BASE and WIDTH: the
//   LPF then opens as far as it takes.
//
// The blob has one instance, so this is in its globals, as the pages' state is.
#pragma once
#include <stdint.h>

#include "captures.h"

namespace chains {

constexpr int kChains = 13, kGlobal = 13, kLevels = 14;
constexpr int kKnobs = 25, kGlobals = 9;
constexpr int kEqAt = 12, kScAt = 16, kMonAt = 24;
constexpr int KEY_FX = 0x23;                    // the kit's record of them, beside kit_records.h's
constexpr uint8_t kFxVersion = 3;               // 2: after the settings, each AMP slot's chain x 2 + slot and file name, with its 0
                                                // 3: between the two, the voices' levels into buses 1 to 3, by voice
constexpr int kSendBytes = 8 * 3, kFxBytes = 4 + kChains * (kKnobs - 1) + kGlobals, kFxMost = kFxBytes + kSendBytes + kChains * 2 * (1 + captures::kNameMax);

int knob(int c, int j);
void set(int c, int j, int v);                  // as the page would: a TYPE and a MODE bring their defaults
void clear();                                   // a new kit's: nothing on

int put(uint8_t* rec);                          // the record's length
bool take(const uint8_t* rec, int n);           // false: one it cannot read (or none); the settings are clear then

bool take_edited();                             // something was set since the last call; a kit's settings coming in are no edit
bool take_changed();                            // ... or came in: what plays is to be sent
bool take_filter(int bus, uint8_t* base, uint8_t* width);   // bus 0 or 1's HPF or LPF was turned: for the box
void filter_is(int bus, int base, int width);   // the box's
void filter(int bus, int* base, int* width);    // what they are
void turn_filter(int bus, int base, int width); // BASE or WIDTH itself was turned here: for the box
// MON by the web page: it ends by itself 3 s after the page said so last (a closed tab, a lost link). A page on the box that
// sets it takes it over
void lease_mon(int c, bool on, uint32_t ms);
void renew_mon(int c, uint32_t ms);             // goes on with one that runs, starts none
bool end_mons(uint32_t ms);                     // those whose time is over; true: one still runs

void off_main_is(uint8_t stems);                // the box's too: who is off the Rytm's main bus, a bit a stem

bool on(int c);                                 // something in it changes the sound
int sends();                                    // how many slots have one, of core::master::kFxSlots
bool has_send(int c);                           // a slot has one of the send FX's TYPEs
bool has_amp(int c);

const char* file(int c, int s);                 // an AMP slot's capture, "" none or not known
void set_file(int c, int s, const char* name);  // (nothing where the slot is not AMP)

const char* fx_label(int type, int k);          // the send FX's knobs by TYPE (send_labels.cpp)

void name_captures();                           // captures.h's list is about to be another: each AMP slot's file by its MODL
void find_captures();                           // ... and is: each one's MODL by its file
}  // namespace chains
