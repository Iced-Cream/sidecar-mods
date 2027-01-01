// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/library_link.h - what PLAY and MODULATION say to LIBRARY about the box's screen, and LIBRARY to them. Replaces what upstream
// has in one program (sidecar-firmware ace19d7 core/ui/remote.cpp, core/keys.cpp line(), pi/engine/status_pi.cpp).
//
// LEFT and RIGHT go through all pages in upstream's order, and two of them are other services': MASTER (MODULATION's) and SONG (PLAY's).
// LIBRARY has the order (library/pages.cpp): it says where such a page stands, and a LEFT or RIGHT that the page has no use for
// goes to LIBRARY, which opens the next one and closes this.
//
//   to LIBRARY    'K' 'S' code, on            the page `code` (page_codes.h) is among the pages now (upstream's `shown`), or not any more
//                 'K' 'R' code, right         LEFT (0) or RIGHT (1) on that page
//                 'K' 'N' track, here         PLAY: a key of a keyboard was played, for that track: 1 PLAY sounds it, 0 the Rytm
//                 'K' 'I' 12 numbers          PLAY: the instances of each track that a held note sounds on, for STATUS
//   from LIBRARY  'P' 'R' 0, page, n          the page's place among n, for the title bar's dots
//                 'P' 'R' 1                   it is to open: a neighbour's LEFT or RIGHT
//                 'P' 'R' 2                   it is to close: its neighbour is open
//                 'P' 'I'                     PLAY: 'K' 'I' is wanted
//
// Each is said once, as it changes, and again to a new LIBRARY.
#pragma once
#include <stdint.h>

#include "exb.h"
#include "requests.h"

namespace library_link {
enum : uint8_t { kPlace, kOpen, kClose };

class Link {
 public:
  void begin(uint8_t code) { *this = Link{}, code_ = code, grants(); }
  void grants() {                            // EXB_EV_GRANT too: LIBRARY may be there now, or another
    int first, count;
    const int now = exb_part(req::kLibrary, -1, &first, &count) == 0 ? first : -1;
    if (now != inst_) inst_ = now, owes_shown_ = true, owes_key_ = track_ >= 0;
  }
  void shown(bool on) {
    if (on != on_) on_ = on, owes_shown_ = true;
  }
  void key(int track, bool here) {
    if (track == track_ && here == here_) return;
    track_ = (int8_t)track, here_ = here, owes_key_ = true;
  }
  void turn(int dir) const {
    const uint8_t m[4] = {'K', 'R', code_, (uint8_t)(dir > 0)};
    send(m, sizeof m);
  }
  void step() {
    if (inst_ < 0) return;
    const uint8_t s[4] = {'K', 'S', code_, on_}, k[4] = {'K', 'N', (uint8_t)track_, here_};
    if (owes_shown_ && send(s, sizeof s)) owes_shown_ = false;
    if (owes_key_ && send(k, sizeof k)) owes_key_ = false;
  }
  bool owes() const { return inst_ >= 0 && (owes_shown_ || owes_key_); }
  bool is(int who) const { return inst_ >= 0 && who == inst_; }
  bool send(const uint8_t* m, uint32_t n) const { return inst_ >= 0 && exb_send(inst_, EXB_EV_MSG, 0, 0, m, n, 0) >= 0; }

 private:
  int inst_ = -1;
  uint8_t code_ = 0;
  bool on_ = false, owes_shown_ = false, here_ = false, owes_key_ = false;
  int8_t track_ = -1;
};
}  // namespace library_link
