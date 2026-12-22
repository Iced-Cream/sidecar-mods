// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/shim/pool/pcache.h - upstream core/pool/pcache.h: FILL wants the samples it wrote in RAM at once. Here
// Library loads a row when a voice first has it; Entry::path is empty (lib/pools.h), so this is never reached.
#pragma once
namespace core {
namespace pcache {
inline int want(int, const char*, bool) { return 0; }
}
}  // namespace core
