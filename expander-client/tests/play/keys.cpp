// SPDX-License-Identifier: GPL-3.0-or-later
// tests/play/keys.cpp - the box's keys for run_play.c, by the services' own list (../../services/common/box_keys.h):
// upstream's code of the key of that name, 0xFF for one that no page takes.
#include "box_keys.h"

extern "C" int key_code(const char* name) { return box_keys::find(name); }
