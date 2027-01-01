// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/menu_page.h - the MENU (YES on SIDECAR) and KEYS pages on the box's screen (pages.h): upstream's
// (../../upstream/core/ui/page_menu.cpp, unchanged). The MENU has a row for each page the port has, PLAY's SONG and FILL and
// MODULATION's LFO and MORPH among them; KEYS lists upstream's shortcuts less those that do nothing here yet.
#pragma once
#include "pages.h"

namespace menu_page {
extern const pages::Page kMenu, kUsb, kKeys;
void begin();                                // the instance's first step
}  // namespace menu_page
