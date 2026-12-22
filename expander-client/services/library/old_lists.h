// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/old_lists.h - the pool lists a project has from Sidecar 0.5.3, taken over once into its records (port
// plan WP5.2). 0.5.3 keeps them as files in /.rytm/projects/<key>/ (old_text.h); EXB_JOB_ADOPT moved those to
// "shared/rytm" in the mod's own folder (D10, decided 2026-12-22).
//
//   when     a project's records are in and one of its lists is not its own yet (it has the template): before the lists
//            are ready, so no voice hears the template first. The files are only read; they stay as they are.
//   which    the key that projects.txt has for the project's name. A name that several projects had says nothing: none is
//            taken, and the log names the keys for "pool=import:<key>", which takes one into the lists that are still the
//            template. A name that is not there is the key itself, as before 0.5.3 knew the Rytm's slots.
//   refused  as 0.5.3: a damaged list or a newer one locks its list, with nothing written.
//   left out rows whose path is over the runtime's 120 characters with "/shared", and a used set that is damaged.
//   samples  of an instrument: their contents go to where instruments.h keeps them, so one that moved is found.
#pragma once
#include "exb.h"
#include "old_text.h"

namespace old {

constexpr int kPiece = 32768, kLines = 8;      // bytes read at a time; lines taken in a step
constexpr int kMembers = 512, kMember = 40;    // instruments.h's

struct Lists {
  enum St : uint8_t { kIdle = 0, kWait, kIndex, kFolder, kFile, kUsed };   // kFolder: is there one of the key
  pools::Pools* l;
  const int* adopt;                            // the job that moves the card's folders: not before it is over
  uint8_t st;
  bool prev, first, eof, parsing;              // parsing: buf has text, no job is under way for it
  int job, list, tries;
  uint64_t retry_at;
  uint32_t pos;                                // the file's byte at buf[0]
  int at, len;
  List text;
  int left_out, taken;
  int inst, members;                           // the instrument whose samples come, -1 none
  bool has_key;
  bool asked;                                  // the key was given ("pool=import:")
  int keep_job;
  char key[kKey], name[kKey];
  char several[80];
  int found;
  uint8_t sfz[32];
  struct exb_file entry;
  uint8_t member[4 + kMembers * kMember];
  char buf[kPiece + 1];

  void init(pools::Pools* lists, const int* adopt_job);
  bool start();                                // the lists' records are in: true, they wait for this
  bool start(const char* k);                   // "pool=import:<key>"
  void stop();                                 // another project
  bool done(const struct exb_event& e);
  void step(uint64_t now);
  uint32_t due(uint64_t now) const;            // as pools::Pools::due
  bool busy() const { return st != kIdle; }

 private:
  bool wants(int i) const { return !l->l[i].own; }
  void open(int s, int i);
  void read(uint64_t now);
  void next();
  void line(const char* s);
  void refuse(const char* why);
  void row(const Line& o);
  void keep();
  void end();
};

}  // namespace old
