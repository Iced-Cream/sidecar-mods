// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/sedit_side.h - what the parts of the sample editor need of each other: sedit_engine.cpp (upstream's file),
// sedit_io.cpp (the card) and sedit_live.cpp (the rest of the service).
#pragma once
#include <stdint.h>

#include "exb.h"

namespace core {
namespace ui {
// (upstream's names are other pages' too, whose tracks are not the editor's: chop_page.cpp, samp_page.cpp)
int sedit_selected_track(uint32_t* gen);
int sedit_track_machine(int t);
int sedit_track_voice(int t);
int remote_track_src14_fresh(int t);
bool remote_track_write(int t, int k, int value, int lo, int);
int remote_track_write_answer(int t, int k);
}  // namespace ui
namespace sedit {
// sedit_io.cpp's
void card_begin();
bool card_done(const struct exb_event& e);
bool card_busy();
// sedit_live.cpp's
bool memory_ready(bool* none);                // none: there is no memory for the editor
uint64_t size_of(const char* path);           // 0 not known
void file_came(const char* path);
// sedit_engine.cpp's
uint32_t rest();                              // microseconds until the editor looks again at what it waits for, ~0u: not before the next event
}  // namespace sedit
}  // namespace core
