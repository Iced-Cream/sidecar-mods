// SPDX-License-Identifier: GPL-3.0-or-later
// fx/amp.h for the effect services: the two calls upstream's fx/insert.h makes on core/fx/amp.h (sidecar-firmware
// ace19d7), which this file replaces (first on the include path). fx/amp_svc.cpp has them: AMP itself in the services built
// with it, the dry signal in the others.
#pragma once

namespace core {
namespace amp {

void fresh(int c, int s);
void run(int c, int s, const float* p, const float* x, const float* r, float* y0, float* y1, int m);

}  // namespace amp
}  // namespace core
