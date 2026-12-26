// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/shim/ui/extra.h - upstream core/ui/extra.h (sidecar-firmware ace19d7) as LIBRARY's pages have it
// (../../../library/shim/ui/extra.h), with what this service's pages have beside it.
#pragma once
#include "../../../library/shim/ui/extra.h"

namespace core {
namespace ui {
extern const ExtraPage kLfoPage, kMorphPage;
void lfo_page_reset();
void morph_page_reset();
extern const ExtraPage kInsPage, kMasterPage;
void sc_view_draw(Canvas& c, int page, int npages, int ch, const char* title, const char* right, const char* nav);   // page_ins.cpp's, for both
void sc_view_enc(int ch, int e, int d, bool func, int l);
uint16_t sc_view_tid(int ch, int e);
bool sc_view_key(int ch, int code);
uint16_t sc_view_trigs(int ch);
bool sc_view_leds(int ch, uint8_t c[16]);
int remote_lfo_track(uint32_t* gen);         // the box's selected track, 12 the FX track; gen: another was selected
int remote_voice_machine(int vi);
int out_route(int vi);                       // where the voice leaves, fx/out.h's Route
void send_fx_is(int slot, int type, bool post);   // (../../ins_page.cpp)
}  // namespace ui
}  // namespace core
