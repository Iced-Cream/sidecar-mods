// SPDX-License-Identifier: GPL-3.0-or-later
// tests/play/oracle.cpp - upstream's own sequencer and arpeggiator (sidecar-firmware ace19d7, core/) run over a case, for
// check_play.py: what the Play service is compared with. It links upstream's whole core as upstream's tests do, with the
// notes caught on their way to the machines (README.md has the build line).
//   oracle CASE > LOG
// CASE is described in README.md. LOG, a line an event, H the host frame of the render block it is for:
//   H on V NOTE VEL    a note started on voice V, H off V NOTE   its end, H param V K VALUE   parameter K (0..127.99) moved,
//   H base V K VALUE   where the machine itself holds it, if not at 64
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#include <unistd.h>

#include "arp/arp.h"
#include "core_port.h"
#include "engine.h"
#include "hooks.h"
#include "inst.h"
#include "machines.h"
#include "pool/pool.h"
#include "seq/seq.h"
#include "voices.h"

using namespace core;

namespace {
long long now_h() { return (long long)seq::frames(); }
}  // namespace

#define SEQ_ON _ZN4core4inst6seq_onEiiiRKNS_3seq7PolyCfgE
#define SEQ_OFF _ZN4core4inst7seq_offEii
#define PLAY_ON _ZN4core4inst7play_onEiiiRKNS_3seq7PolyCfgE
#define PLAY_OFF _ZN4core4inst8play_offEii
#define CAT_(a, b) a##b
#define CAT(a, b) CAT_(a, b)
extern "C" {
bool CAT(__real_, PLAY_ON)(int, int, int, const seq::PolyCfg&);
void CAT(__real_, PLAY_OFF)(int, int);
bool CAT(__wrap_, PLAY_ON)(int vi, int note, int vel, const seq::PolyCfg& cfg) {
  printf("%lld on %d %d %d\n", now_h(), vi, note, vel);
  return CAT(__real_, PLAY_ON)(vi, note, vel, cfg);
}
void CAT(__wrap_, PLAY_OFF)(int vi, int note) {
  printf("%lld off %d %d\n", now_h(), vi, note);
  CAT(__real_, PLAY_OFF)(vi, note);
}
// (inst.cpp's seq_on / seq_off, whose own calls the linker does not reroute)
bool CAT(__wrap_, SEQ_ON)(int vi, int note, int vel, const seq::PolyCfg& cfg) {
  return arp::seq_on(vi, note, vel, cfg) || CAT(__wrap_, PLAY_ON)(vi, note, vel, cfg);
}
void CAT(__wrap_, SEQ_OFF)(int vi, int note) {
  if (!arp::seq_off(vi, note)) CAT(__wrap_, PLAY_OFF)(vi, note);
}
}

namespace {
uint64_t g_us = 1000000;
void out(const uint8_t*, int) {}
void sx(uint8_t cmd, std::vector<int> body) {
  std::vector<uint8_t> m = {0xF0, 0x7D, 0x52, 0x54, cmd, 1};
  for (int b : body) m.push_back((uint8_t)b);
  m.push_back(0xF7);
  engine_sysex(m.data(), (int)m.size());
}
std::vector<int> blk4(int64_t frame) {
  uint32_t b = (uint32_t)(frame / 32) & ((1u << 28) - 1);
  return {(int)(b >> 21 & 0x7F), (int)(b >> 14 & 0x7F), (int)(b >> 7 & 0x7F), (int)(b & 0x7F)};
}
void with(std::vector<int>& a, const std::vector<int>& b) { a.insert(a.end(), b.begin(), b.end()); }
void edit(const std::string& line) {
  char b[900];
  if (!seq::command(line.c_str(), b, sizeof b) && !arp::command(line.c_str(), b, sizeof b))
    fprintf(stderr, "oracle: not taken: %s\n", line.c_str()), exit(1);
  fprintf(stderr, "%s -> %s\n", line.c_str(), b);
}
void settle() {
  for (int i = 0; i < 200000 && project_loading(); ++i) idle_save();
  for (int i = 0; i < 200; ++i) idle_save(), seq::idle();
}
struct Cmd {
  int64_t at;
  std::string s;
};
}  // namespace

int main(int argc, char** argv) {
  FILE* f = argc > 1 ? fopen(argv[1], "r") : nullptr;
  if (!f) return 2;
  std::vector<Cmd> cmds;
  int64_t frames = 480000;
  double period = 5760, bpm = 125;
  int vb[12], len = 16, speed = 2;
  for (int& x : vb) x = 0x7F;
  char l[400];
  while (fgets(l, sizeof l, f)) {
    l[strcspn(l, "#\r\n")] = 0;
    long long at;
    int n = 0, t, x;
    if (sscanf(l, "frames %lld", &at) == 1) frames = at;
    else if (sscanf(l, "bpm %lf", &bpm) == 1) period = 48000 * 60 / bpm / 4;
    else if (sscanf(l, "machine %d %i", &t, &x) == 2) vb[t - 1] = x;
    else if (sscanf(l, "scale %d %d", &t, &x) == 2) len = t, speed = x;
    else if (sscanf(l, "%lld %n", &at, &n) == 1 && n) cmds.push_back({at, l + n});
  }
  char tmpl[] = "/tmp/play_oracle_XXXXXX";
  if (!mkdtemp(tmpl) || system(("mkdir -p '" + std::string(tmpl) + "/Samples'").c_str())) return 2;
  host_set_card(tmpl);
  hooks.to_rytm = out;
  host_fake_time(true, g_us);
  if (!engine_begin()) return 2;
  const uint8_t proj[] = {0xF0, 0x7D, 0x52, 0x54, 0x10, 'O', 'R', 'A', 'C', 'L', 'E', 0xF7};
  engine_sysex(proj, sizeof proj);
  settle();
  for (int r = 0; r < 12; ++r)
    if (vb[r] != 0x7F) {
      std::vector<uint8_t> m = {0xF0, 0x7D, 0x52, 0x54, 0x03, (uint8_t)vb[r]};
      for (int k = 0; k < 16; ++k) m.push_back(64), m.push_back(0);
      m.push_back(0xF7);
      engine_sysex(m.data(), (int)m.size());
    }
  sx(0x33, std::vector<int>(vb, vb + 12));
  int tb = (int)(bpm * 120 + 0.5);
  sx(0x2D, {7, tb >> 14, tb >> 7 & 127, tb & 127});
  edit("seq=lat:386");
  // the Rytm: a tick a sixteenth on every track, at the pattern's length, from the start the case names
  bool playing = false;
  int64_t k = 0, t0 = 0, base = 0;   // the step count, the frame of the start, the count at the pattern's start
  int pat = 0;
  float was[kVoices][16];
  for (int vi = 0; vi < kVoices; ++vi) memcpy(was[vi], v[vi].p, sizeof was[vi]);
  size_t c = 0;
  double mult = seq::speed_mult(speed);
  while (now_h() < frames) {
    int64_t h = now_h();
    for (; c < cmds.size() && cmds[c].at <= h; ++c) {
      std::istringstream in(cmds[c].s);
      std::string w;
      in >> w;
      int a = 0, b = 0;
      if (w == "edit") {
        std::getline(in, w);
        edit(w.substr(1));
      } else if (w == "play") {
        std::vector<int> m = {1, 1};
        if (!playing && !(in >> a)) k = base = 0;   // ("play 1": continue)
        for (int vi = 0; vi < kVoices; ++vi)
          for (int q = 0; q < 16; ++q)
            if (v[vi].p[q] != 64) printf("%lld base %d %d %.4f\n", (long long)h, vi, q, v[vi].p[q]);
        t0 = h - (int64_t)(k * period / mult), playing = true;
        with(m, blk4(h)), sx(0x2D, m);
      } else if (w == "stop" || w == "pause") {
        std::vector<int> m = {1, w == "stop" ? 0 : 2};
        playing = false;
        with(m, blk4(h)), sx(0x2D, m);
      } else if (w == "pattern") {   // <now> <next, 127 none>
        in >> a >> b;
        sx(0x2D, {2, a, b});
        if (!playing) pat = a, settle();
      } else if (w == "switch") {    // the queued pattern <to> starts at this frame, a step's
        in >> a;
        std::vector<int> m = {3, pat, a};
        with(m, blk4(h)), sx(0x2D, m);
        pat = a, base = k;
      } else if (w == "master") {    // the pattern's change length in sixteenths
        in >> a;
        sx(0x2D, {4, 127, len & 127, len >> 7, speed, 0, a & 127, a >> 7});
      } else {
        std::vector<int> m;          // <hex of a 2D's body>
        for (int x; sscanf(w.c_str(), "%x", &x) == 1;) {
          m.push_back(x);
          if (!(in >> w)) break;
        }
        sx(0x2D, m);
      }
    }
    if (playing) {
      int64_t tf = t0 + (int64_t)(k * period / mult + 0.5);
      if (tf <= h) {
        std::vector<int> m = blk4(tf);
        m.push_back(12);
        for (int r = 0; r < 12; ++r) with(m, {r, (int)((k - base) % len), len, speed});
        sx(0x2C, m);
        ++k;
      }
    }
    if (h % 48 == 0) seq::tick(now_ms());
    if (h % 480 == 0) idle_save(), seq::idle();
    seq::pre_block();
    for (int vi = 0; vi < kVoices; ++vi)
      for (int q = 0; q < 16; ++q)
        if (v[vi].p[q] != was[vi][q]) printf("%lld param %d %d %.4f\n", (long long)h, vi, q, was[vi][q] = v[vi].p[q]);
    g_us += 250;
    host_fake_time(true, g_us);
  }
  return 0;
}
