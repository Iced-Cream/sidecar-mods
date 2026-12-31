// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/shim/core_port.h - the build's side of upstream's core/platform.h, for the sequencer's sources: the
// runtime has one kind of memory, and the few C library functions blob/exb.h does not offer are the blob's own
// (libc.cpp).
#pragma once
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#define CORE_COLD
#define CORE_RAM2
#define CORE_STR(s) s
extern "C" int vsniprintf(char* out, size_t cap, const char* fmt, va_list ap);
extern "C" int sniprintf(char* out, size_t cap, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
