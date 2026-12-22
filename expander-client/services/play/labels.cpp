// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/labels.cpp - what the Rytm calls a track's P1..P16, for the SEQ page's lock pages and SEED MOD's source:
// upstream core/ui's page tables (page_lfo.cpp voice_label and machine_label, pages.cpp, page_gfx.cpp, page_wave.cpp,
// page_wavegrain.cpp, page_chop.cpp) and core/md/md.cpp's label(), sidecar-firmware ace19d7. The services' own parameter
// names say other things in places (PLAITS' LPG, MD's P1..P8), so they stand in only for a machine that is not listed.
#include <string.h>

#include "exb.h"
#include "machines.h"
#include "play.h"
#include "ui/extra.h"
#include "ui/remote.h"
extern "C" {
#include "glue/md_tables.h"
}

namespace core {
namespace {
struct Labels {
  int machine;
  char p[16][5];
};
const Labels kLabels[] = {
  {kPlaits, {"ENG", "HRM", "TIM", "MOR", "DEC", "LPG", "TUN", "LEV", "FM", "FIN", "AUX", "TMD", "MMD", "VEL", "GLD", "VOL"}},
  {kJuno, {"PAT", "CUT", "RES", "ENV", "ATK", "DEC", "REL", "LEN"}},
  {kDaisy, {"ENG", "STR", "BRI", "DMP", "INP", "EXC", "TUN", "LEV", "XTN", "XDC", "SEED", "OUT", "XP4", "XLV", "XP5", "WID"}},
  {kFm, {"PAT", "TIM", "MOR", "DEC", "LPG", "TUN", "LEV", "LEN", "", "", "", "", "CHD", "INV", "SPR", "VOI"}},
  {kMultiMachine, {"INST", "VEL", "LEV", "RTRG", "ATK", "DEC", "SUS", "REL", "TUNE", "FINE", "STRT", "LOOP", "CHD", "INV", "SPR", "VOI"}},
  {kWaveMachine, {"TBL", "POS", "WARP", "AMT", "UNI", "SUB", "CUT", "RES", "ATK", "DEC", "SUS", "ENV", "TBLB", "POSB", "MIX", "FTYP"}},
  {kGranMachine, {"SRC", "POS", "SPRY", "SIZE", "DENS", "PRND", "REV", "WIN", "ATK", "REL", "HOLD", "ANIM", "CHD", "INV", "SPR", "VOI"}},
  {kChopMachine, {"SRC", "SLC", "TUNE", "MRPH", "SEED", "NBR", "VEL", "LEV", "STUT", "SLEN", "TAPE", "TTIM", "ATK", "DEC", "DIR", "LOOP"}},
  {kMidiMachine, {"DST", "CHAN", "BANK", "SBNK", "PROG", "PB", "AT", "MW", "VAL1", "VAL2", "VAL3", "VAL4", "SEL1", "SEL2", "SEL3", "SEL4"}},
  {kLiveMachine, {"INPT", "GAIN", "GATE", "HOLD", "MON", "ATK", "DEC", "SUS", "REL"}},
  {kDspSample, {"ENG", "STR", "BRI", "DMP", "MIX", "SEED", "TUN", "LEV", "TUN", "FIN", "SMP", "MOD", "STA", "END", "LOP", "LEV"}}};
}  // namespace

const char* ui::machine_label(int m, int k) {   // (6-OP FM's P13..P16, in draw(): the rest come through voice::label)
  for (const Labels& l : kLabels)
    if (l.machine == m && k >= 0 && k < 16 && l.p[k][0]) return l.p[k];
  return nullptr;
}

// P12's zone: DSP SAMPLE's MOD has seven (upstream engines/Sampler/sample_modes.h), SAMPLER's PLAY nine (core/voices.h)
bool voice::grain(int r) {
  const int x = held(r, 11);
  if (x < 0 || ui::remote_track_machine(r) != kDspSample) return false;
  return ui::remote_track_smpl(r) ? eng_zone((float)(x >> 7), 9) == 5 : eng_zone((float)(x >> 7), 7) == 3;
}

const char* voice::label(int r, int k, char* b, int cap) {
  b[0] = 0;
  const int m = ui::remote_track_machine(r);
  int first = 0;
  if (m < 0 || m == 0x7F || k < 0 || k > 15) return b;
  auto say = [&](const char* s) { return sniprintf(b, (size_t)cap, "%.4s", s), b; };
  auto knob = [&](int p) { return held(r, p) < 0 ? 0 : held(r, p) >> 7; };
  if (m == kMd) {   // by its ENGINE and TYPE
    if (k >= 8) return k < 11 ? say(mdt_knob_short[k - 8]) : b;
    int e = eng_zone((float)knob(MDT_P_ENGINE - 1), MDT_ENGINES);
    return say(mdt_label[mdt_base[e] + eng_zone((float)knob(MDT_P_TYPE - 1), mdt_count[e])][k][1]);
  }
  if (grain(r)) {
    if (k == 5) return say("FB");
    if (k >= 12 && k <= 14) return say(k == 12 ? "POS" : k == 13 ? "SIZE" : "DENS");
  }
  for (const Labels& l : kLabels)
    if (l.machine == m) return say(l.p[k]);
  struct exb_param p;                    // a user's or a plugin's machine: as its service names it
  if (part(r, &first) > 0 && exb_param_info(first, k, &p) == 0) {
    char name[sizeof p.name + 1] = {};
    memcpy(name, p.name, sizeof p.name);
    return say(name);
  }
  return b;
}
}  // namespace core
