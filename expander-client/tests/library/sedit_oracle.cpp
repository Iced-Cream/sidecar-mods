// SPDX-License-Identifier: GPL-3.0-or-later
// tests/library/sedit_oracle.cpp - upstream Sidecar 0.5.3's own sample editor (core/samp/sedit.cpp) behind console lines:
// reads them from stdin ("sedit=..", "pool=.."), runs each until the editor rests, and answers with one line: a pool line's
// answer; the editor's status and a checksum of its outline. The card is a folder, argv[1]. The scaffolding is upstream's
// core/tests/test_sedit.cpp's. test_sedit.py compares it with LIBRARY's.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

#include "engine.h"
#include "hooks.h"
#include "lib/library.h"
#include "lib/pools.h"
#include "msamp/cardq.h"
#include "nmach.h"
#include "samp/sedit.h"

using namespace core;

static uint64_t g_us = 1000000;
static void pass() {
  host_card_core(3);
  for (int k = 0; k < 4 && nm::step(); ++k) {}
  host_card_core(0);
  for (int k = 0; k < 16 && cardq::service(); ++k) {}
  host_card_core(3);
  for (int k = 0; k < 4 && lib::step(); ++k) {}
  host_fake_time(true, g_us += 1000);
}

int main(int, char** argv) {
  setenv("CORE_POOL_RAM_MB", "160", 1);
  host_set_card(argv[1]);
  host_fake_time(true, g_us);
  hooks.to_rytm = [](const uint8_t*, int) {};
  cardq::reset();
  cardq::set_worker(true);
  if (!engine_begin() || !card_ok) return 1;
  snprintf(core::project, sizeof core::project, "LIVE");
  lib::begin(true);
  for (int i = 0; i < 200000 && (i < 50 || lib::busy() || lib::stats().state != lib::kReady); ++i) pass();
  for (int i = 0; i < 4000 && !(pools::ready() && !strcmp(pools::project(), "LIVE")); ++i) pass();
  std::string line;
  static char out[8192];
  static sedit::View v;
  while (std::getline(std::cin, line)) {
    out[0] = 0;
    if (!strncmp(line.c_str(), "pool", 4)) {
      if (!nm::command(line.c_str(), out, sizeof out)) snprintf(out, sizeof out, "?");
      for (int i = 0; i < 200; ++i) pass();
    } else {
      sedit::command(line.c_str(), out, sizeof out);
      do {
        for (int i = 0; i < 50; ++i) pass();   // (and the outline)
        sedit::view(&v);
      } while (v.st == sedit::kLoading || v.st == sedit::kBusy || v.st == sedit::kSaving);
      uint32_t h = 2166136261u;
      for (const int16_t* p : {v.lo, v.hi})
        for (int k = 0; k < sedit::kCols; ++k) h = (h ^ (uint16_t)p[k]) * 16777619u;
      if (!strncmp(out, "sedit: st=", 10)) sedit::command("sedit", out, sizeof out), snprintf(out + strlen(out), 32, " outline=%08x", v.st == sedit::kClosed ? 0 : h);
    }
    for (char* p = out; *p; ++p)
      if (*p == '\n') *p = ' ';
    printf("%s\n", out);
    fflush(stdout);
  }
}
