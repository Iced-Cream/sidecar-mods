// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/takes.h - the recorder's takes on the card: the folders of /shared/Recordings, newest first, and the name
// the next one gets (upstream's rec_names.cpp). Replaces the listing in sidecar-firmware ace19d7 pi/engine/recorder.cpp's
// pick_name() and rec_play.cpp's scan().
//
// The Expander has no clock, so the card's times say nothing of a take's age: the date in its name does.
#pragma once
#include "../../upstream/core/rec/rec_names.h"
#include "exb.h"
#include "text.h"

namespace takes {

constexpr int kTakes = 1024, kName = 64, kPage = 32;
#define TAKES_FOLDER "/shared/Recordings"

// When a take was made, as FAT's date << 16 | time: its name's "_YYYY-MM-DD_HHMM", else the card's if that can be true
uint32_t made(const char* name, uint32_t time);

struct Takes {
  char name[kTakes][kName];
  uint32_t stamp[kTakes];
  uint16_t order[kTakes];                 // newest first
  int n;
  bool ready;                             // the folder was read
  bool full;                              // more than kTakes are there: a name could come twice
  bool failed;                            // it could not be read
  uint32_t gen;                           // counts the lists read

  void init();
  void scan() { again = true; }           // read it (again)
  void hold(bool on) { held = on; }       // not now: a take records
  void add(const char* take);             // one just made
  bool done(const struct exb_event& e);   // false: not its job
  void step();
  bool busy() const { return again || job > 0 || at < got; }
  bool work() const { return !held && job <= 0 && (again || at < got); }
  int find(const char* take) const;       // its place in the order, -1 none
  const char* at_place(int k) const { return name[order[k]]; }
  // The next take of this slug: with a clock `local` (seconds since 1970, the zone applied), 0 without
  void next(char* out, unsigned cap, const char* slug, uint32_t local) const;

 private:
  bool newer(int a, int b) const { return stamp[a] != stamp[b] ? stamp[a] > stamp[b] : strcmp_(name[a], name[b]) > 0; }
  static int strcmp_(const char* a, const char* b) {
    while (*a && *a == *b) ++a, ++b;
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
  }
  void put(const char* take, uint32_t t);
  bool again, held;
  int job, got, at;
  bool last;
  struct exb_file page[kPage];
};

}  // namespace takes
