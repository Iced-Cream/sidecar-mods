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
}  // namespace chains
