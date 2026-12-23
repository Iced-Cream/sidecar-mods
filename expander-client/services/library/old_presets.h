// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/old_presets.h - a project's JUNO and 6-OP FM lists from Sidecar 0.5.3, taken over once into its records
// (port plan WP5.2). 0.5.3 has them as files, /.rytm/juno/<key>.txt and /.rytm/fm/<key>.txt, which EXB_JOB_ADOPT moved to
// "shared/rytm" in the mod's own folder (D10, decided 2026-12-22). When, and which key: as the pool lists (old_lists.h).
//
//   JUNO   a line a row: 36 hex digits, a tab, the name; an empty line, or one that is no patch, is an empty row
//   FM     32 hex digits (its bank's MD5), a tab, the voice 0..31, a tab, the name, and since 0.4.0 a tab and the voice's 256
// Read as juno_lib.h's and dx7_lib.h's read_list do: a character past the line's most is dropped, not the line.
#pragma once
#include "exb.h"
#include "old_text.h"
#include "preset_lists.h"

namespace old {

constexpr int kPresetLine = 344, kJunoLine = 96;   // with the end (upstream's buffers)
void preset_line(int kind, const char* s, presets::Row* r);   // what a line says; r->used false: an empty row
void preset_row(presets::Lists* l, int kind, const char* s);   // ... into the list's next row (there is one)

struct Presets {
  enum St : uint8_t { kIdle = 0, kWait, kIndex, kFile };
  presets::Lists* l;
  const int* adopt;                            // the job that moves the card's folders: not before it is over
  uint8_t st;
  bool prev, eof, parsing, asked;              // asked: the key was given ("pool=import:")
  int job, kind, tries, found, taken;
  uint64_t retry_at;
  uint32_t pos;
  int at, len, n;                              // of buf; of the line
  char key[kKey], name[kKey], several[80];
  char text[kPresetLine + 56];
  char buf[4096];

  void init(presets::Lists* lists, const int* adopt_job);
  void start();                                // the lists wait for it (Lists::importing)
  bool start(const char* k);                   // "pool=import:<key>": false: nothing to take
  void stop();                                 // another project
  bool done(const struct exb_event& e);
  void step(uint64_t now);
  uint32_t due(uint64_t now) const;

 private:
  bool wants(int k) const { return !l->l[k].own; }
  void open(int s, int k);
  void read(uint64_t now);
  void line();
  void next();
  void end();
};

}  // namespace old
