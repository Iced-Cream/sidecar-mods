// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/msg_box.h - short messages in a box on the Rytm's screen: upstream's popup (sidecar-firmware ace19d7 core/ui/remote.cpp
// remote_popup, popup_draw, its F4 and F1, and pi/engine/thermal.h). LIBRARY draws it, and the client mod shows it as the picture that the SRC
// view is (../../box/msg_box.c), over stock's screen, for 0.8 s from when it is seen. Every key stays the Rytm's.
//
//   "TOUCH: <page>"             a key turned the touchscreen to that page
//   "<page>: NOT HERE NOW"      a key's page that is not there
//   "SIDECAR AUDIO DROPOUT"     with the highest load: the session's first time the box's sound ran dry
//   "SIDECAR RUNNING HOT"       or "SOC 81C CLOCK LOWERED": the board came past its limit; again only once it has cooled
//
// The last two are offered each second until they were seen: a page of an expander's keeps the screen. The first two are not
// offered again.
//
//   to the mod    'P' 'Z'            a box is here to be shown
//   from the mod  'P' 'Z' 0 code what      a key's page by its number: what 0 the touchscreen took it, 1 it is not there
//                 'P' 'Z' 1          the box is coming up: what of this service is on the glass next is the box
//                 'P' 'Z' 2 seen     it is gone, or was refused; 1: it was seen
#pragma once
#include <stdint.h>

#include "exb.h"
#include "ui/ui.h"

namespace msg_box {
void begin();                                // the instance's first step
bool msg(uint16_t who, const uint8_t* d, uint32_t n);
void not_here(uint8_t code);                 // the page of that number (ui/page_keys.h) is not there
bool on();                                   // the box has the glass, or is to have it at once
bool moved();                                // it came, went or is another: to be drawn. Once true
void draw(core::ui::Canvas& c);
void step(const struct exb_board& b);        // once a second
}  // namespace msg_box
