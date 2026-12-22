// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/slicefile.h - CHOP's slice maps as text, read and written a bite a step, and the edits upstream does in
// one go over a whole sample. All of it is upstream's own code (../../upstream/core/chop/slicemap.cpp and the field table at
// the top of chop.cpp, both unchanged), called on pieces: ../../tests/library/slices_check.cpp checks that the pieces give
// what the whole gives.
#pragma once
#include <stdint.h>

#include "../../upstream/core/chop/chop.h"

namespace slicefile {

using core::chop::Map;
constexpr int kText = 65536;               // a file at most (upstream's kMapText), one byte less with its end
constexpr int kParse = 1024;               // upstream's reader's state

// A map's v2 text, a few slices a step
struct Save {
  Map one;                                 // the map with one slice, which upstream's write() is asked for
  int k, n;
  void start(const Map& m);
  // 1: more, 0: whole, `n` bytes and an end in `out` (kText + 1), -1: it does not fit
  int step(const Map& m, char* out);
};

// fmt::load("slicemap") and read(): a v2 text, or the sampler's v1 upgraded
struct Load {
  uint8_t st;
  bool upgraded;                           // it was a v1
  bool again;                              // upstream refuses it: see retry()
  int version;
  const char* text;
  uint32_t len, at;
  char* up;
  Map* m;
  char dir[core::chop::kPathLen];
  char why[64];
  Save save;
  alignas(8) uint8_t mem[kParse];
  // `text` (n bytes) into m. `folder`: the file's, for a v1's paths. `scratch`: kText + 1 bytes
  void start(const char* t, uint32_t n, const char* folder, Map* map, char* scratch);
  int step();                              // 1: more, 0: read, -1: not a map this reads (`why`)
 private:
  bool open(const char* t, uint32_t n, const char* folder);
  int more();
  bool retry();
  int bad(const char* w);
};

// The sample's hash and path as a map's head says them (its first bytes will do): 2 a hash, 1 only a path, 0 neither
int head(const char* text, uint32_t n, uint8_t sha[32], char* path, int cap);

uint32_t reach(uint32_t rate);             // GRID's zero-crossing snap
void grid_points(uint32_t frames, int* n, uint32_t at[core::chop::kMaxSlices]);   // where GRID n cuts, before the snap
void grid(Map* m, int n, const uint32_t* at);   // GRID from the points as snapped

// Frames w0.. of a sample as upstream's functions take a whole one: only those may be read
inline const int16_t* whole(const int16_t* window, uint32_t w0, int ch) {
  return reinterpret_cast<const int16_t*>(reinterpret_cast<uintptr_t>(window) - (uintptr_t)w0 * (uintptr_t)ch * sizeof(int16_t));
}

}  // namespace slicefile
