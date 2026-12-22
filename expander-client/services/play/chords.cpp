// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/chords.cpp - the pure part of upstream core/poly.cpp (sidecar-firmware ace19d7, lines 26 to 168),
// unchanged: the chord table, a chord's notes, the chord held notes make, the 28's bytes. The rest of poly.cpp is the
// note pool (the services' instances here, voice.cpp) and the pads (live.cpp).
#include "poly.h"

#include <string.h>

#include "platform.h"

namespace core {
namespace poly {

const char* const kChordNames[kChords] = {"OFF", "MAJ",  "MIN", "SUS2", "SUS4", "7",  "MAJ7", "MIN7",
                                          "DIM", "AUG",  "6",   "MIN6", "9",    "ADD9", "MIN9", "5"};
namespace {
struct Def {
  uint8_t n;
  int8_t iv[5];
};
const Def kDefs[kChords] = {
    {1, {0}},           {3, {0, 4, 7}},      {3, {0, 3, 7}},         {3, {0, 2, 7}},
    {3, {0, 5, 7}},     {4, {0, 4, 7, 10}},  {4, {0, 4, 7, 11}},     {4, {0, 3, 7, 10}},
    {3, {0, 3, 6}},     {3, {0, 4, 8}},      {4, {0, 4, 7, 9}},      {4, {0, 3, 7, 9}},
    {5, {0, 4, 7, 10, 14}}, {4, {0, 4, 7, 14}}, {5, {0, 3, 7, 10, 14}}, {2, {0, 7}},
};

CORE_COLD int idx(float p, int n) {
  int v = (int)p;
  return v >= 0 && v < n ? v : 0;
}
CORE_COLD void sort_unique(int* t, int* m) {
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
// The chord's notes from 0 (may be outside 0..127 once a root is added), ascending, distinct; the count.
CORE_COLD int pattern(const Chord& c, int* t) {
  const Def& d = kDefs[c.chd >= 0 && c.chd < kChords ? c.chd : 0];
  int n = d.n;
  if (c.chd == 0) {
    t[0] = 0;
    return 1;
  }
  int b[5];
  for (int i = 0; i < n; ++i) b[i] = d.iv[i];
  int inv = c.inv % n;   // the lowest inv notes an octave up
  for (int i = 0; i < inv; ++i) b[i] += 12;
  int nb = n;
  sort_unique(b, &nb);
  int m = c.voi >= 1 && c.voi <= kVoiMax ? c.voi : n;
  for (int k = 0; k < m; ++k) t[k] = b[k % n] + 12 * (k / n);
  sort_unique(t, &m);
  for (int k = 0; k < m; ++k) t[k] += 12 * ((k * (c.spr + 1)) / m);
  sort_unique(t, &m);
  return m;
}
}  // namespace

CORE_COLD Chord chord_of(const float* p) {
  Chord c;
  c.chd = idx(p[12], kChords);
  c.inv = idx(p[13], kInvs);
  c.spr = idx(p[14], kSprs);
  c.voi = idx(p[15], kVoiMax + 1);
  return c;
}

CORE_COLD int expand(int root, const Chord& c, uint8_t* out) {
  int t[kMaxNotes + 2];
  int m = pattern(c, t), k = 0;
  for (int i = 0; i < m; ++i) {
    int x = root + t[i];
    if (x >= 0 && x <= 127) out[k++] = (uint8_t)x;
  }
  return k;
}

CORE_COLD Detected detect(const uint8_t* notes, int n) {
  int s[16];
  int m = 0;
  for (int i = 0; i < n && m < 16; ++i) s[m++] = notes[i];
  sort_unique(s, &m);
  if (m > kMaxNotes) m = kMaxNotes;   // the lowest six
  Detected d = {m ? s[0] : 60, {0, 0, 0, 0}, true};
  if (m <= 1) return d;
  // exact: tiers of VOI (AUTO, then more notes than the chord, then fewer), then INV, SPR, the chord's number
  for (int tier = 0; tier < 3; ++tier)
    for (int inv = 0; inv < kInvs; ++inv)
      for (int spr = 0; spr < kSprs; ++spr)
        for (int chd = 1; chd < kChords; ++chd) {
          int size = kDefs[chd].n;
          if (inv >= size) continue;
          if ((tier == 0 && m != size) || (tier == 1 && m <= size) || (tier == 2 && m >= size)) continue;
          Chord c = {chd, inv, spr, tier == 0 ? 0 : m};
          int t[kMaxNotes + 2];
          if (pattern(c, t) != m) continue;
          int root = s[0] - t[0];
          bool same = root >= 0 && root <= 127;
          for (int i = 0; same && i < m; ++i) same = s[i] - root == t[i];
          if (same) return {root, c, true};
        }
  // nearest by pitch classes
  int have = 0;
  for (int i = 0; i < m; ++i) have |= 1 << (s[i] % 12);
  int best = -1, best_root = 0, bn = 0, bd = 1;
  for (int chd = 1; chd < kChords; ++chd)
    for (int r = 0; r < 12; ++r) {
      int pcs = 0;
      for (int i = 0; i < kDefs[chd].n; ++i) pcs |= 1 << ((r + kDefs[chd].iv[i]) % 12);
      int inter = __builtin_popcount(pcs & have), uni = __builtin_popcount(pcs | have);
      if (best < 0 || inter * bd > bn * uni) best = chd, best_root = r, bn = inter, bd = uni;
    }
  d.exact = false;
  if (best < 0 || 2 * bn <= bd) return d;   // nothing near: OFF on the lowest
  int bass = s[0], bpc = bass % 12, inv = 0, root = bass - ((bpc - best_root + 12) % 12);
  for (int i = 1; i < kDefs[best].n && i < kInvs; ++i)
    if ((best_root + kDefs[best].iv[i]) % 12 == bpc) inv = i, root = bass - kDefs[best].iv[i];
  int span = s[m - 1] - bass;
  d.root = root < 0 ? root + 12 : root;
  d.c = {best, inv, span < 12 ? 0 : span < 24 ? 1 : 2, m == kDefs[best].n ? 0 : m};
  return d;
}

CORE_COLD const char* value_text(int k, int v, char* buf, int cap) {
  switch (k) {
    case 0: return kChordNames[idx((float)v, kChords)];
    case 1: sniprintf(buf, cap, "INV%d", idx((float)v, kInvs)); return buf;
    case 2: sniprintf(buf, cap, "SPR%d", idx((float)v, kSprs)); return buf;
    default: {
      int n = idx((float)v, kVoiMax + 1);
      if (!n) return "AUTO";
      sniprintf(buf, cap, "%d", n);
      return buf;
    }
  }
}

CORE_COLD int sysex_chord_write(uint8_t* m, int track, int root, const Chord& c) {
  const uint8_t b[] = {0xF0, 0x7D, 0x52, 0x54, kChordCmd, kChordWrite, (uint8_t)(track & 0x7F), (uint8_t)(root & 0x7F),
                       (uint8_t)(c.chd & 0x7F), (uint8_t)(c.inv & 0x7F), (uint8_t)(c.spr & 0x7F), (uint8_t)(c.voi & 0x7F),
                       0xF7};
  memcpy(m, b, sizeof b);
  return (int)sizeof b;
}

}  // namespace poly
}  // namespace core
