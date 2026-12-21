// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/chord.h - the chord parameters P13..P16 (CHD INV SPR VOI) of the note machines GRANULAR and
// MULTISAMPLE: sidecar-firmware ace19d7 core/poly.cpp chord_of, pattern and expand, unchanged in what they give.
#pragma once
#include <stdint.h>

namespace chord {

constexpr int kChords = 16, kInvs = 4, kSprs = 3, kVoiMax = 6;
constexpr int kMaxNotes = 6;
constexpr float kHeadAtkMs = 3.0f, kHeadRelMs = 15.0f;   // the headroom gain's smoothing (poly.h)

struct Chord {
  int chd, inv, spr, voi;   // VOI 0: the chord's own note count
};
inline int idx(float p, int n) {   // (a value past the list, as the page's 64 of an old sound, reads as the first)
  int v = (int)p;
  return v >= 0 && v < n ? v : 0;
}
inline Chord of(const float* p) {
  return Chord{idx(p[12], kChords), idx(p[13], kInvs), idx(p[14], kSprs), idx(p[15], kVoiMax + 1)};
}
inline void sort_unique(int* t, int* m) {
  for (int i = 1; i < *m; ++i)
    for (int j = i; j > 0 && t[j - 1] > t[j]; --j) {
      int x = t[j];
      t[j] = t[j - 1], t[j - 1] = x;
    }
  int k = 0;
  for (int i = 0; i < *m; ++i)
    if (k == 0 || t[i] != t[k - 1]) t[k++] = t[i];
  *m = k;
}
// The notes of `root` with the chord, ascending, at most kMaxNotes; the count (those outside 0..127 left out)
inline int expand(int root, const Chord& c, uint8_t* out) {
  static const struct {
    uint8_t n;
    int8_t iv[5];
  } kDefs[kChords] = {   // OFF MAJ MIN SUS2 SUS4 7 MAJ7 MIN7 DIM AUG 6 MIN6 9 ADD9 MIN9 5
      {1, {0}},           {3, {0, 4, 7}},      {3, {0, 3, 7}},         {3, {0, 2, 7}},
      {3, {0, 5, 7}},     {4, {0, 4, 7, 10}},  {4, {0, 4, 7, 11}},     {4, {0, 3, 7, 10}},
      {3, {0, 3, 6}},     {3, {0, 4, 8}},      {4, {0, 4, 7, 9}},      {4, {0, 3, 7, 9}},
      {5, {0, 4, 7, 10, 14}}, {4, {0, 4, 7, 14}}, {5, {0, 3, 7, 10, 14}}, {2, {0, 7}},
  };
  int t[kMaxNotes + 2], m = 1;
  t[0] = 0;
  if (c.chd) {
    const int n = kDefs[c.chd].n;
    int b[5];
    for (int i = 0; i < n; ++i) b[i] = kDefs[c.chd].iv[i];
    for (int i = 0; i < c.inv % n; ++i) b[i] += 12;   // the lowest notes an octave up
    int nb = n;
    sort_unique(b, &nb);
    m = c.voi >= 1 ? c.voi : n;
    for (int k = 0; k < m; ++k) t[k] = b[k % n] + 12 * (k / n);
    sort_unique(t, &m);
    for (int k = 0; k < m; ++k) t[k] += 12 * ((k * (c.spr + 1)) / m);
    sort_unique(t, &m);
  }
  int k = 0;
  for (int i = 0; i < m; ++i) {
    int x = root + t[i];
    if (x >= 0 && x <= 127) out[k++] = (uint8_t)x;
  }
  return k;
}

// The poly voices' headroom: the gain 1 / sqrt(the notes' level sum) moves toward its target over a chunk
struct Head {
  float g = 1.0f;
  // the chunk's first gain in *g0, the step a sample in *dg
  void step(float level, int n, float* g0, float* dg) {
    const float atk = 1.0f - expf(-1000.0f * n / (48000.0f * kHeadAtkMs));
    const float rel = 1.0f - expf(-1000.0f * n / (48000.0f * kHeadRelMs));
    float target = level > 1.0f ? 1.0f / sqrtf(level) : 1.0f;
    float g1 = g + (target - g) * (target < g ? atk : rel);
    if (fabsf(g1 - target) < 1e-5f) g1 = target;
    *g0 = g, *dg = (g1 - g) / (float)n;
    g = g1;
  }
};

}  // namespace chord
