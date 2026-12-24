// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/lists_page.h - the POOL page on the box's screen (pages.h): upstream's own (upstream/core/ui/page_pool.cpp,
// unchanged) over the project's lists (pools.h), and the browser REPLACE opens (upstream's core/lib/srclib.cpp).
//
// The browser's folders and files come from the card's index (index.h), a bite of it a step: no folder is read from the card.
// Upstream's EDIT, a row in SAMPLE EDIT, is left out until the port has that page.
#pragma once
#include "instruments.h"
#include "pages.h"
#include "tables.h"
#include "voices.h"

namespace lists_page {
extern const pages::Page kPage;
void begin(pools::Pools* l, card::Index* i, voices::Voices* v, const tables::Tables* t, const inst::Instruments* n);   // the first step
void step();                                 // each step, whichever page shows
bool busy();                                 // step() has work now
}  // namespace lists_page
