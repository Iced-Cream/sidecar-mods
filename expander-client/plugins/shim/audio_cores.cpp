// SPDX-License-Identifier: GPL-3.0-or-later
// plugins/shim/audio_cores.cpp - the current graph of upstream's Teensy Audio shim (../../upstream/sdk/rmp/shim/audio), one a
// render core. The shim keeps it in one global, audio_current_graph, which every pass sets and then takes its audio blocks from:
// "plugin calls are never concurrent". On the expander two instances of one loaded copy render at the same time on
// two cores, and one would take and free the other's blocks. exb.mk compiles such a plugin (Noise Plethora) with
//   audio_current_graph defined as (*exb_audio_graph())
// so that the shim's `extern AudioGraph *audio_current_graph;`, and its definition, read as declarations of this function.
#include "exb.h"

struct AudioGraph;
AudioGraph** exb_audio_graph() {
  static AudioGraph* current[EXB_CORES + 1];   // [0]: not on a render core (make, one instance at a time)
  return &current[exb_core() + 1];
}
