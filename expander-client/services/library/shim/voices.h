// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/voices.h - of upstream core/voices.h (sidecar-firmware ace19d7) what page_chop.cpp and the sample
// editor take, and the pictures over the SRC page. Which voices play CHOP, for a page that no track was named for: in the port one always is. A voice's knobs, and
// the editor's buffer in place of its sample: ../sedit_live.cpp.
#pragma once
#include <stdint.h>

#include "engine.h"
#include "machines.h"
#include "sample_modes.h"

namespace core {
struct VoiceKnobs {
  int vi;
  float operator[](int k) const;              // P(k + 1) of the track that plays it, 0..127.99
};
struct VoiceTable {
  int vi;
  operator bool() const;                      // a track plays WAVETABLE on it
};
struct Voice {
  const void* cp;
  VoiceKnobs p;
  VoiceTable wt;
  bool juno, grain;                           // (for the SRC page's picture; no track has the GRAIN machine of its own)
};
struct AllVoices {
  constexpr Voice operator[](int vi) const { return {nullptr, {vi}, {vi}, true, false}; }
};
inline constexpr AllVoices v;

struct DspOverride {
  const int16_t* pcm;
  uint32_t frames;
  float rate;
  uint8_t ch;
  int slot;                                   // the row, as LIBRARY's voices count them
  int32_t fa, fb;                             // fa < 0: the track's STA..END
};
void dsps_override(int vi, const DspOverride* o);
bool dsps_reads(const int16_t* lo, const int16_t* hi);
inline void dsps_detach_idle(const int16_t*, const int16_t*) {}   // (a voice looks its buffer up anew each block)
void dsps_preview(int vi, uint32_t a, uint32_t b);

// ---- what the pictures over the SRC page ask (../src_page.cpp): of the track whose page shows
struct VoiceSound { int machine; };
bool voice_sound(int vi, VoiceSound* o);
int dsp_playhead(int vi);                     // 0..65534, -1 none
inline constexpr bool psram = true;
enum DspsPlay { kPlayFwd, kPlayRev, kPlayFlp, kPlayRlp, kPlaySlice, kPlayGrain, kPlayStrch, kPlayPluck, kPlayWave };
int dsps_play_zone(bool smpl, float play);
int dsps_mode_of(bool smpl, float play);
const char* dsps_play_name(bool smpl, float play);
struct JunoBytes { const uint8_t* operator[](int vi) const; };   // the patch PAT picks
inline constexpr JunoBytes juno_kb;
struct FmList {
  int listed() const;                         // rows, 0: the ROM's voices
  bool voice(int e, uint8_t* b) const;
};
inline constexpr FmList dxlib;
namespace dx7 {
constexpr int kRomVoices = 96;
const uint8_t* rom_bank(int b);
}  // namespace dx7
namespace jlib {
struct Patch { bool used; const char* name; };
}  // namespace jlib
struct JunoList {
  int listed() const;
  jlib::Patch slot(int s) const;
};
inline constexpr JunoList junolib;
}  // namespace core
namespace juno {
struct PatchName { const char* name; };
struct PatchNames { PatchName operator[](int pat) const; };
namespace { constexpr PatchNames kPatches; }
}  // namespace juno
