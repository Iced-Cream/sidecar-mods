// SPDX-License-Identifier: GPL-3.0-or-later
// tests/refs/chord_oracle.cpp - several notes of one voice as upstream's own core plays them (sidecar-firmware ace19d7,
// core/inst.cpp, poly.cpp, voices.cpp), for check_chords.py. Built by chord_oracle.mk.
//   chord_oracle CASE OUT.f32
// CASE, a line an item:
//   frames N, a multiple of 12
//   voice BYTE P1 .. P16          the machine and its knobs, 0..16383 (a 03 report)
//   stereo                        the voice on OUT PRE
//   poly VOICES UNISON DETUNE SPREAD
//   on F NOTE VEL, off F NOTE     a note of the sequencer's at frame F, a multiple of 12
//   key F NOTE VEL                a keyboard's
//   trig F NOTE VEL               the Rytm's own (a 04 report)
// OUT: the voice's row, L and R, as float32, after kVoiceGain.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <sys/stat.h>
#include <vector>

#include "engine.h"
#include "fx/out.h"
#include "core_port.h"
#include "inst.h"
#include "machines.h"
#include "poly.h"
#include "voices.h"

using namespace core;

int main(int argc, char** argv) {
  if (argc != 3) return 2;
  FILE* f = fopen(argv[1], "r");
  if (!f) return 2;
  struct Ev { int at, kind, note, vel; };
  std::vector<Ev> evs;
  seq::PolyCfg cfg = {};
  int frames = 48000, vb = 0, p[16] = {0}, a, b, c, d;
  bool stereo = false;
  char line[400], w[32];
  while (fgets(line, sizeof line, f)) {
    if (sscanf(line, "%31s", w) != 1) continue;
    if (!strcmp(w, "frames")) sscanf(line, "%*s %d", &frames);
    else if (!strcmp(w, "stereo")) stereo = true;
    else if (!strcmp(w, "poly") && sscanf(line, "%*s %d %d %d %d", &a, &b, &c, &d) == 4)
      cfg.voices = (uint8_t)a, cfg.unison = (uint8_t)b, cfg.detune = (uint8_t)c, cfg.spread = (uint8_t)d;
    else if (!strcmp(w, "voice")) {
      int at = 0, n = 0;
      sscanf(line, "%*s %i%n", &vb, &at);
      for (int k = 0; k < 16 && sscanf(line + at, "%d%n", &p[k], &n) == 1; ++k) at += n;
    } else if (sscanf(line, "%*s %d %d %d", &a, &b, &(c = 0)) >= 2)
      evs.push_back({a, !strcmp(w, "on") ? 0 : !strcmp(w, "off") ? 1 : !strcmp(w, "key") ? 2 : 3, b, c});
  }
  fclose(f);
  char card[] = "/tmp/chord_oracle_XXXXXX";       // an empty card
  if (!mkdtemp(card) || mkdir((std::string(card) + "/Samples").c_str(), 0700)) return 1;
  host_set_card(card);
  host_fake_time(true, 1000000);
  if (!engine_begin()) return 1;
  const int vi = vb & 7;
  auto report = [&](int cmd, int note, int vel) {
    std::vector<uint8_t> m = {0xf0, 0x7d, 0x52, 0x54, (uint8_t)cmd, (uint8_t)vb};
    if (cmd == 4) m.push_back((uint8_t)note), m.push_back((uint8_t)vel);
    for (int k = 0; k < 16; ++k) m.push_back((uint8_t)(p[k] >> 7)), m.push_back((uint8_t)(p[k] & 127));
    m.push_back(0xf7);
    engine_sysex(m.data(), (int)m.size());
  };
  report(3, 0, 0);
  if (stereo) out::control.route[vi] = out::kPre;
  static int16_t l[kBlock][kVoices], r[kBlock][kVoices];
  static uint64_t mach[kMachines];
  FILE* out = fopen(argv[2], "wb");
  size_t next = 0;
  for (int at = 0; at < frames; at += kBlock) {
    for (; next < evs.size() && evs[next].at <= at; ++next) {
      const Ev& e = evs[next];
      if (e.kind == 0) inst::seq_on(vi, e.note, e.vel, cfg);
      else if (e.kind == 1) inst::seq_off(vi, e.note), poly::key_off(vi, e.note, poly::kKeysCh0);
      else if (e.kind == 2) poly::key_on(vi, e.note, e.vel, poly::kKeysCh0);
      else report(4, e.note, e.vel);
    }
    render_voices(l, kBlock, 0, 0, kVoices, mach, stereo ? r : nullptr);
    for (int s = 0; s < kBlock; ++s) {
      const float y[2] = {l[s][vi] / 32768.0f, (stereo ? r : l)[s][vi] / 32768.0f};
      fwrite(y, sizeof y, 1, out);
    }
    idle_prepare(), idle_stream();   // (WAVETABLE's and GRANULAR's built-in sources load here)
  }
  fclose(out);
  std::filesystem::remove_all(card);
  return 0;
}
