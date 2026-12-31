// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/arp_page.cpp - the ARP page's half in the step: upstream's page code (../../upstream/core/ui/page_arp.cpp,
// unchanged) for its keys and turns, and the picture that arp_draw.cpp draws.
#include <string.h>

#include "page.h"

#include "ui/page_arp.cpp"

namespace core {
namespace page {
bool arp_picture(bool all) {
  static ArpPicture last, now;
  memset((void*)&now, 0, sizeof now);
  now.track = ui::track_now(), now.machine = ui::remote_track_machine(now.track), now.cfg = arp::get(now.track), now.touched = ui::touched;
  if (!all && !memcmp(&now, &last, sizeof now)) return false;
  memcpy((void*)&last, &now, sizeof now);
  Picture& p = back();
  p.which = kArp, p.arp = now;
  return true;
}
}  // namespace page
}  // namespace core
