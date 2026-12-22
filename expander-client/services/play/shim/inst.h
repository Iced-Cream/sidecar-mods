// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/shim/inst.h - upstream core/inst.h's way to a voice's instances, for the sequencer and the arpeggiator.
// voice.cpp has it: the instances are the track's render instances, reached with exb_send.
#pragma once
#include "inst_alloc.h"
#include "machines.h"
namespace core {
namespace inst {
bool seq_on(int vi, int note, int vel, const seq::PolyCfg& cfg);
void seq_off(int vi, int note);
bool play_on(int vi, int note, int vel, const seq::PolyCfg& cfg);
void play_off(int vi, int note);
}  // namespace inst
}  // namespace core
