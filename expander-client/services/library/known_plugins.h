// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/known_plugins.h - the plugins that were installed on this card for Sidecar's user slots (port plan D7,
// WP5.2). A plugin is a service in the card's library (/Expander/library/<sha256>.exb), which the web page puts there; a
// service cannot look into that folder and the file does not say its plugin's id, so the page says what it installed
// ("um=add") and a note of it is kept: shared/plugins/<sha256's first 32 digits>.txt in the mod's own folder, a file each, so
// that the Libraries of two boxes on one Expander do not write over each other's.
//
//   #sidecar plugin 1
//   <id> TAB <a.b.c> TAB <compatible from a.b.c> TAB machine|effect TAB <sha256> TAB <the file's version> TAB <its size>
//        TAB <its label> TAB <name>
#pragma once
#include "exb.h"
#include "text.h"

#include "../../upstream/teensy/libraries/RytmPlugins/src/rmp_resolve.h"

namespace user {

constexpr int kKnown = 64, kId = 32, kName = 11, kLabel = 17, kNote = 400;
struct Plugin {
  char id[kId], name[kName], label[kLabel];   // label: the .exb's own name, which an OFFER gives with the hash
  uint32_t version, compat, size;             // versions a << 16 | b << 8 | c; compat: the oldest a project may ask for
  uint16_t exb;                               // the .exb's version
  uint8_t sha[32];
  bool effect;                                // for UFX1..UFX4, else for U1..U5
  bool older;                                 // a newer one of this id is known too: only for a project that names it exactly
  bool put;                                   // its note is to be written
};
bool version_of(const char** p, uint32_t* v);              // "a.b.c", each to 255; *p after it
void version_text(txt::Out* o, uint32_t v);
bool plugin_of(const char* line, Plugin* p);                // a note's line (with nothing after it), or "um=add"'s
void plugin_text(txt::Out* o, const Plugin& p);

struct Known {
  Plugin p[kKnown];
  int n;
  bool read;                                  // the card's notes were, once
  uint32_t gen;                               // another number when the list is another

  void init();
  void scan() { again = true; }               // the card's folder is there, or is to be read again
  bool scanning() const { return again || st == kList || st == kRead; }
  // Only once `read`. add: 0 done, 1 it was there, -1 no room; one of the same id and version is replaced
  int add(const Plugin& x);
  bool remove(const uint8_t* sha);
  // What a slot that wants this plays: that version, else the newest if it may stand in for it (upstream's find_ver and
  // job_begin). -1 none
  int find(const char* id, uint32_t version, bool effect) const;
  int newest(const char* id, bool effect) const;

  bool done(const struct exb_event& e);
  void step(uint64_t now);
  uint32_t due(uint64_t now) const;

 private:
  enum St : uint8_t { kIdle = 0, kList, kRead, kWrite, kDelete };
  void changed();
  bool ran(int h, int s, uint64_t now);
  void taken();
  void over();
  Plugin work[kKnown];
  int n_work;
  uint8_t gone[8][32];                        // the notes to delete
  int n_gone;
  bool again, more, full;
  uint8_t st;
  int job, code, len, at, tries;              // at: of page or, writing, of p
  uint64_t retry_at;
  uint32_t from;
  struct exb_file page[16];
  int n_page;
  char note[kNote + 32];
};

}  // namespace user
