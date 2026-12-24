// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/row_slots.h - a voice's side of the LIBRARY messages (library/library_svc.cpp's head has them), for the
// machines whose SRC or SMP is a row of Sidecar's SAMPLES pool (DSP SAMPLE, SAMPLER, GRANULAR, CHOP): which pool slot a
// row is in, as LIBRARY answered, what the voice tells it (the row it has, the slot it plays), and the row's frames.
// The voice says both when either changes and at each trig, and again until LIBRARY has answered for the row it has.
#pragma once
#include "sample_rows.h"
#include "svc.h"

namespace rows {

constexpr uint16_t kUntold = 0x3FFE;   // held_told: LIBRARY may not know

// SRC / SMP, a 14-bit word: its bank and row (upstream srclib::code_of): the row 1..kRows, 0 OFF
inline int row_of(float p) {
  if (!(p > 0)) return 0;
  int i = (int)p;
  if (i > 127) i = 127;
  int lo = (int)((p - (float)i) * 128.0f + 0.5f);
  int bank = lo > 127 ? 7 : lo >> 4;
  return i ? bank * 127 + i : 0;
}

struct Pcm {
  const int16_t* data;   // interleaved, a guard frame after the last; this process() call's only
  uint32_t frames;       // held: a very long sample's are its first 2^22
  float rate;
  int ch;
};

struct RowSlots {
  int sel;                          // the row the voice has
  bool ask;                         // LIBRARY is to be told it (again)
  int wait;                         // chunks until it is told again, 0: it has answered
  uint16_t held, held_told;         // the slot the voice plays, and the one LIBRARY was told
  uint16_t slot_of[kRows + 1];
  uint32_t frames_of[kRows + 1];
  // The same for reading the row's file while it plays (DSP SAMPLE, SAMPLER): there while slot_of is not yet, when the pool
  // holds only the start of a long sample
  uint16_t file_of[kRows + 1];
  uint32_t length_of[kRows + 1];    // the file's frames

  void init() {
    sel = 0, ask = true, wait = 0, held = kNoSlot, held_told = kUntold;   // (an earlier voice may have had the handle)
    for (int k = 0; k <= kRows; ++k) slot_of[k] = file_of[k] = kNoSlot, frames_of[k] = length_of[k] = 0;
  }
  void select(int row) {
    if (row != sel) sel = row, ask = true;
  }
  // the row's frames, false when they are not in the pool (then LIBRARY is asked)
  bool pcm(int row, Pcm* o) {
    if (row < 1 || row > kRows || slot_of[row] == kNoSlot) return false;
    if (slot_pcm(slot_of[row], frames_of[row], o)) return true;
    slot_of[row] = kNoSlot, ask = true;   // gone, its slot perhaps another sample's by now
    return false;
  }
  static bool slot_pcm(int slot, uint32_t frames, Pcm* o) {
    struct exb_pool_info in;
    const int16_t* p = exb_pool_head(slot, &in);
    if (!p || in.head_frames != frames || !frames) return false;
    *o = Pcm{p, in.head_frames, in.rate, in.channels == 2 ? 2 : 1};
    return true;
  }
  bool cut(int row) const { return length_of[row] > frames_of[row]; }   // pcm()'s are not all of the file
  // the row's file for a stream, false when it is not in the pool
  bool file(int row, int* slot, struct exb_pool_info* in) const {
    if (row < 1 || row > kRows || file_of[row] == kNoSlot) return false;
    *slot = file_of[row];
    return exb_pool_head(*slot, in) && in->frames == length_of[row];
  }
  bool to_tell() const { return ask || wait || held != held_told; }   // (the instance has to be called until then)
  void tell() {   // once a chunk; what the runtime has no room for waits for the next
    if (wait && !--wait) ask = true, held_told = kUntold;
    if (!ask && held == held_told) return;
    ask = true;   // its answer says that the slot arrived too
    uint8_t m[4] = {'S', 'P'};
    put14(m + 2, held);
    if (held != held_told && exb_send(svc::control_of(), EXB_EV_MSG, 0, 0, m, 4, 0) != 0) return;
    held_told = held;
    m[1] = 'W', put14(m + 2, (uint32_t)sel);
    if (exb_send(svc::control_of(), EXB_EV_MSG, 0, 0, m, 4, 0) == 0) ask = false, wait = svc::kAskAgain;
  }
  // 'S' 'S' row slot frames length whole: the row it is about, 0 none or another message
  int msg(const uint8_t* d, int n) {
    if (n == 2 && d[0] == 'S' && d[1] == 'N') {   // a new LIBRARY: it knows nothing of this voice, nor will it say
      for (int k = 0; k <= kRows; ++k) slot_of[k] = file_of[k] = kNoSlot;   // when a row it did not tell of moves
      if (sel || held != kNoSlot) ask = true, held_told = kUntold;
      return 0;
    }
    if (n < 11 || d[0] != 'S' || d[1] != 'S') return 0;
    const uint32_t row = get14(d + 2);
    if (row == (uint32_t)sel) wait = 0;
    if (row < 1 || row > (uint32_t)kRows) return 0;
    const uint16_t slot = (uint16_t)get14(d + 4);
    const bool whole = n < 17 || d[16];
    file_of[row] = slot, length_of[row] = n < 17 ? get5(d + 6) : get5(d + 11);
    slot_of[row] = whole ? slot : kNoSlot, frames_of[row] = whole ? get5(d + 6) : 0;
    return (int)row;
  }
};

}  // namespace rows
