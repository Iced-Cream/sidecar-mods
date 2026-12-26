// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/page_list.h - ../library/pages.cpp's table for this service (PAGES_LIST).
#pragma once
#include "../modulation/mod_pages.h"

namespace {
const pages::Page* const kPages[] = {&mod_pages::lfo, &mod_pages::morph, &mod_pages::insert, &mod_pages::master};
constexpr int kCount = sizeof kPages / sizeof kPages[0];
const core::ui::ExtraPage* const kPlays = nullptr;
const uint8_t* const kPlaysCode = nullptr;
constexpr int kPlaysCount = 0;
}  // namespace
