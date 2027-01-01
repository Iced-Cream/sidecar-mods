// SPDX-License-Identifier: GPL-3.0-or-later
// tests/library/src_page_oracle.cpp - what upstream 0.5.3 draws over the Rytm's SRC page (sidecar-firmware ace19d7, core/ui/remote.cpp
// src_tick and the pages' own code) for the machines, rows, values and turns of a script: golden/src_page.script, which
// test_src_page.py plays to the Library service. Built as the other oracles (README.md), over the card that test writes:
//   python3 test_src_page.py /tmp/card && build/src_page_oracle /tmp/card < golden/src_page.script > golden/src_page.txt
// and the same of the list that knob A opens there: golden/bank_list.script, which test_bank_list.py plays.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "core_port.h"
#include "engine.h"
#include "hooks.h"
#include "lib/library.h"
#include "machines.h"
#include "presets/preset_index.h"
#include "tests/pool_util.h"
#include "ui/extra.h"
#include "ui/remote.h"
#include "ui/ui.h"
#include "voices.h"
using namespace core;

namespace {
constexpr int kOut = 4800;
int16_t ring[kOut][kVoices];
int at;
uint64_t us = 1000000;
int machine;
uint8_t vals[16][2];
bool browsed;                                // the card's folders and presets are looked at

void later(int ms) {                         // the cores' work, a millisecond at a time
  uint64_t mach[kMachines] = {0};
  for (; ms > 0; --ms) {
    if (browsed) idle_prepare(), lib::step();
    for (int k = 0; k < 16; ++k) idle_stream();
    for (int b = 0; b < 4; ++b) render_voices(ring, kOut, at, 0, kVoices, mach), at = (at + kBlock) % kOut;
    host_fake_time(true, us += 1000);
    ui::remote_tick((uint32_t)(us / 1000));
  }
}
void sysex(std::vector<uint8_t> m) {
  m.insert(m.begin(), {0xF0, 0x7D, 0x52, 0x54}), m.push_back(0xF7);
  engine_sysex(m.data(), (int)m.size());
}
void report() {                              // the voice's own words, as a note brings them
  std::vector<uint8_t> m = {0x03, (uint8_t)machine};
  for (auto& v : vals) m.push_back(v[0]), m.push_back(v[1]);
  sysex(m);
}
void show(const char* name) {
  uint8_t fb[ui::kBytes];
  ui::preview_sent(fb);
  printf("%s ", name);
  for (int y = 0; y < ui::kH; ++y)
    for (int x = 0; x < ui::kW; x += 8) {
      int b = 0;
      for (int k = 0; k < 8; ++k) b = b << 1 | (fb[(7 - y / 8) + 8 * (x + k)] >> (y % 8) & 1);
      printf("%02x", b);
    }
  printf("\n");
}
}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) return fprintf(stderr, "no card\n"), 1;
  hooks.to_rytm = [](const uint8_t*, int) {};
  setenv("CORE_SAMPLE_RAM_MB", "64", 1), setenv("CORE_MSAMP_RAM_MB", "64", 1), setenv("CORE_POOL_RAM_MB", "64", 1);
  host_set_card(argv[1]);
  host_fake_time(true, us);
  if (!engine_begin()) return fprintf(stderr, "no engine\n"), 1;
  ui::remote_rytm_040(true), ui::list_pacing(true);               // (tests/check.h has it off)
  for (int k = 0; k < 2000 && !pools::ready(); ++k) idle_stream();
  char line[300], a[40], b[120], row[8];
  int x, y, z;
  bool up = false;                                                // the SRC page
  while (fgets(line, sizeof line, stdin)) {
    if (line[0] == '#' || line[0] == '\n') continue;
    if (sscanf(line, "row %39s %7s %119s", a, row, b) == 3) {
      const int list = !strcmp(a, "smp") ? pools::kSamples : !strcmp(a, "wt") ? pools::kTables : pools::kInstr;
      const std::string dir = list == pools::kSamples ? "/Samples/" : list == pools::kTables ? "/WAVETABLE/" : "/MULTISAMPLE/";
      const int r = pu::put(list, row, b[0] == '@' ? b : (dir + b).c_str());
      if (r) return fprintf(stderr, "%s: %d\n", line, r), 1;
      later(300);
    } else if (sscanf(line, "machine %x", &x) == 1) {             // BD's, no other track one of Sidecar's
      sysex({0x29, 1, 0, 0}), later(50);
      std::vector<uint8_t> m = {0x33, 1, 0, 12, (uint8_t)(x == 0x21 ? kRytmSampler : 44), (uint8_t)(x == 0x21 ? 0x20 : x)};
      for (int t = 1; t < 12; ++t) m.push_back(0), m.push_back(0x7F);
      sysex(m), later(50);
      machine = x, up = false;
    } else if (!strncmp(line, "set ", 4)) {                       // P1..P16 as value.fraction
      std::vector<uint8_t> all = {0x2A, 1, 0, 0, 16};
      char* p = line + 4;
      for (int k = 0; k < 16; ++k) {
        const int v = (int)strtol(p, &p, 10), f = *p == '.' ? (int)strtol(p + 1, &p, 10) : 0;
        all.push_back(vals[k][0] = (uint8_t)v), all.push_back(vals[k][1] = (uint8_t)f);
      }
      report();
      if (!up) sysex({0x29, 1, 0, 1}), up = true;
      sysex(all), later(20);
    } else if (sscanf(line, "turn %d %d.%d", &x, &y, &z) == 3) {  // the Rytm's knob of P(x + 1)
      vals[x & 15][0] = (uint8_t)y, vals[x & 15][1] = (uint8_t)z;
      report();
      sysex({0x2A, 1, 0, (uint8_t)x, 1, (uint8_t)y, (uint8_t)z});
      later(20);
    } else if (sscanf(line, "list %d %d", &x, &y) == 2) {         // knob A's list, on P(x + 1); y: with the card's files at once
      const int vi = 0, m = machine == 0x21 ? kSmplMachine : machine;
      ui::src_bank_list(0, vi, m, srclib::code_of14(vals[x][0] << 7 | vals[x][1]), 1, 0, x == 12 ? 12 : 0);
      if (y) ui::src_bank_list(0, vi, m, 0, 3, 6);
      later(60);
    } else if (!strncmp(line, "card", 4)) {                       // its folders and presets are read, for the files behind a list
      lib::begin(true);
      browsed = true;
      for (int k = 0; k < 200 && (lib::busy() || lib::stats().state != lib::kReady || !presets::ready()); ++k) later(20);
    } else if (!strncmp(line, "files", 5)) {                      // FUNC + YES on a row
      ui::src_bank_list(0, 0, 0, 0, 3, 0), later(60);
    } else if (sscanf(line, "key %x %d", &x, &y) == 2) {
      ui::src_bank_key(x, y), later(60);
    } else if (sscanf(line, "knob %d %d %d", &x, &y, &z) == 3) {
      ui::src_bank_enc(x, y, z), later(200);
    } else if (sscanf(line, "close %d", &x) == 1) {
      ui::src_bank_list(0, 0, 0, 0, 0, x ? 1 : 2), later(60);
    } else if (sscanf(line, "wait %d", &x) == 1) {
      later(x);
    } else if (sscanf(line, "show %39s", a) == 1) {
      show(a);
    } else {
      return fprintf(stderr, "what is: %s", line), 1;
    }
  }
  return 0;
}
