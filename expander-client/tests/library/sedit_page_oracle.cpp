// SPDX-License-Identifier: GPL-3.0-or-later
// tests/library/sedit_page_oracle.cpp - upstream 0.5.3's SAMPLE EDIT on the Rytm's screen (sidecar-firmware ace19d7,
// core/ui/page_sedit.cpp), drawn by its own code with the keys and turns of golden/sedit_page.script, which test_sedit_page.py
// plays to the Library service: a line a picture, its name and its rows. The card is a folder, argv[1]. Built as the other
// oracles (README.md); test_sedit_page.py makes the card and runs it.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "engine.h"
#include "hooks.h"
#include "lib/library.h"
#include "lib/pools.h"
#include "machines.h"
#include "msamp/cardq.h"
#include "nmach.h"
#include "samp/sedit.h"
#include "ui/extra.h"
#include "ui/remote.h"
#include "voices.h"

using namespace core;

namespace {
const ui::ExtraPage& page = ui::kSeditPage;
uint64_t us = 1000000;
bool func;
char out[8192];

void pass() {
  host_card_core(3);
  for (int k = 0; k < 4 && nm::step(); ++k) {}
  host_card_core(0);
  for (int k = 0; k < 16 && cardq::service(); ++k) {}
  host_card_core(3);
  for (int k = 0; k < 4 && lib::step(); ++k) {}
  host_fake_time(true, us += 1000);
}
void later(int ms) {
  while (ms-- > 0) pass();
}
void sysex(std::vector<uint8_t> m) {
  m.insert(m.begin(), {0xF0, 0x7D, 0x52, 0x54}), m.push_back(0xF7);
  engine_sysex(m.data(), (int)m.size());
}
void rests() {
  static sedit::View v;
  do later(50), sedit::view(&v);
  while (v.st == sedit::kLoading || v.st == sedit::kBusy || v.st == sedit::kSaving);
}
void show(const char* name) {
  ui::Canvas c;
  page.draw(c, 0, 1, now_ms());
  later(2);                                   // (a message that is new shows from the next millisecond)
  page.draw(c, 0, 1, now_ms());
  uint8_t fb[ui::kBytes];
  ui::preview(c, fb);
  printf("%s ", name);
  for (int y = 0; y < ui::kH; ++y)
    for (int x = 0; x < ui::kW; x += 8) {
      int b = 0;
      for (int k = 0; k < 8; ++k) b = b << 1 | (fb[(7 - y / 8) + 8 * (x + k)] >> (y % 8) & 1);
      printf("%02x", b);
    }
  printf("\n");
}
void key(const char* n, bool down) {
  static const struct { const char* name; int code; } k[] = {{"FUNC", 0x80}, {"NO", 0x45}, {"YES", 0x44}, {"DOWN", 0x43}};
  int c = !strncmp(n, "PUSH", 4) ? 0x70 + n[4] - 'A' : -1;
  for (const auto& x : k)
    if (!strcmp(n, x.name)) c = x.code;
  if (c < 0) fprintf(stderr, "no key %s\n", n), exit(1);
  if (c == 0x80) func = down;
  if (down) page.key(c);
  else page.key_up(c);
}
// BD plays a machine with P1 and P11 as given: DSP SAMPLE's SMP, WAVETABLE's TBL
void machine(int m, int row) {
  sysex({0x33, 1, 0, 1, (uint8_t)(m == kWaveMachine ? 46 : 49), (uint8_t)m});
  std::vector<uint8_t> r = {0x03, (uint8_t)m};
  for (int k = 0; k < 16; ++k) r.push_back((uint8_t)(k == 0 && m == kWaveMachine ? row : k == 10 && m == kDspSample ? row : k == 13 ? 120 : 0)), r.push_back(0);
  sysex(r);
}
}  // namespace

int main(int, char** argv) {
  setenv("CORE_POOL_RAM_MB", "160", 1);
  host_set_card(argv[1]);
  host_fake_time(true, us);
  hooks.to_rytm = [](const uint8_t*, int) {};
  cardq::reset(), cardq::set_worker(true);
  if (!engine_begin() || !card_ok) return 1;
  snprintf(core::project, sizeof core::project, "LIVE");
  lib::begin(true);
  for (int i = 0; i < 200000 && (i < 50 || lib::busy() || lib::stats().state != lib::kReady); ++i) pass();
  for (int i = 0; i < 4000 && !(pools::ready() && !strcmp(pools::project(), "LIVE")); ++i) pass();
  sysex({0x30, 1, 0, 1, 0});
  char line[200], a[20];
  while (fgets(line, sizeof line, stdin)) {
    int x = 0, y = 0;
    line[strcspn(line, "\n")] = 0;
    if (line[0] == '#' || !line[0]) continue;
    if (!strncmp(line, "pool=", 5)) nm::command(line, out, sizeof out), later(500);
    else if (sscanf(line, "dsps %d", &x) == 1) machine(kDspSample, x);
    else if (sscanf(line, "wave %d", &x) == 1) machine(kWaveMachine, x);
    else if (sscanf(line, "open %d", &x) == 1) ui::sedit_page_open(x, -1);
    else if (sscanf(line, "row %d", &x) == 1) ui::sedit_page_open(-1, x);
    else if (sscanf(line, "press %15s", a) == 1) key(a, true), key(a, false);
    else if (sscanf(line, "down %15s", a) == 1) key(a, true);
    else if (sscanf(line, "up %15s", a) == 1) key(a, false);
    else if (sscanf(line, "turn %d %d", &x, &y) == 2) page.enc(x, y, func);
    else if (sscanf(line, "wait %d", &x) == 1) later(x);
    else if (sscanf(line, "show %19s", a) == 1) show(a);
    else return fprintf(stderr, "what is: %s\n", line), 1;
    if (strncmp(line, "show", 4)) rests();
  }
  return 0;
}
