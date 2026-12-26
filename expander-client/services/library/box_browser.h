// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/box_browser.h - the card in the Rytm's own sample browser (port plan WP5.3): what the folder SIDECAR in
// GLOBAL > SETTINGS > SAMPLES shows, and what LOAD TO PROJ there does. The Rytm's half is the client mod's (box/browse.c).
// Replaces sidecar-firmware ace19d7 core/pool/pool.cpp's list_folder, send_listing and pool_add (messages 0D, 0E and 0F).
//
//   shown   /shared/Samples, before its own folders JUNO and DX7 with the card's presets (preset_index.h) while it has any. In
//           a folder its folders, then its samples, each by name, 512 entries at most, as upstream. Not the built-in FACTORY
//           and ROM: PAT has those without a load.
//   from    the card's index (index.h), a bite a step: no folder is read from the card. While that is being read, a question waits.
//   loaded  a sample into the first free row of SAMPLES bank A, a preset into the project's list. One a step, once the lists are in.
//
// Messages, from and to the mod (little endian; text as it is):
//   'P' 'D' u16 folder, u32 sum, u32 key        what is in this folder, 0 the first one? sum: what the asker has of it, 0 nothing.
//                                               key: the folder's, 0 not known. The last question counts
//   -> 'P' 'D' u16 folder, u32 sum, u16 total, u16 parent, u16 first, u32 the parent's key, then entries: u16 id, u16 check,
//      u32 size (a folder's: its key), its name's length, its name. Pieces in order until `total` entries went; total 0xFFFF:
//      the asker has it already. parent 0xFFFF: none. id: bit 15 a folder, the rest its number, 1..1022; a file's place in the
//      index, or a preset's row
//   'P' 'L' u16 folder, u16 id, u16 check       LOAD TO PROJ on that entry. check: so that an old listing loads no other file
//
// Numbers are one instance's, keys (card::key_of the path) are every instance's: a browser that stood in a folder when the Pi
// started again asks with the old number and the key, and gets the same folder under that number. A folder that is not on the
// card any more is answered as the first one, with no parent.
#pragma once
#include "index.h"
#include "pools.h"
#include "presets.h"

namespace box_browser {

constexpr int kMost = 512, kName = 24, kNumbers = 1023;   // numbers: core-ar2 takes folders 0..1022
constexpr int kLoads = 256, kPiece = 400;
constexpr uint16_t kFolder = 0x8000, kNo = 0xFFFF;

struct Entry {
  uint16_t id, check;
  uint32_t size;
  char name[kName];                    // as it is shown: printable, no ".wav"
};
struct Browser {
  void init(card::Index* i, pools::Pools* l, presets::Presets* p);
  bool msg(uint16_t who, const uint8_t* d, uint32_t n);
  void step(uint64_t now, bool playing);
  uint32_t due(uint64_t now) const;    // microseconds until step() has work, ~0u: with its next event

 private:
  enum State : uint8_t { kIdle, kWait, kMake, kSend };
  struct Load { uint16_t folder, id, check; };
  card::Index* idx;
  pools::Pools* lists;
  presets::Presets* pre;
  char path[kNumbers][card::kPath];    // a folder's number is its place here, kept while this instance runs; [0] /shared/Samples
  State st;
  uint16_t folder, parent;             // the one asked for
  uint32_t has, sum;                   // the asker's sum, this one's
  uint32_t key, up_key;                // the asker's for the folder, the parent's
  uint32_t gen;                        // the index's as this listing began
  int looked, n, sent;
  uint64_t send_at;
  uint16_t found[kMost];               // while it is made: as lists_page.cpp's
  Entry e[kMost];
  Load load[kLoads];
  int n_loads, at_load;
  bool reading;                        // the preset being loaded is read from the card
  uint64_t load_at;                    // not before: the presets were busy

  bool settled() const;
  int number(const char* path);        // -1: no number left
  int preset_folder(const char* path) const;
  uint16_t up(const char* path);
  void find();
  void make();
  void put(uint16_t x);
  const char* path_of(uint16_t x) const { return x & kFolder ? idx->folder[x & ~kFolder] : idx->f[x].path; }
  void add(uint16_t id, uint16_t check, uint32_t size, const char* name, bool wav);
  void add_folder(const char* path, const char* name);
  void preset_list(int f);
  void made();
  void send(uint64_t now);
  bool can_load() const { return n_loads && idx->whole && pre->card.ready && lists->ready() && pre->lists.ready(); }
  void load_one(uint64_t now, bool playing);
};

}  // namespace box_browser
