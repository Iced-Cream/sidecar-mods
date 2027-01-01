// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/web_view.h - the web page's Seq page (web_view.cpp), and what it has of the touchscreen's view (touch.cpp).
#pragma once
#include "exb.h"
#include "sidecar_seqed.h"
#include "web.h"

namespace core {
namespace touch {
void web_wants(bool on);                        // SEQ's view is made for the web page too, whether or not there is a Display
const sidecar_seq_view_t& seq_view(uint32_t* gen);   // ... and this is it; gen counts them, 0 none yet
}  // namespace touch

namespace web_view {
void begin(web::Page* page);
void event(const exb_event& e);                 // every EXB_EV_WEB
bool take(const web::Msg& m);                   // a subscription: true
void step(uint32_t ms, bool (*time_left)(uint32_t us));   // after touch::tick
uint32_t wake_us(uint32_t ms);                  // the next step at the latest, 0 nothing is due
}  // namespace web_view
}  // namespace core
