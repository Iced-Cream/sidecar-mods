// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/old_slots.h - a project's user slots from Sidecar 0.5.3, read once for its records (port plan WP5.2):
// slots/<key>.txt (the machines), slots/<key>.inf (where each came from) and fxslots/<key>.txt (the send effects), which
// EXB_JOB_ADOPT moved to "shared/rytm" in the mod's own folder (D10). When, and which key: as the pool lists (old_lists.h).
// Only the texts are read here; user_slots.cpp makes slots of them.
#pragma once
#include "exb.h"
#include "old_text.h"

namespace old {

struct Slots {
  enum What : uint8_t { kMap = 0, kInf, kFx, kTexts };
  static constexpr int kMost = 4096;           // a longer one is not read (upstream's kFxRaw)
  const int* adopt;                            // the job that moves the card's folders: not before it is over
  bool over;                                   // it ended: the texts are there until the next start
  int n[kTexts];                               // each text's length, -1 no such file, -2 it cannot be read
  bool several;                                // several 0.5.3 projects have the name: none was taken
  char key[kKey];
  char text[kTexts][kMost + 1];

  void init(const int* adopt_job);
  void start(const char* k);                   // null: the loaded project's, found by its name
  void stop();
  bool running() const { return st != kIdle; }
  bool done(const struct exb_event& e);
  void step(uint64_t now);
  uint32_t due(uint64_t now) const;

 private:
  enum St : uint8_t { kIdle = 0, kWait, kIndex, kFile };
  void line();
  void next();
  uint8_t st, what;
  bool prev, eof, parsing;
  int job, tries, at, len, m, found;           // at, len: of buf; m: of ln
  uint64_t retry_at;
  uint32_t pos;
  char name[kKey], names[80], ln[344], buf[4096];
};

}  // namespace old
