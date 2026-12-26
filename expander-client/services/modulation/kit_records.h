// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/kit_records.h - what Modulation keeps of a kit, as the bytes of its records: the kit's (scope 3) or,
// for a kit that has none, the project's (scope 0). Modulation reads and writes them as they are played and edited; Library
// takes them into a project bundle and out of one (../library/kit_texts.h).
#pragma once
#include <string.h>

#include "lfo.h"
#include "scene.h"
#include "xy.h"

namespace modsvc {

constexpr int KEY_LFO = 0x20, KEY_SCENE = 0x21, KEY_XY = 0x22;   // 0x23: the effects' (chains.h)
constexpr uint8_t kLfoVersion = 1, kSceneVersion = 1, kXyVersion = 1;

struct SceneRec {                               // KEY_SCENE: this, then the scenes' locks one after another
  uint8_t version;
  int8_t a, b, sel;
  uint16_t fader;
  uint8_t n[kScenes];
};
static_assert(sizeof(SceneRec) == 18, "the record's layout");
constexpr int kLfoBytes = 4 + (int)sizeof(LfoSet) * kLfos, kXyBytes = 4 + (int)sizeof(Pad::s);
constexpr int kSceneBytes = (int)sizeof(SceneRec) + kScenes * kLocks * (int)sizeof(Lock);

// Each put_ gives the record's length; each take_ is false for a record it cannot read, whose version is above the
// constant when a newer Sidecar wrote it
inline int put_lfos(const LfoSet set[kLfos], uint8_t* rec) {
  rec[0] = kLfoVersion, rec[1] = rec[2] = rec[3] = 0;
  memcpy(rec + 4, set, sizeof(LfoSet) * kLfos);
  return kLfoBytes;
}
inline bool take_lfos(const uint8_t* rec, int n, LfoSet set[kLfos]) {
  if (n != kLfoBytes || rec[0] > kLfoVersion) return false;
  for (int i = 0; i < kLfos; ++i) memcpy(&set[i], rec + 4 + i * sizeof(LfoSet), sizeof(LfoSet)), Lfos::sanitize(&set[i]);
  return true;
}
inline int put_scenes(const Scenes& sc, uint8_t* rec) {
  SceneRec h = {kSceneVersion, (int8_t)sc.a, (int8_t)sc.b, (int8_t)sc.sel, (uint16_t)sc.fader, {}};
  int p = sizeof h;
  for (int i = 0; i < kScenes; ++i)
    h.n[i] = sc.s[i].n, memcpy(rec + p, sc.s[i].l, sc.s[i].n * sizeof(Lock)), p += sc.s[i].n * (int)sizeof(Lock);
  memcpy(rec, &h, sizeof h);
  return p;
}
// into cleared scenes; where the fader stood is the caller's to set
inline bool take_scenes(const uint8_t* rec, int n, Scenes* sc, int* fader) {
  SceneRec h;
  if (n < (int)sizeof h || rec[0] > kSceneVersion) return false;
  memcpy(&h, rec, sizeof h);
  int p = sizeof h;
  for (int i = 0; i < kScenes; ++i)
    for (int k = 0; k < h.n[i] && p + (int)sizeof(Lock) <= n; ++k, p += sizeof(Lock)) {
      Lock l;
      memcpy(&l, rec + p, sizeof l);
      sc->lock(i, l.t, l.v);
    }
  sc->set_ab(h.a, h.b), sc->select(h.sel);
  *fader = h.fader;
  return true;
}
inline int put_pad(const Slot s[kAxes][kSlots], bool hold, uint8_t* rec) {
  rec[0] = kXyVersion, rec[1] = hold, rec[2] = rec[3] = 0;
  memcpy(rec + 4, s, sizeof(Pad::s));
  return kXyBytes;
}
inline bool take_pad(const uint8_t* rec, int n, Slot s[kAxes][kSlots], bool* hold) {
  if (n != kXyBytes || rec[0] > kXyVersion) return false;
  *hold = rec[1] == 1;
  memcpy(s, rec + 4, sizeof(Pad::s));
  for (int a = 0; a < kAxes; ++a)
    for (int i = 0; i < kSlots; ++i)
      if (!Pad::target_ok(s[a][i].t) || s[a][i].depth < -100 || s[a][i].depth > 100) s[a][i] = Slot{};
  return true;
}

}  // namespace modsvc
