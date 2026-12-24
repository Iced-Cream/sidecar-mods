// SPDX-License-Identifier: GPL-3.0-or-later
// tests/library/chop_page_oracle.cpp - upstream 0.5.3's slice editor of CHOP (sidecar-firmware ace19d7, core/ui/page_chop.cpp), drawn by
// its own code with the keys and turns of a script: golden/chop_page.script, which test_chop_page.py plays to the Library service.
// Built as the other oracles (README.md):  build/chop_page_oracle < golden/chop_page.script > golden/chop_page.txt
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "chop/chop.h"
#include "core_port.h"
#include "hooks.h"
#include "engine.h"
#include "machines.h"
#include "msamp/msamp.h"
#include "nmach.h"
#include "ui/extra.h"
#include "ui/remote.h"
#include "voices.h"
using namespace core;

namespace {
const ui::ExtraPage& page = ui::kChopPage;
constexpr int kN = 96000;
int16_t pcm[kN];
uint32_t ms = 1000;
bool func;

// Eight hits of a falling saw, 48 kHz (test_chop_page.py has the same sum)
void sample() {
  for (int n = 0; n < kN; ++n) {
    const int in = n % 12000, hit = n / 12000, left = 9000 - in;
    pcm[n] = left > 0 ? (int16_t)((n * (37 + 11 * hit) % 2001 - 1000) * (left >> 4) / 24) : 0;
  }
}
void later(uint32_t by) {
  for (; by; --by) {
    for (int k = 0; k < 16 && (nm::step() || msamp::step()); ++k) {}
    float out[48] = {};
    chop::render_add(0, out, 48);
    host_fake_time(true, ++ms * 1000ull);
  }
}
void sysex(std::vector<uint8_t> m) {
  m.insert(m.begin(), {0xF0, 0x7D, 0x52, 0x54}), m.push_back(0xF7);
  ui::remote_sysex(m.data(), (int)m.size());
}
void picture(ui::Canvas& c) { page.draw(c, 0, 1, ms); }
void show(const char* name) {
  ui::Canvas c;
  picture(c);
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
                                                             {"LEFT", 0x40}, {"RIGHT", 0x41}, {"PAGE", 0x84}};
  for (const auto& x : k)
    if (!strcmp(n, x.name)) return x.code;
  if (!strncmp(n, "PUSH", 4)) return 0x70 + n[4] - 'A';
  int t = 0;
  if (sscanf(n, "T%d", &t) != 1 || t < 1 || t > 16) fprintf(stderr, "no key %s\n", n), exit(1);
  return t - 1;
}
void key(const char* n, bool down) {
  const int c = code(n);
  if (c == 0x80) func = down;
  else if (down) page.key(c);
  else if (page.key_up) page.key_up(c);
}
}  // namespace

int main() {
  sample();
  hooks.to_rytm = [](const uint8_t*, int) {};
  host_fake_time(true, ms * 1000ull), voices_init(), nm::begin(true);
  later(1);
  std::vector<uint8_t> r = {0xF0, 0x7D, 0x52, 0x54, 0x03, kChopMachine};
  for (int k = 0; k < 16; ++k) r.push_back((uint8_t)(k == 1 || k == 8 ? 1 : k == 2 ? 64 : k == 7 ? 127 : 0)), r.push_back(0);
  r.push_back(0xF7), engine_sysex(r.data(), (int)r.size());
  std::vector<uint8_t> m = {0x33, 1, 0, 12, 33, kChopMachine};       // BD plays CHOP, no other track a machine of Sidecar's
  for (int t = 1; t < 12; ++t) m.push_back(0), m.push_back(0x7F);
  sysex({0x30, 1, 0, 1, 0});
  ui::remote_tick(ms), sysex(m);
  if (!chop::use_buffer(0, pcm, kN, 1, 48000)) return fprintf(stderr, "no buffer\n"), 1;
  later(100);
  char line[200], a[16];
  while (fgets(line, sizeof line, stdin)) {
    int x = 0, y = 0;
    if (line[0] == '#' || line[0] == '\n') continue;
    if (sscanf(line, "open %d", &x) == 1) ui::chop_page_open(x), ui::remote_tick(ms);
    else if (sscanf(line, "lat %d", &x) == 1) chop::set_latency(x);
    else if (sscanf(line, "press %15s", a) == 1) key(a, true), key(a, false);
    else if (sscanf(line, "down %15s", a) == 1) key(a, true);
    else if (sscanf(line, "up %15s", a) == 1) key(a, false);
    else if (sscanf(line, "turn %d %d", &x, &y) == 2) page.enc(x, y, func);
    else if (sscanf(line, "wait %d", &x) == 1) later((uint32_t)x);
    else if (sscanf(line, "show %15s", a) == 1) { show(a); continue; }
    else return fprintf(stderr, "what is: %s", line), 1;
    later(strncmp(line, "wait", 4) ? 200 : 0);
    ui::Canvas c;                                                    // (a page knows the time from its last picture)
    picture(c);
  }
  return 0;
}
