// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/fxin.h - what AUDIO IN's two channels carry on their way to the Pi: the Rytm's inputs, or its delay and reverb
// return. The client mod swaps them (../../box/sendfx.c, "the FX return on AUDIO IN") and forgets it with each start and session;
// this has the user's choice, for the box, and says it again. In place of core::fxin of sidecar-firmware ace19d7
// core/host_link.cpp and its /.rytm/fxin.txt.
//
//   fxin=1|0      the FX return, or the inputs (at first)
//   fxin=?        ask the Rytm
//   fxin          what is chosen, and what the Rytm said last
//
//   from the mod: 'R' 'V' .. fx    the recorder's (recorder.h), which it gets too: at each start and when it changes
//                 27 on            the answer to a 26
//   to the mod:   26 0|1|2         the inputs, the FX return, which
#pragma once
#include "text.h"

namespace fxin {

struct FxIn {
  void init() { rytm = -1, want = read = locked = dirty = tell = ask = changed = false; }
  bool msg(uint16_t who, const uint8_t* d, uint32_t n);   // true: it was for nobody else
  int command(const char* line, txt::Out* o);   // 0 not its, 1 done, -1 refused; o: the words
  void step();
  uint32_t due() const { return (tell && read) || ask ? 2000 : !read || dirty ? 100000 : ~0u; }   // us to the next step it wants
  bool take_changed() { const bool c = changed; return changed = false, c; }
  void json(txt::Out* o) const;                 // a member of the page's status, with a comma before it

 private:
  void heard(int on);
  const char* state() const { return rytm < 0 ? "unknown" : rytm ? "on" : "off"; }
  int8_t rytm;                                  // what the Rytm said last, -1 nothing yet
  bool want, read, locked, dirty, tell, ask, changed;     // locked: a newer Sidecar's record, which stays as it is
};

}  // namespace fxin
