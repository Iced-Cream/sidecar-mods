// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/outside.h - the settings of the sound from beside the Rytm: a computer on USB-C and the Analog Four. The client
// mod makes the routes (../../box/outside.c); this has what the user says of them, from the web page and the touchscreen, and what
// the mod says of the port. In place of `mac=` of sidecar-firmware ace19d7 pi/engine/sidecar_gadget.cpp and of a4=, a4ch= and
// a4att= in its cmdline.txt (ob_follow.cpp, a4_in.cpp).
//
//   mac=on|off    the computer's OUT plays into the Rytm. On at each start, as in 0.5.3; what the computer records never stops
//   a4=on|off     the Analog Four plays into the Rytm's PRE pair. Off until it is said; kept for the box, in every project
//   a4ch=N        the left channel of its pair, 0..6 of the eight it streams: MAIN L R, tracks 1 to 4, INPUT L R
//   a4att=N       dB down, 0..60: 6 until it is said
//
//   from the mod: 'S' 'R' port             a Port, at its start and when it changes; answered with
//   to the mod:   'S' 'R' on ch gain(14)   on: 1 the computer's OUT, 2 the Analog Four; also after each change here
#pragma once
#include "text.h"

namespace outside {

enum Port : uint8_t { kUnknown = 0, kNone, kThere };   // the runtime's port shows an audio device
constexpr int kA4Channels = 8, kMostDown = 60;

struct Outside {
  void init() { port = kUnknown, mac = true, a4 = false, ch = 0, att = 6, read = locked = dirty = tell = false; }
  bool msg(uint16_t who, const uint8_t* d, uint32_t n);
  int command(const char* line, txt::Out* o);   // 0 not one of them, 1 done, -1 refused; o: the words
  void step();
  uint32_t due() const { return tell && read ? 2000 : !read || dirty ? 100000 : ~0u; }   // us to the next step it wants
  bool take_changed() { const bool c = changed; return changed = false, c; }
  void json(txt::Out* o) const;                 // members of the page's status, each with a comma before it

  Port port;
  bool mac;

 private:
  void say(const char* what, txt::Out* o) const;
  bool a4;
  uint8_t ch, att;
  bool read, locked, dirty, tell, changed;      // locked: a newer Sidecar's record, which stays as it is
};

}  // namespace outside
