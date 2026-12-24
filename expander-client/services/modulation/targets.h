// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/targets.h - what a modulation target is called and what range its value has: sidecar-firmware
// ace19d7 core/mod/kinds.cpp's table (rows, valid, range, rytm_word, override_only, name, parse) for the ids of
// target.h. Not here: the bases and the writers (the runtime has the one, modulation_svc.cpp the other). Text is put
// together with Text below: a blob has no C library.
#pragma once
#include <stdint.h>

#include "mod/target.h"

namespace modsvc {

using namespace core::mod;

constexpr float kVoiceTop = 127.99f;

// A line of text: what does not fit is left out, and full() says so
struct Text {
  char* b;
  int cap, n;
  bool cut;
  Text(char* buf, int size) : b(buf), cap(size), n(0), cut(false) { b[0] = 0; }
  Text& c(char x) {
    if (n + 1 < cap) b[n++] = x, b[n] = 0;
    else cut = true;
    return *this;
  }
  Text& s(const char* x) {
    while (*x) c(*x++);
    return *this;
  }
  Text& d(int v) {
    char t[12];
    int k = 0;
    unsigned u = v < 0 ? 0u - (unsigned)v : (unsigned)v;
    if (v < 0) c('-');
    do t[k++] = (char)('0' + u % 10), u /= 10;
    while (u);
    while (k) c(t[--k]);
    return *this;
  }
  Text& sign(int v) { return (v < 0 ? *this : c('+')).d(v); }
};

struct Row {
  const char* prefix;
  uint8_t indices, params;      // indices 1: a single one, named without an index ("MFX:LEV")
  const char* const* names;     // null: "P<n>" from first; "" a parameter that is no target
  uint8_t first;
};
inline const Row& row(Kind k) {
  static const char* const kSndP[] = {"F1", "F2"};
  static const char* const kInsP[] = {"A1", "A2", "A3", "A4", "B1", "B2", "B3", "B4", "E1", "E2", "E3", "E4", "S1", "S2", "S3", "S4", "S5", "S6"};
  static const char* const kIsndP[] = {"B1", "B2", "B3"};
  static const char* const kMfxP[] = {"LEV", "MIX1", "MIX2", "MIX3", "MIX4", "B1A", "B1B", "B2A", "B2B", "B3A", "B3B"};
  static const char* const kOutP[] = {"LEV", "PAN", "WID"};
  static const char* const kSeqP[] = {"SPD", "DIR", "SWG", "LEN", "RNDM", "RLOW", "ROCT", "RWGT"};
  static const char* const kArpP[] = {"MODE", "SPD", "RNG", "GATE", "SWNG"};
  static const char* const kLoopP[] = {"BAL", "LEV"};
  static const char* const kRytmP[] = {"SCN", "PERF1", "PERF2", "PERF3", "PERF4", "PERF5", "PERF6", "PERF7", "PERF8", "PERF9", "PERF10", "PERF11", "PERF12"};
  // the Rytm's own sound words: kRs 1..24, kRa 25..41 then 48..56, kRfx 9..37 then 5 6 8
  static const char* const kRsP[] = {"", "MUL", "WAV", "MOD", "", "SPD", "FAD", "SPH", "DEP", "P1", "P2", "P3", "P4", "P5", "P6",
                                     "P7", "P8", "TUN", "FIN", "SMP", "BR", "STA", "END", "LOP", "LEV"};
  static const char* const kRaP[] = {"FENV", "FATK", "FDEC", "FSUS", "FREL", "FRQ", "RES", "FTYP", "ATK", "HLD", "DEC", "OVR", "VOL",
                                     "PAN", "ACC", "DEL", "REV", "VM1", "VM2", "VM3", "VM4", "AT1", "AT2", "AT3", "AT4", "VEL"};
  static const char* const kRfxP[] = {"TIM", "X", "WID", "FDB", "DHPF", "DLPF", "DREV", "DVOL", "DOV", "", "PRE", "RDEC", "RFRQ", "GAI", "RHPF", "RLPF",
                                      "RVOL", "", "AMT", "SYM", "", "THR", "CATK", "CREL", "RAT", "SEQ", "MUP", "MIX", "CVOL", "SPD", "FAD", "DEP"};
  static const Row kRows[kKinds] = {
      {"", 0, 0, nullptr, 0},    {"V", 8, 16, nullptr, 1},  {"FX", 2, 4, nullptr, 2},  {"S", 12, 2, kSndP, 0},     {"I", 13, 18, kInsP, 0},
      {"X", 8, 3, kIsndP, 0},    {"MFX", 1, 11, kMfxP, 0},  {"O", 8, 3, kOutP, 0},     {"T", 12, 8, kSeqP, 0},     {"R", 12, 5, kArpP, 0},
      {"LOOP", 1, 2, kLoopP, 0}, {"RYTM", 1, 13, kRytmP, 0}, {"RT", 12, 25, kRsP, 0},  {"RT", 12, 26, kRaP, 0},    {"RFX", 1, 32, kRfxP, 0}};
  return kRows[k < kKinds ? k : 0];
}
// kIns's chains by name: I1..I8 the voices', B1..B3 the buses', M1 M2 the master's
struct Chain { char prefix; uint8_t first, n; };
inline const Chain& chain(int i) {
  static const Chain k[3] = {{'I', 0, 8}, {'B', 8, 3}, {'M', 11, 2}};
  return k[i];
}

inline bool valid(Tid t) {
  const Kind k = kind_of(t);
  if (k == kNone || k >= kKinds) return false;
  const Row& r = row(k);
  return index_of(t) < r.indices && param_of(t) < r.params && (!r.names || r.names[param_of(t)][0]);
}
// a target whose writer takes an offset on a knob kept elsewhere: its span is 127 either way
inline bool knob_offset(Kind k) { return k == kIns || k == kIsnd || k == kMfx || k == kOut || is_remote(k); }
// a target with no base: what moves it says its value, from nothing
inline bool value_only(Kind k) { return k == kSeq || k == kArp || k == kLoop || k == kRytm; }

// a word of the Rytm's own sound: its track (12 the FX track) and its number, false for another target
inline bool rytm_word(Tid t, int* track, int* word) {
  if (!valid(t) || !is_remote(kind_of(t))) return false;
  const int p = param_of(t);
  *track = kind_of(t) == kRfx ? 12 : index_of(t);
  *word = kind_of(t) == kRs ? p : kind_of(t) == kRa ? (p <= 16 ? 25 + p : 31 + p) : p <= 28 ? 9 + p : p == 31 ? 8 : p - 24;
  return true;
}
// ... and back: 0 for a number that is none
inline Tid rytm_tid(int track, int word) {
  const Kind k = track == 12 ? kRfx : word <= 24 ? kRs : kRa;
  const int p = k == kRs ? word : k == kRa ? word - 25 : word >= 9 ? word - 9 : word == 8 ? 31 : word + 24;
  if (track < 0 || track > 12 || word < 1 || word > 41 || (k == kRfx && (word > 37 || word < 5 || word == 7))) return 0;
  const Tid t = tid(k, k == kRfx ? 0 : track, p);
  return valid(t) ? t : 0;
}
// a list among them (MUL WAV MOD SMP LOP FTYP; the compressor's): it takes a whole value or none, never an offset
inline bool override_only(Tid t) {
  int tr, w;
  if (!rytm_word(t, &tr, &w)) return false;
  if (tr == 12) return w == 18 || w == 26 || (w >= 31 && w <= 34);
  return w == 1 || w == 2 || w == 3 || w == 19 || w == 23 || w == 32;
}

struct Span { float lo, hi; };
inline Span range(Tid t) {
  static const uint8_t seq[8][2] = {{0, 9}, {0, 5}, {50, 80}, {1, 128}, {0, 2}, {0, 127}, {1, 4}, {0, 5}};
  const Kind k = kind_of(t);
  const int p = param_of(t);
  if (is_remote(k) && override_only(t)) return {0, 127};
  if (knob_offset(k)) return {-127, 127};
  if (k == kV) return {0, kVoiceTop};
  if (k == kSeq) return {(float)seq[p & 7][0], (float)seq[p & 7][1]};
  if (k == kArp) return {0, p < 2 ? 5.0f : 2.0f};
  return {0, k == kRytm && !p ? 12.0f : 127.0f};
}

inline void param_name(Tid t, Text& o) {
  const Row& r = row(kind_of(t));
  if (r.names) o.s(r.names[param_of(t)]);
  else o.c('P').d(param_of(t) + r.first);
}
inline void prefix_name(Tid t, Text& o) {   // "V3", "RYTM"
  const Row& r = row(kind_of(t));
  const int i = index_of(t);
  if (kind_of(t) == kIns) {
    for (int k = 0; k < 3; ++k)
      if (i >= chain(k).first && i < chain(k).first + chain(k).n) o.c(chain(k).prefix).d(i - chain(k).first + 1);
  } else {
    o.s(r.prefix);
    if (r.indices > 1) o.d(i + 1);
  }
}
inline void name(Tid t, Text& o) {          // "V3:P5"; nothing when it is no target
  if (!valid(t)) return;
  prefix_name(t, o), o.c(':'), param_name(t, o);
}

inline char upper(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }
inline bool same(const char* a, int n, const char* b) {   // a[0..n) is b (capitals), any case
  int i = 0;
  while (i < n && b[i] && upper(a[i]) == b[i]) ++i;
  return i == n && !b[i];
}
inline bool parse(const char* s, int n, Tid* out) {       // s[0..n), a name in any case
  int colon = 0, letters = 0, digits = 0, idx = 0;
  while (colon < n && s[colon] != ':') ++colon;
  if (colon == n) return false;
  while (letters < colon && upper(s[letters]) >= 'A' && upper(s[letters]) <= 'Z') ++letters;
  for (; letters + digits < colon && digits < 3 && s[letters + digits] >= '0' && s[letters + digits] <= '9'; ++digits)
    idx = idx * 10 + (s[letters + digits] - '0');
  if (!letters || letters + digits != colon) return false;
  for (int k = kV; k < kKinds; ++k) {
    const Row& r = row((Kind)k);
    int index = -1;
    if (k == kIns) {
      for (int c = 0; c < 3; ++c)
        if (digits && letters == 1 && upper(s[0]) == chain(c).prefix && idx >= 1 && idx <= chain(c).n) index = chain(c).first + idx - 1;
    } else if (same(s, letters, r.prefix)) {
      if (r.indices == 1) index = digits ? -1 : 0;
      else if (digits && idx >= 1 && idx <= r.indices) index = idx - 1;
    }
    for (int p = 0; index >= 0 && p < r.params; ++p) {
      char b[8];
      Text pn(b, sizeof b);
      const Tid t = tid((Kind)k, index, p);
      param_name(t, pn);
      if (b[0] && same(s + colon + 1, n - colon - 1, b)) return *out = t, true;
    }
  }
  return false;
}

// a whole number, all of s[0..n), an optional '-' (and '+' where plus); false: none, or not in lo..hi
inline bool number(const char* s, int n, int lo, int hi, int* out, bool plus = false) {
  const bool neg = n && s[0] == '-';
  if (neg || (plus && n && s[0] == '+')) ++s, --n;
  if (n < 1 || n > 7) return false;
  int v = 0;
  for (int i = 0; i < n; ++i) {
    if (s[i] < '0' || s[i] > '9') return false;
    v = v * 10 + (s[i] - '0');
  }
  if (neg) v = -v;
  return v < lo || v > hi ? false : (*out = v, true);
}

}  // namespace modsvc
