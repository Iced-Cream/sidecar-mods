// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/pair_page.h - the WEB UI page on the box's screen (pages.h): a code to pair a browser with Sidecar's web page
// (docs/WEB.md "Pairing by code" of expander-runtime). In place of upstream's WEB UI page, whose other rows (the web page on
// and off, how many devices are paired, forget them) are the key holder's here, with xrt.py.
//
// A code is asked for only by YES on this page. It shows here and on SIDECAR while Sidecar's pages are on the box's screen, and
// ends as they leave it. It goes nowhere else: not to the log, the mod or the web page.
#pragma once
#include "pages.h"

namespace pair_page {
extern const pages::Page kPage;
void begin();                                // the instance's first step
bool event(const struct exb_event& e);       // EXB_EV_WEB: true, it was about a code
void step(uint64_t now);                     // each step, whichever page shows
}  // namespace pair_page
