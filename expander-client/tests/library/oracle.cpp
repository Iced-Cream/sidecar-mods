// SPDX-License-Identifier: GPL-3.0-or-later
// tests/library/oracle.cpp - upstream Sidecar 0.5.3's own POOL lists (core/lib/pools.cpp) behind the script lines of
// pools_script.py: reads lines from stdin, answers each with one line. The card is a folder, argv[1], that pools_script.py
// made; the scaffolding is upstream's core/tests/test_pools.cpp's.
//   pool...          a console line -> its answer
//   bank LIST BANK   -> pools::bank_json
//   play 0|1         the box's transport
//   sel ROW          a voice with a GRANULAR has this row of SAMPLES
//   project KEY      another project, its lists read
// The voice's machine reports its row after every line, and a row counts as seen playing when it holds something then, as
// voices.cpp has it for DSP SAMPLE.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

#include "lib/library.h"
#include "lib/pools.h"
#include "lib/srclib.h"
#include "msamp/cardq.h"
#include "platform.h"
#include "voices.h"

using namespace core;

static uint64_t g_us = 50000000;
static bool g_play = false;

static void run(int ms) {
  for (int i = 0; i < ms; ++i) {
    for (int k = 0; k < 8 && (pools::step() || srclib::step()); ++k) {}
    if (cardq::worker())
      for (int k = 0; k < 8 && cardq::service(); ++k) {}
    g_us += 1000;
    host_fake_time(true, g_us);
  }
}

int main(int, char** argv) {
  host_set_card(argv[1]);
  host_fake_time(true, g_us);
  card_ok = true;
  cardq::reset();
  cardq::set_worker(true);
  lib::begin(true);
  srclib::begin(true);
  pools::set_playing_fn([] { return g_play; });
  pools::begin(true);
  for (int i = 0; i < 200000 && (i < 50 || lib::busy() || lib::stats().state != lib::kReady); ++i) lib::step();
  run(5);
  std::string line;
  static char out[262144];
  int sel = pools::code(7, 11);   // a GRANULAR's SRC until it is turned: H011, PAD
  v[0].gr = true;
  pools::voice_on(pools::kSamples, 0, sel);
  auto report = [&] {
    if (sel >= 0 && pools::at(pools::kSamples, sel).type > pools::kOff && !pools::used(pools::kSamples, sel)) pools::seen(pools::kSamples, sel);
  };
  while (std::getline(std::cin, line)) {
    out[0] = 0;
    char a[32], b[32];
    if (sscanf(line.c_str(), "bank %31s %31s", a, b) == 2) {
      pools::bank_json(pools::list_of_tag(a), b[0] - 'A', out, sizeof out);
    } else if (sscanf(line.c_str(), "play %31s", a) == 1) {
      g_play = a[0] == '1';
    } else if (sscanf(line.c_str(), "sel %31s", a) == 1) {
      pools::parse_row(a, &sel);
      pools::voice_on(pools::kSamples, 0, sel);
    } else if (sscanf(line.c_str(), "project %31s", a) == 1) {
      run(2500);
      snprintf(core::project, sizeof core::project, "%s", a);
      for (int i = 0; i < 2000 && (!pools::ready() || strcmp(pools::project(), a)); ++i) run(1);
    } else {
      pools::command(line.c_str(), out, 1000);
      for (int i = 0; i < 400 && (pools::pending() || pools::filling()); ++i) run(1);
    }
    report();
    run(3);
    printf("= %s\n", out);   // (upstream's log goes to stdout or stderr as it likes)
    fflush(stdout);
  }
  return 0;
}
