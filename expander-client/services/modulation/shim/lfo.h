// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/shim/lfo.h - of upstream core/lfo.h (sidecar-firmware ace19d7), what the LFO page asks: the LFOs
// as it knows them, with upstream's target numbers. Behind it are the service's own LFOs (../page_state.h).
#pragma once
#include <stdint.h>

namespace core {
namespace lfo {
constexpr int kLfos = 26, kTracks = 13, kSteps = 16, kDivs = 19, kFreeRates = 128, kPresets = 4;
constexpr bool kPerTrack = true;
constexpr int track_of(int i) { return i / 2; }
constexpr int slot_of(int i) { return i % 2; }
constexpr int lfo_of(int track, int slot) { return 2 * track + (slot & 1); }
enum Wave : uint8_t { kSine, kTri, kSawUp, kSawDown, kSquare, kSampleHold, kRandom, kDesign, kWaves };
enum Retrig : uint8_t { kFree, kOnTrig, kOnPlay, kRetrigs };
enum StepShape : uint8_t { kHold, kRamp, kSmooth, kShapes };
constexpr int kTVoice = 1, kTFx = 9, kTIns = 11, kTOut = 22, kTMaster = 30, kTMfx = 32, kTSnd = 33, kTIsnd = 45, kTRt = 53;

struct Settings {
  uint8_t target, param;
  uint8_t wave, rate, sync, retrig;
  int8_t depth;
  int8_t step[kSteps];
  uint8_t shape[kSteps];
};
const Settings& get(int i);
bool set(int i, const Settings& s);
void preset(Settings* s, int which);
inline bool link_full() { return false; }    // no LFO moves the Rytm's own parameters

const char* preset_name(int which);
const char* wave_name(int w);
const char* retrig_name(int r);
const char* shape_name(int s);
const char* target_label(int t);
const char* param_name(int target, int param, char* b, int cap);
void rate_name(const Settings& s, char* b, int cap);
bool target_step(Settings* s, int d);        // TGT and PAR turned: the next that there is, in the page's order
void param_step(Settings* s, int d);
float wave_at(const Settings& s, float ph, uint32_t seed);
float design_at(const Settings& s, float ph);
float phase(int i);
float out(int i);
}  // namespace lfo
}  // namespace core
