// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/shim/voices.h - in place of upstream's core/voices.h (sidecar-firmware ace19d7): what page_lfo.cpp's
// voice_label names. Nothing calls that here (the machines' own services name their parameters, ../page_state.h) and the
// linker drops it.
#pragma once
#include <initializer_list>

#include "ui/page.h"

namespace core {
namespace ui {
const Page* page_for_voice(int machine, int vi, int mod);
const Page* src_view_page(const Page* p);
}  // namespace ui
}  // namespace core
