// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/stock_machines.h - the Rytm's own machines by their number 0..52: what they are called, and what the synth
// page calls P1..P8 of each: sidecar-firmware ace19d7 core/mod/rytm_param.cpp's table, as it is there. "" is an empty place
// on the page ("--"); DISABLE, BT IMPROVED and FUNC. GEN. have no page.
#pragma once

namespace stock_machines {

constexpr int kCount = 53;
inline const char (&labels())[kCount][8][5] {
  static const char k[kCount][8][5] = {
      {"LEV", "TUN", "DEC", "HLD", "SWT", "SNP", "WAV", "TIC"},   //  0 BD HARD
      {"LEV", "TUN", "DEC", "HLD", "SWT", "SWD", "WAV", "TRA"},   //  1 BD CLASSIC
      {"LEV", "TUN", "DEC", "SWD", "TIC", "NOD", "NOL", "SWT"},   //  2 SD HARD
      {"LEV", "TUN", "DEC", "DET", "SNP", "NOD", "NOL", "BAL"},   //  3 SD CLASSIC
      {"LEV", "TUN", "DEC", "SWD", "TIC", "NOL", "SYM", "SWT"},   //  4 RS HARD
      {"LEV", "T1", "DEC", "BAL", "T2", "SYM", "NOL", "TIC"},   //  5 RS CLASSIC
      {"LEV", "TON", "NOD", "NUM", "RAT", "NOL", "RND", "CPD"},   //  6 CP CLASSIC
      {"LEV", "TUN", "DEC", "", "NOL", "SNP", "SWD", ""},   //  7 BT CLASSIC
      {"LEV", "TUN", "DEC", "SWD", "SWT", "NOD", "NOL", "TON"},   //  8 XT CLASSIC
      {"LEV", "TUN", "DEC", "COL", "", "", "", ""},   //  9 CH CLASSIC
      {"LEV", "TUN", "DEC", "COL", "", "", "", ""},   // 10 OH CLASSIC
      {"LEV", "TUN", "DEC", "COL", "TON", "", "", ""},   // 11 CY CLASSIC
      {"LEV", "TUN", "DEC", "DET", "PW1", "PW2", "", ""},   // 12 CB CLASSIC
      {"LEV", "TUN", "DEC", "FMA", "SWT", "FMS", "FMD", "FMT"},   // 13 BD FM
      {"LEV", "TUN", "DEC", "FMT", "FMD", "NOD", "NOL", "FMA"},   // 14 SD FM
      {"LEV", "LPF", "DEC", "HPF", "LPQ", "ATK", "SWT", "SWD"},   // 15 UT NOISE
      {"LEV", "ATK", "DEC", "HLD", "SHP", "REP", "NUM", "POL"},   // 16 UT IMPULSE
      {"LEV", "TUN", "DEC", "", "", "", "", ""},   // 17 CH METALLIC
      {"LEV", "TUN", "DEC", "", "", "", "", ""},   // 18 OH METALLIC
      {"LEV", "TUN", "DEC", "TON", "TRD", "", "", ""},   // 19 CY METALLIC
      {"LEV", "TUN", "DEC", "DET", "PW1", "PW2", "", ""},   // 20 CB METALLIC
      {"LEV", "TUN", "DEC", "TYP", "MOD", "SWT", "SWD", "TIC"},   // 21 BD PLASTIC
      {"LEV", "TUN", "DEC", "HLD", "SWT", "SWD", "DUS", "CLK"},   // 22 BD SILKY
      {"LEV", "TUN", "BDY", "DEC", "BAL", "LPF", "HPF", "RES"},   // 23 SD NATURAL
      {"LEV", "TUN", "DEC", "TON", "TRD", "RST", "NOL", "NOD"},   // 24 HH BASIC
      {"LEV", "TUN", "DEC", "TYP", "HIT", "C1", "C2", "C3"},   // 25 CY RIDE
      {"LEV", "TUN", "DEC", "HLD", "SWT", "SWD", "WAV", "TIC"},   // 26 BD SHARP
      {"", "", "", "", "", "", "", ""},   // 27 DISABLE
      {"LEV", "TUN", "DEC", "DET", "DEC", "BAL", "BND", "CFG"},   // 28 SY DUAL VCO
      {"LEV", "TUN", "DEC", "OF2", "OF3", "OF4", "WAV", "SPD"},   // 29 SY CHIP
      {"LEV", "TUN", "DEC", "HLD", "SWT", "SWD", "WAV", "IMP"},   // 30 BD ACOUSTIC
      {"LEV", "TUN", "BDY", "NOD", "NOL", "HLD", "SWD", "IMP"},   // 31 SD ACOUSTIC
      {"LEV", "TUNE", "DEC2", "DET", "NLEV", "WAV1", "WAV2", "BAL"},   // 32 SY RAW
      {"LEV", "OSC1", "DEC", "OSC2", "OSC3", "OSC4", "OSC5", "OSC6"},   // 33 HH LAB
      {"", "", "", "", "", "", "", ""},   // 34 BT IMPROVED
      {"TUN", "LEV", "HLD", "DEC", "SWT", "SNP", "WAV", "TIC"},   // 35 BD HARD 2
      {"TUN", "LEV", "HLD", "DEC", "SWT", "SWD", "WAV", "TRA"},   // 36 BD CLASSIC 2
      {"SWD", "DEC", "LEV", "TIC", "NOD", "NOL", "TUN", "SWT"},   // 37 SD HARD 2
      {"TUN", "BAL", "DET", "DEC", "NOD", "SNP", "NOL", "LEV"},   // 38 SD CLASSIC 2
      {"SWD", "DEC", "LEV", "TIC", "NOL", "SYM", "TUN", "SWT"},   // 39 RS HARD 2
      {"BAL", "DEC", "T1", "T2", "LEV", "TIC", "NOL", "SYM"},   // 40 RS CLASSIC 2
      {"TUN", "LEV", "FMA", "DEC", "SWT", "FMS", "FMD", "FMT"},   // 41 BD FM 2
      {"TUN", "FMA", "FMT", "DEC", "NOD", "FMD", "NOL", "LEV"},   // 42 RS FM 2
      {"", "", "", "", "", "", "", ""},   // 43 FUNC. GEN.
      {"TU1", "TU2", "LE1", "LE2", "WF1", "WF2", "FM", "RM"},   // 44 BD TEST
      {"TU1", "TU2", "LE1", "LE2", "TUN", "DEC", "WAV", "FRO"},   // 45 SD TEST
      {"LEV", "TUN", "TUN", "DEC", "SNP", "NOL", "PLV", "PLN"},   // 46 RS TEST
      {"LEV", "TUN", "TUN", "DEC", "SNP", "NOL", "PLV", "PLN"},   // 47 BT TEST
      {"LEV", "TUN", "TUN", "DEC", "SNP", "NOL", "PLV", "PLN"},   // 48 LT TEST
      {"LEV", "TUN", "TUN", "DEC", "SNP", "NOL", "PLV", "PLN"},   // 49 MT TEST
      {"LEV", "TUN", "TUN", "DEC", "SNP", "NOL", "PLV", "PLN"},   // 50 HH TEST
      {"TUN", "SEL", "50", "500", "80", "800", "8000", "VCA"},   // 51 CY TEST
      {"LEV", "TUN", "TUN", "DEC", "SNP", "NOL", "PLV", "PLN"},   // 52 CB TEST
  };
  return k;
}

inline const char* name(int m) {
  static const char k[kCount][13] = {
      "BD HARD", "BD CLASSIC", "SD HARD", "SD CLASSIC", "RS HARD", "RS CLASSIC",
      "CP CLASSIC", "BT CLASSIC", "XT CLASSIC", "CH CLASSIC", "OH CLASSIC", "CY CLASSIC",
      "CB CLASSIC", "BD FM", "SD FM", "UT NOISE", "UT IMPULSE", "CH METALLIC",
      "OH METALLIC", "CY METALLIC", "CB METALLIC", "BD PLASTIC", "BD SILKY", "SD NATURAL",
      "HH BASIC", "CY RIDE", "BD SHARP", "DISABLE", "SY DUAL VCO", "SY CHIP",
      "BD ACOUSTIC", "SD ACOUSTIC", "SY RAW", "HH LAB", "BT IMPROVED", "BD HARD 2",
      "BD CLASSIC 2", "SD HARD 2", "SD CLASSIC 2", "RS HARD 2", "RS CLASSIC 2", "BD FM 2",
      "RS FM 2", "FUNC. GEN.", "BD TEST", "SD TEST", "RS TEST", "BT TEST",
      "LT TEST", "MT TEST", "HH TEST", "CY TEST", "CB TEST",
  };
  return m >= 0 && m < kCount ? k[m] : "";
}

}  // namespace stock_machines
