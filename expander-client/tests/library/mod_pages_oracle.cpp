// SPDX-License-Identifier: GPL-3.0-or-later
// tests/library/mod_pages_oracle.cpp - upstream 0.5.3's LFO, MORPH, INSERT and MASTER pages (sidecar-firmware ace19d7, core/ui), drawn by its own
// code with the keys and turns of a script: golden/mod_pages.script, which test_mod_pages.py plays to the MODULATION service.
// golden/fx_pages.script has the last two's.
// Built as the other oracles (README.md):  build/mod_pages_oracle < golden/mod_pages.script > golden/mod_pages.txt
// With a folder as its card, for golden/amp_pages.script: build/mod_pages_oracle CARD, whose NAM/ is what card() of
// ../modulation/nam_files.py writes.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "core_port.h"
#include "engine.h"
#include "fx/amp.h"
#include "lfo.h"
#include "machines.h"
#include "mod/scene.h"
#include "ui/extra.h"
#include "ui/remote.h"
using namespace core;

namespace {
const ui::ExtraPage* page = &ui::kLfoPage;
uint32_t ms = 1000;
bool func;

void later(uint32_t by) {
  for (; by; --by) host_fake_time(true, ++ms * 1000ull), scene::tick(ms);   // (not the LFOs: their dots stand)
}
void sysex(std::vector<uint8_t> m) {
  m.insert(m.begin(), {0xF0, 0x7D, 0x52, 0x54}), m.push_back(0xF7);
  ui::remote_sysex(m.data(), (int)m.size());
}
void select(int t) {
  if (t == 12) return sysex({0x49, 1, 2, 12, 0});
  std::vector<uint8_t> m = {0x49, 1, 2, (uint8_t)t, 0};
  m.resize(m.size() + 12, 'A'), sysex(m);
}
void show(const char* name) {
  ui::Canvas c;
  page->draw(c, 0, 1, ms);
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
int code(const char* n) {
  static const struct { const char* name; int code; } k[] = {{"FUNC", 0x80}, {"NO", 0x45}, {"YES", 0x44}, {"UP", 0x42}, {"DOWN", 0x43},
                                                             {"LEFT", 0x40}, {"RIGHT", 0x41}};
  for (const auto& x : k)
    if (!strcmp(n, x.name)) return x.code;
  int t = 0;
  if (sscanf(n, "T%d", &t) != 1 || t < 1 || t > 16) fprintf(stderr, "no key %s\n", n), exit(1);
  return t - 1;
}
void draw_once() {   // (a page knows the time from its last picture)
  ui::Canvas c;
  page->draw(c, 0, 1, ms);
}
void key(const char* n, bool down) {
  const int c = code(n);
  if (c == 0x80) func = down;
  if (down) page->key(c);
  else if (page->key_up) page->key_up(c);
}
}  // namespace

int main(int argc, char** argv) {
  later(1);
  if (argc > 1) {
    host_set_card(argv[1]);
    if (!engine_begin()) return fprintf(stderr, "no card %s\n", argv[1]), 1;
  }
  sysex({0x35, 1, 0, 40, 1, (uint8_t)ui::kCaps2QpMute});             // the mod says whether the macros are muted
  std::vector<uint8_t> m = {0x33, 1, 0, 12, 0, 0x08};                // BD plays JUNO, no other track a machine of Sidecar's
  for (int t = 1; t < 12; ++t) m.push_back(0), m.push_back(0x7F);
  sysex(m), select(0);
  for (int at : {63, 64}) {                                          // its knobs where the service's JUNO starts them (it holds its
    std::vector<uint8_t> r = {0xF0, 0x7D, 0x52, 0x54, 0x03, 0x08};   // patch's own until they move)
    for (int k = 0; k < 16; ++k) r.push_back((uint8_t)(k ? at : 0)), r.push_back(0);
    r.push_back(0xF7), engine_sysex(r.data(), (int)r.size());
  }
  lfo::load();
  char line[80], a[24], b[16];
  while (fgets(line, sizeof line, stdin)) {
    int x = 0, y = 0;
    if (line[0] == '#' || line[0] == '\n') continue;
    if (sscanf(line, "page %15s", a) == 1) page = !strcmp(a, "MORPH") ? &ui::kMorphPage : !strcmp(a, "INSERT") ? &ui::kInsPage : !strcmp(a, "MASTER") ? &ui::kMasterPage : &ui::kLfoPage;
    else if (sscanf(line, "track %d", &x) == 1) select(x);
    else if (sscanf(line, "press %15s", a) == 1) key(a, true), key(a, false);
    else if (sscanf(line, "down %15s", a) == 1) key(a, true);
    else if (sscanf(line, "up %15s", a) == 1) key(a, false);
    else if (sscanf(line, "turn %d %d", &x, &y) == 2) page->enc(x, y, func);
    else if (sscanf(line, "wait %d", &x) == 1) later((uint32_t)x);
    else if (sscanf(line, "knob %d %15s", &x, b) == 2) scene::qperf(x, 0, strcmp(b, "muted") ? 2 : 6);
    else if (sscanf(line, "show %23s", a) == 1) { show(a); continue; }
    else return fprintf(stderr, "what is: %s", line), 1;
    for (int k = 0; argc > 1 && k < 400; ++k) amp::step(), amp::service(0), amp::service_master();   // loaded, and taken
    later(200);
    draw_once();
  }
  return 0;
}
