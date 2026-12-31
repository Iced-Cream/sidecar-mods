// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/shim/ui/remote.h - upstream core/ui/remote.h: what the Rytm's 33 said of its tracks (voice.cpp), and the
// page on the box's screen (page_svc.cpp).
#pragma once
#include <stdint.h>

#include "ui/page.h"
namespace core {
namespace ui {
int remote_track_voice(int r);     // the voice 0..7 of Rytm track r, -1 not known
int remote_track_machine(int r);   // its machine (machines.h), 0x7F not a Sidecar one, -1 not reported yet
bool remote_track_smpl(int r);     // DSP SAMPLE's byte, and its instances are SAMPLER's service
int remote_track_param(int r, int k);   // its machine parameter k as the box holds it, 0..127
int remote_track_src14(int r);     // the pool row its sound has: P1 or P11, 0..16383, -1 not known
int remote_selected_track(uint32_t* moves);   // the track selected on the box, -1 not known, and how often that has changed
constexpr int kPageFill = 16;      // the box's 49 01 for UP + RIGHT
void remote_show_page(const char* title);     // (only FILL asks: page_fill.cpp)
inline void remote_fill_keys(bool) {}         // (UP + RIGHT is the mod's to take from the box's OS)
inline int remote_caps() { return 8; }        // the mod keeps an arpeggiator with its sound (box/play.c, sc_arp)
bool remote_open();                // a page of Play's is on top
bool remote_seq();                 // ... and it is the SEQ page
void remote_request(bool open);    // the box is asked to open or close it
void remote_show_seq();            // the SEQ page, over another page of Play's too
}  // namespace ui
}  // namespace core
