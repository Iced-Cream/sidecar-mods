// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/src_page.h - the picture over the Rytm's own SRC page, for the machines upstream draws one for: PLAITS, LIVE
// IN, CHOP, DSP SAMPLE, SAMPLER, JUNO, 6-OP FM, MULTISAMPLE, WAVETABLE and GRANULAR. Upstream's SRC view (sidecar-firmware
// ace19d7 core/ui/remote.cpp src_tick) with its page code unchanged (../../upstream/core/ui/pages.cpp, page_gfx.cpp, page_wave.cpp,
// page_wavegrain.cpp, page_chop.cpp), and here what that code asks of the rest: the lists, the presets, and the voices' own word on
// what sounds (../common/look.h). Every key and turn stays the Rytm's, and so do the values, locks and kit: this only draws.
// pages.h shows it, in the place of a page, through SCREEN.
//
//   from the mod:   'P' 'X' track, flag, first, n, n x {value, fraction}     the SRC page of a track whose machine has a picture is up
//                       (flag: status_page.h's; +0x40 on the track: a held step's values), with P1..P16 at first, then
//                       the span that changed. One value: that knob is named on the picture, as its turn
//                   'P' 'X' 0x7F, why                 it is not, or is another track's: 1 a page is open over it, 0 otherwise
//   to the voices:  'V' 'L', to Play: 'V' 'P'         while it shows (../common/look.h)
//
// Costs: nothing while no picture shows. While one does: a step each 50 ms, drawing only the cells that changed.
#pragma once
#include "touch.h"
#include "ui/ui.h"

namespace src_page {
void begin(const touch::Parts& p);           // the instance's first step
bool msg(uint16_t who, const uint8_t* d, uint32_t n);   // true: it was this one's, or a voice's for it
bool done(const struct exb_event& e);        // EXB_EV_DONE: false: not its job
void redraw();                               // the list on knob A moved (bank_list.h)
void lists_changed();                        // a row of a list is another
bool on();                                   // the mod shows that page
bool taken();                                // it does not, since a page opened over it. Once true
bool begun();                                // it is on, and was not. Once true
void step(uint64_t now);                     // while it shows
uint32_t due(uint64_t now);                  // microseconds until draw() has work
bool draw(core::ui::Canvas& c, uint64_t now, bool whole);   // false: it is as it was
}  // namespace src_page
