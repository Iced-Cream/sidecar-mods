// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/slots_engine.cpp - upstream's reader of a project's slot map and its choice of what a user slot plays
// (../../upstream/teensy/libraries/RytmPlugins), with sniprintf from ../play/libc.cpp. The loader and the messages are here
// for rmp_id_ok and rmp_plugin_fp: what no call reaches is left out.
#include <stddef.h>

extern "C" int sniprintf(char* out, size_t cap, const char* f, ...);
#define RMP_SNPRINTF sniprintf

#include "../../upstream/teensy/libraries/RytmPlugins/src/rmp_loader.cpp"
#include "../../upstream/teensy/libraries/RytmPlugins/src/rmp_proto.cpp"
#include "../../upstream/teensy/libraries/RytmPlugins/src/rmp_resolve.cpp"
#include "../../upstream/teensy/libraries/RytmPlugins/src/rmp_slots.cpp"
#define ws presets_ws   // (rmp_resolve.cpp has one too)
#include "../../upstream/teensy/libraries/RytmPlugins/src/rmp_presets.cpp"
