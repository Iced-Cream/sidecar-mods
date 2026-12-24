// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/slots_page.h - the USER SLOTS page on the box's screen (pages.h): upstream's page (../../upstream/core/ui/
// page_slots.cpp, unchanged) over user_slots.h. What it sets goes through the console's words, as the web page's.
#pragma once
#include "pages.h"
#include "user_slots.h"

namespace slots_page {
extern const pages::Page kPage;
void begin(user::Slots* s);                  // the instance's first step
// What slot 0..8 (U1..U5, UFX1..UFX4) plays, as upstream's pages say it: "---" nothing, "NAME..." not running yet, "!NAME"
// it cannot be played. The id the slot names, "" none
const char* shown(int s, char* name, int cap);
}  // namespace slots_page
