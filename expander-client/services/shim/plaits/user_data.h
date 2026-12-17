// SPDX-License-Identifier: GPL-3.0-or-later
// Plaits' user_data.h for the Sidecar machine services: upstream's (sidecar-firmware ace19d7,
// sim/plaits/shim/plaits/user_data.h) with the DX7 hand-over bank and its slot in the calling instance's context
// (services/common/svc.h) instead of one per render core. No stored user data, except a DX7 bank handed over for
// one reload: while fm_user_bank() points at 4096 bytes (32 packed voices), the six-op engine of the first ROM bank
// (engine 2) loads them instead of its ROM bank. fm_machine.h sets it around such a render and clears it again.
#ifndef PLAITS_USER_DATA_H_
#define PLAITS_USER_DATA_H_
#include <stddef.h>
#include <stdint.h>
#include "svc.h"
namespace plaits {

inline int fm_core() { return 0; }   // fm_machine.h's stage index: the service hands its own stage, one per instance

inline const uint8_t*& fm_user_bank() { return svc::cur()->fm_bank; }

// Bit 0: which of the six-op engine's first two patches the handed-over voice goes into; bit 1: unload every voice
// (upstream's comment, user_data.h)
inline int& fm_user_slot() { return svc::cur()->fm_slot; }

class UserData {
 public:
  enum { SIZE = 0x1000 };
  inline const uint8_t* ptr(int slot) const { return slot == 2 ? fm_user_bank() : NULL; }
  inline bool Save(uint8_t* rx_buffer, int slot) { (void)rx_buffer; (void)slot; return false; }
};

}  // namespace plaits
#define RYTM_FM_SINGLE_PATCH 1
#endif
