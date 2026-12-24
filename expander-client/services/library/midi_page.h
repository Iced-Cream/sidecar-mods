// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/midi_page.h - the MIDI page on the box's screen (pages.h), from the MENU's row: the controllers that move the
// MORPH fader and pick its scenes, learned by moving them. In place of sidecar-firmware ace19d7 core/ui/page_midi.cpp, whose rows,
// keys and words these are. LEARN FADER, LEARN SCENE A and LEARN SCENE B: YES, then the control; it replaces the one before, and YES
// or NO meanwhile stops it. QPERF FADER: when the QUICK PERF knob is the fader (YES or knob B). MIDI LEARN: how many are learned, a console line's for other targets too; YES twice clears them all.
//
// The controllers are MODULATION's (../modulation, 'M' 'I'), which is asked while the page shows. Not here, having nothing
// behind them in the port yet: KEYBOARD ROUTE, AUTO CHANNEL, COMPUTER NOTES, USB-A and LAST.
#pragma once
#include "pages.h"

namespace midi_page {
extern const pages::Page kPage;
void begin();                                // the instance's first step
bool msg(uint16_t who, const uint8_t* d, uint32_t n);
}  // namespace midi_page
