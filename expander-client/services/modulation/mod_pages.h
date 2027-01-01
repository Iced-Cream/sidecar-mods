// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/mod_pages.h - MODULATION's pages on the box's screen, LFO, MORPH, INSERT and MASTER, by LIBRARY's page code
// (../library/pages.h): one page an instance, which of them it shows by 'P' 'O' and the page's number. Each stands alone, so NO
// closes the page. PAGES_LIST of that code (../Makefile).
//
// Every picture makes the Rytm draw its whole screen, so what moves by itself (an LFO's dot, a fader that is morphed by a
// controller) is shown 20 times a second while the box stands still and 5 times while it plays, as upstream does; a key and a
// turn show at once, and the QUICK PERF knob on MORPH 20 times a second.
#pragma once
#include "../common/library_link.h"
#include "../common/page_codes.h"
#include "../library/pages.h"
#include "ui/extra.h"

namespace mod_pages {
constexpr uint8_t kLfoCode = page_codes::kLfo, kMorphCode = page_codes::kMorph;
constexpr uint32_t kStill = 50000, kPlaying = 200000;
constexpr uint32_t kKnobMs = 300;               // the knob is turning until this long after its last report
extern pages::Page lfo, morph, insert, master;
extern library_link::Link library;              // MASTER's neighbours are LIBRARY's pages and SONG
bool from_library(int who, const uint8_t* d, uint32_t n);   // false: another message
}  // namespace mod_pages
