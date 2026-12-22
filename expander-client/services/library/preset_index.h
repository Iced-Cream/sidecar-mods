// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/preset_index.h - what the card's /shared/JUNO and /shared/DX7 offer: their folders, a bank as a folder of
// its presets, and the built-ins (FACTORY, ROM) as folders before them. Replaces sidecar-firmware ace19d7
// core/presets/preset_index.cpp's walk: the same folders in the same order with the same numbers, names and room.
//
//   JUNO    .syx files of Juno-106 patch dumps, F0 41 30|31 ch no 18 bytes F7: one is a patch, more are a bank. Their bytes are
//           kept here.
//   DX7     .syx files of a packed 32-voice bank, 4104 bytes, or 4096 without its frame. A voice is read when it is added.
//   walked  by the runtime's file jobs once an instance, and again two seconds after the last change there. Meanwhile it is
//           not ready. A step takes a bite of what a job gave.
#pragma once
#include "preset_lists.h"

namespace presets {

constexpr int kItemsOf[kKinds] = {3072, 5120}, kFoldersOf[kKinds] = {384, 384};   // each kind's share (upstream's)
constexpr uint32_t kTextOf[kKinds] = {176 * 1024, 80 * 1024};
constexpr int kFolders = kFoldersOf[0] + kFoldersOf[1], kItems = kItemsOf[0] + kItemsOf[1];
constexpr uint32_t kTextBytes = kTextOf[0] + kTextOf[1];
constexpr int kFilePatches = 160;                 // of one file, at most
constexpr int kSyxMost = 65536 + 512;             // of a JUNO file is read

// The patch messages of a file, a piece at a time (upstream's scan). Anything else in it is passed over
struct Scan {
  int n, len;                                     // len -1: outside a message
  uint8_t msg[24], code[kFilePatches], b[kFilePatches][kJunoBytes];   // code: the patch's number, 0x80 for a manual dump
  void start() { n = 0, len = -1; }
  void take(const uint8_t* d, int bytes);
};

struct CardIndex {
  enum Type : uint8_t { kHidden, kDir, kBuiltin, kFile, kPatch, kFactoryPatch, kRomVoice, kVoice };
  struct Item {
    uint32_t text;                                // its name (a file's: until it is read, its file name)
    uint32_t data;                                // kDir: its folder; kPatch: its bytes; a built-in's number; kVoice: 0..31
    uint8_t type;
  };
  struct Folder {
    uint32_t text, path, md5;                     // its path on the card without "/shared"; md5: a DX7 bank's
    uint16_t first, n, offset;                    // offset: of a DX7 bank's voices in its file
    int16_t up;
    uint8_t kind, depth, filled;
  };
  Item it[kItems];
  Folder f[kFolders];
  char text[kTextBytes];
  int ni, nf, ni_k[kKinds], nf_k[kKinds];
  uint32_t nt, nt_k[kKinds];
  bool full[kKinds];
  int k;                                          // the kind walked: whose share is taken
  uint32_t gen;                                   // another index
  bool ready, dirty, on;                          // on: init's walk was asked for
  uint64_t walk_at;                               // not before

  // The walk
  enum Phase : uint8_t { kIdle, kOpen, kMore, kList, kFiles, kReading, kScanning, kPack, kSort };
  uint8_t phase, tries;
  int at_f, at, job, got, code, page_at, scanned;
  int gap, sort_i, skip;
  uint32_t from;                                  // the folder's place the next page starts at
  uint64_t retry_at;
  struct exb_file page[32];
  Scan scan;
  uint8_t file[kSyxMost + 1];

  void init();
  void start(uint64_t now);                       // the card's folders are where they belong: the first walk
  void changed(const char* path, uint64_t now);   // a file or folder came, went or moved
  bool done(const struct exb_event& e);           // EXB_EV_DONE: false: not its job
  void step(uint64_t now, bool hold);             // hold: no new walk now
  uint32_t due(uint64_t now, bool hold) const;

  int count(int x) const { return x < 0 || x >= nf ? 0 : f[x].n; }
  const Item* item(int x, int r) const { return r < 0 || r >= count(x) ? nullptr : &it[f[x].first + r]; }
  const char* name(const Item& i) const { return text + i.text; }
  const uint8_t* bytes(const Item& i) const { return (const uint8_t*)text + i.data; }   // a kPatch's
  const uint8_t* md5(int x) const { return (const uint8_t*)text + f[x].md5; }
  bool path(int x, char out[121]) const;          // on the card; false: longer than the runtime takes
  int bank_of(const uint8_t md5[16]) const;       // the folder that is this bank, -1

 private:
  uint32_t put(const void* s, uint32_t n);
  uint32_t put(const char* s) { return put(s, (uint32_t)strlen(s) + 1); }
  int folder(const char* name, const char* path, int up, int kind);
  Item* add(Type t, uint32_t name, uint32_t data);
  void walk();
  void list_step();
  void item_step(uint64_t now);
  void ask(uint64_t now, int j, Phase then, Phase refused);
  void built_in(Item* x);
  void juno_file(Item* x);
  void dx7_file(Item* x);
  bool full_path(const Item& x, char out[121]) const;
  bool before(const Item& a, const Item& b) const;
  void pack();
  bool sort();
};

}  // namespace presets
