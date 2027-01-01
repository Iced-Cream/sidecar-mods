// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/send_labels.cpp - the send FX's knob names and zones for chains.cpp, from upstream's own tables beside
// the effects (../../upstream/core/fx). A file of its own: upstream's send_fx.h and the pages' (shim/fx/send_fx.h) do not go
// together.
#include "../../upstream/core/fx/send_fx.h"

namespace chains {
const core::fx::KnobLabels* send_labels(int i) {   // CHORUS COMB SPACE RINGS CLOUD HALO, as ins::Type has them after kTypes
  using namespace core::fx;
  static const KnobLabels* const k[] = {&kChorusLabels, &kCombLabels, &kTapeLabels, &kRingsLabels, &kCloudSeedLabels, &kHaloLabels};
  return i >= 0 && i < 6 ? k[i] : nullptr;
}
// Knob k (0..3 = P2..P5) of the send FX TYPE `type` (fx::labels): "-" one it leaves unused or a TYPE that plays nothing, null a user slot's
const char* fx_label(int type, int k) {
  using namespace core::fx;
  const KnobLabels* l = nullptr;
  switch (type) {
    case kChorus: l = &kChorusLabels; break;
    case kComb: l = &kCombLabels; break;
    case kCrush: l = &kCrushLabels; break;
    case kRingMod: l = &kRingModLabels; break;
    case kHalo: l = &kHaloLabels; break;
    case kTape: l = &kTapeLabels; break;
    case kRings: l = &kRingsLabels; break;
    case kCloudSeed: l = &kCloudSeedLabels; break;
    case kStutter: l = &kStutterLabels; break;
    default: break;
  }
  if (type >= kFirstUser) return nullptr;
  return l && l->label[k & 3] && l->label[k & 3][0] ? l->label[k & 3] : "-";
}
}  // namespace chains
