// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/preset_lists.h - the project's JUNO and 6-OP FM lists, which PAT picks from (port plan WP5.2). Replaces the
// lists of sidecar-firmware ace19d7 core/presets/juno_lib.h and dx7_lib.h: the same 127 rows, the same edits. With nothing
// listed PAT picks a built-in, the Juno-106's 128 factory patches or Plaits' 96 ROM voices.
//
//   kept     in the project's records, not in files on the card (D10): 0x140 JUNO's rows, 0x150 and 0x151 FM's before and from
//            row 64. An edit is written in the next steps. A record of a newer version, or a damaged one, locks its list: the
//            built-ins play and nothing is written over.
//   content  a row holds its preset's own bytes, so files that move or go change nothing. An FM row of before 0.4.0 has only
//            its bank's MD5: it takes its bytes when that bank is seen (preset_index.h).
#pragma once
#include "../common/preset_list.h"
#include "text.h"

namespace presets {

enum Kind : int { kJuno = 0, kFm = 1, kKinds = 2 };
constexpr int kName = 24, kFmName = 12;           // with the end
constexpr int kShown = 40;                        // a built-in JUNO patch has a longer name than a row holds
constexpr int kFactory = 128, kRom = 96, kBank = 32, kRomBanks = 3;
constexpr int kBankBytes = kBank * kFmBytes;
constexpr int bytes_of(int k) { return k == kJuno ? kJunoBytes : kFmBytes; }

struct Row {
  bool used, have;                                // have: its bytes are here (JUNO: always)
  uint8_t voice;                                  // FM: of its bank, 0..31
  char name[kName];
  uint8_t md5[16];                                // FM: of its bank's 4096 bytes
  uint8_t b[kFmBytes];
};
void voice_name(const uint8_t* ten, char out[kFmName]);   // a packed voice's bytes 118..127: printable, no spaces at its end
const uint8_t* rom_voice(int e);
void md5_of(const uint8_t* d, int n, uint8_t out[16]);

struct Lists {
  struct List {
    Row row[kRows];
    int n;                                        // rows up to the last that holds something; 0: the built-ins play
    uint32_t rev;                                 // another number at each change, never 0
    bool own;                                     // the project has a record of it
    uint8_t dirty, fails;                         // records to write, a bit each
    const char* locked;                           // why, null not
  };
  List l[kKinds];
  uint8_t rom_md5[kRomBanks][16];
  uint32_t changed;                               // a bit a list, since taken
  int load;                                       // the record to be read, kLoads: the import's turn, -1 ready
  bool wait;                                      // the records are not in: EXB_EV_PROJECT will say
  uint64_t retry_at;
  uint8_t buf[16384];

  void init();
  void reload();                                  // the project's records are others
  bool ready() const { return load < 0; }
  bool importing() const { return load == kLoads; }   // the records are read: a list that is not `own` may be a 0.5.3 one's
  void imported();                                // that is over
  void lock(int k, const char* why);
  void step(uint64_t now);
  uint32_t due(uint64_t now) const;               // microseconds until step() has work, ~0u none
  uint32_t take_changed() { const uint32_t c = changed; return changed = 0, c; }

  // The edits, upstream's; each is written. The row it went to, -1 no room
  int put_juno(const uint8_t* b, const char* name, bool* was);
  void set_juno(int s, const uint8_t* b, const char* name);
  int put_fm(const uint8_t* md5, int voice, const char* name, const uint8_t* b, int at, bool* was);
  int put_rom(int e, int at, bool* was);
  bool clear(int k, int s);
  bool rename(int k, int s, const char* name);
  bool swap(int k, int a, int b);
  void seed(int k);                               // the built-ins into an empty list, row = PAT
  int used(int k) const;

  // What PAT picks from
  int rows(int k) const { return l[k].n ? l[k].n : k == kJuno ? kFactory : kRom; }
  bool built_in(int k) const { return !l[k].n; }
  bool row_used(int k, int s) const { return s >= 0 && s < rows(k) && (built_in(k) || l[k].row[s].used); }
  void row_name(int k, int s, char out[kShown]) const;
  const uint8_t* pick(int pat, const char** name) const;   // JUNO's 18 bytes, upstream's juno_pick

  bool wants(const uint8_t md5[16]) const;        // an FM row waits for this bank
  void found(int s, const uint8_t* b);            // ... and here are its bytes
  void touch(int k);                              // it is another list now: written, and the voices are told
  void trim(int k);

  static constexpr int kLoads = 3;

 private:
  void read(int i, const uint8_t* d, int n);
  int write(int i);
};

}  // namespace presets
