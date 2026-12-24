// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/core_port.h - ../../shim/core_port.h, with what upstream's page code (../../../upstream/core/ui)
// calls of the C library beside it: the blob's own copies (../../play/libc.cpp).
#pragma once
#include <stdarg.h>
#include <stddef.h>

#include "../../shim/core_port.h"
extern "C" int vsniprintf(char* out, size_t cap, const char* fmt, va_list ap);
extern "C" int sniprintf(char* out, size_t cap, const char* fmt, ...);
