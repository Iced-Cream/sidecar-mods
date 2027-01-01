// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/user_presets.h - the presets of the plugins in the user slots: the card's folders /shared/PRESETS/<plugin id>/.
// Replaces the scans, the reads and "um=save" of sidecar-firmware ace19d7 core/user/um.cpp; the list's rules and the generic files are
// read by upstream's own rmp_presets.cpp. What a voice does with a preset is the plugin service's (plugins/shim/presets.h).
//
//   <name>.txt           a generic one: a line "P<n> <value>" a knob. A voice has the values of all of them, so a PRE that is p-locked
//                        plays on its trig with no question back (0.5.3's voice reads the file, and plays without it after 2 ms)
//   <name>.<preset_ext>  a native one, for the plugin's own load_entry, 4 KB at most: read when a voice wants it
//
// Between a voice and here, numbers as bytes:
//   'R' 'I'                           to here: what list does my plugin have (until it is told, and after 'S' 'N')
//   'R' 'I' rev, n, n times: kind, 16 values (255: not in the file)     the list, rev 1..255; again when it changed
//   'R' 'L' which, rev, entry         to here: a native entry's bytes. which: 0 the sound's preset, 1 a p-locked one
//   'R' 'N' which, rev, entry, ok     its bytes follow as 'R' 'P' messages (ok 1), or can't be read (0)
//   'R' 'W' entry, all, u16 knobs, their values     to here: the sound's preset was loaded: the Rytm's knobs follow
//   'R' 'S'                           what would a preset of what you play be -> 'R' 'V' 16 values, 255: not in it
//   'R' 'H' pre                       from the mod: what the sound's own preset knob is (a voice's PRE may be a step's)
// To the mod and from it, and with Play, whose FILL page has the names too (../play/user_slots.cpp):
//   'U' 'Q' slot, from                to here: the names -> 'U' 'F'
//   'U' 'F' slot, rev, all, from, n, n names (a length, its bytes)      n 0: the list is another
//   'U' 'W' track, slot, entry, all, n, n times: knob, value
#pragma once
#include "user_slots.h"

#include "../../upstream/teensy/libraries/RytmPlugins/src/rmp_presets.h"

namespace user {

struct Presets {
  enum { kVoices = 48, kLoads = 16, kAskNames = 4, kMost = RMP_PRESETS_MAX, kFile = 4096, kPiece = 2048, kNamesAnswer = 8 };
  const Slots* slots;

  void init(const Slots* s);
  void start() { card = true; }                    // the card's shared folder is there
  void changed(const char* path, uint64_t now);    // a file or folder came, went or moved
  void hello();                                    // another project: the voices are others
  bool msg(uint16_t who, const uint8_t* d, uint32_t n);
  bool done(const struct exb_event& e);
  void step(uint64_t now);
  uint32_t due(uint64_t now) const;
  int command(const char* line, uint64_t now, txt::Out* o);   // "um=presets", "um=save:<1..5>:<name>": 0 neither, 1 done, -1 refused

 private:
  struct List {                                    // a plugin's: those of the slots, and one being left
    char id[kId], ext[8];
    bool on, todo;                                 // todo: its folder is to be read
    uint8_t rev, n;                                // rev 0: not read yet
    uint32_t print;
    rmp_preset_index ix;
    uint8_t what[kMost][17];                       // kind, 16 values
  };
  struct Voice { uint16_t inst; uint8_t track, list; bool on, tell; };
  struct Load { uint16_t inst; uint8_t which, rev, entry, list; };
  struct Ask { uint8_t slot, from; uint16_t who; };
  enum St : uint8_t { kIdle, kFolder, kEntry, kText, kLoadEntry, kLoadText, kLoadSend, kSave };
  static constexpr int kLists = kU + 1;

  List l[kLists];
  Voice v[kVoices];
  Load load[kLoads];
  Ask ask[kAskNames];
  int n_loads, n_asks;
  rmp_preset_names nm;                             // of the list read last
  bool card, got;
  uint8_t st, at_list, news, play_news;            // news: the slots whose mod, Play is to hear that the list is another
  int job, code, len, entry, sent, pages, here;    // pages: how much of page is the folder being read; here: the entry in it
  uint32_t from, print;
  uint64_t retry_at, scan_at, checked;
  struct exb_file page[16];
  uint8_t buf[6 + kFile];
  char path[160];
  struct Save { bool on; uint8_t list, slot; uint64_t until; char name[RMP_PRESET_NAME], text[16 * 8]; int n; } save;

  int list_of(const char* id) const;
  int voice(uint16_t who);
  int slot_list(int s) const;
  bool ran(int h, int s, uint64_t now);
  void folder_of(const List& x, txt::Out* o) const;
  void scan_step(uint64_t now);
  void load_step(uint64_t now);
  void scanned();
  void tell();
};

}  // namespace user
