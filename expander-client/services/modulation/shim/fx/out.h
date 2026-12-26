// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/shim/fx/out.h - of upstream core/fx/out.h (sidecar-firmware ace19d7), what the INSERT page names. A
// voice's OUT, LEV, PAN, WID and DEC are kit values of the Rytm (box/trackout.c), which has a page of its own for them, so here
// is only the route, for the strip's OUT box; the rest stands in for the page's OUT view, which never shows.
#pragma once
#include <stdint.h>

namespace core {
namespace out {
enum Route : uint8_t { kTrk = 0, kPre, kPost, kRoutes };
struct Control { uint8_t route[8]; };
extern Control control;                        // (../../ins_page.cpp, as the page is drawn)
inline const char* route_name(int r) { return r == kPre ? "PRE" : r == kPost ? "POST" : "TRK"; }
inline void value_text(int, int, char* b, int) { b[0] = 0; }
inline int param(int, int) { return 0; }
inline void set_route(int, int) {}
inline void set_param(int, int, int) {}
}  // namespace out
}  // namespace core
