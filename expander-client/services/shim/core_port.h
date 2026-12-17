// SPDX-License-Identifier: GPL-3.0-or-later
// core_port.h for the Sidecar machine services: the few macros upstream's core/platform.h and the core files the
// services compile (core/wavetable/tables.cpp) take from the board's port (sidecar-firmware ace19d7
// core/host/core_port.h), without the host port's C++ library. Nothing here touches a card, a clock or a log: the
// services call none of platform.h's functions.
#pragma once
#include <stdint.h>
#define CORE_COLD
#define CORE_RAM2
#define CORE_STR(s) (s)
#ifndef CORE_MSAMP
#define CORE_MSAMP 1
#endif
