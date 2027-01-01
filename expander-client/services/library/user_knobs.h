// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/user_knobs.h - what the knobs of the plugins in the user slots are, for the Rytm (box/knobs.c asks). Replaces the
// manifest messages 1A and 1B of sidecar-firmware ace19d7 core/user/um.cpp. A plugin's service has its manifest's knobs as text views
// (plugins/README.md, "The page"), so they are read from an instance that plays: the mod names one.
//
// An answer is some messages, sent in order as the link has room. A plugin of another id than the slot's (the instance is the one
// before) gets none but "not now"; the mod asks again.
#pragma once
#include "user_slots.h"

namespace user {

struct Knobs {
  enum { kKnobs = 16, kNames = 128, kNameChars = 7, kLists = 16, kAskers = 4 };
  const Slots* slots;

  void init(const Slots* s) { memset(static_cast<void*>(this), 0, sizeof *this), slots = s; }
  void stop() { n_jobs = 0; }                      // another project
  bool msg(uint16_t who, const uint8_t* d, uint32_t n);   // the mod's 'U' 'D', 'U' 'N', 'U' 'L'; false: another message
  void step(uint64_t now);
  uint32_t due(uint64_t now) const { return !n_jobs ? ~0u : again > now ? (uint32_t)(again - now) : 0; }

 private:
  struct Job { char what; uint8_t slot, t, d; uint16_t inst; int at, sub; };
  struct Types { int knob, dep, n_params, n_lists; uint8_t param[8], count[kLists]; };
  bool right(const Job& j) const;                  // the instance has the slot's plugin
  bool send(Job* j);                               // the next message; false: no room now. j->at < 0: that was all
  bool head(Job* j);
  bool knobs(Job* j);
  bool names(Job* j);
  bool labels(Job* j);
  bool effect(Job* j);
  bool list(Job* j, int knob, int view, int count, int place);   // 8 names of a list; j->sub counts
  static bool types(int inst, Types* t);

  Job jobs[kAskers];
  int n_jobs;
  uint64_t again;
};

}  // namespace user
