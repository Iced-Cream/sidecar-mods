// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/poly_page.cpp - the POLY CONFIG page's half in the step: upstream's page code (../../upstream/core/ui/
// page_poly.cpp, unchanged) for its keys, turns and track, and the picture that poly_draw.cpp draws.
#include <string.h>

#include "page.h"

#define command edit                         // (seq=...: seq.cpp's name for it)
#include "ui/page_poly.cpp"
#undef command

namespace core {
namespace page {
bool poly_picture(bool all) {
  static PolyPicture last, now;
  memset((void*)&now, 0, sizeof now);
  now.track = ui::track_now(), now.machine = ui::remote_track_machine(now.track), now.poly = seq::owns_track(now.track);
  now.cfg = seq::poly_of(now.track), now.touched = ui::pp.touched;
  int m = -1;
  now.resolved = now.poly && inst::resolve_for(ui::remote_track_voice(now.track), now.cfg, &now.notes, &m);
  if (!all && !memcmp(&now, &last, sizeof now)) return false;
  memcpy((void*)&last, &now, sizeof now);
  Picture& p = back();
  p.which = kPoly, p.poly = now;
  return true;
}
}  // namespace page
}  // namespace core
