// SPDX-License-Identifier: GPL-3.0-or-later
// tests/library/pages_oracle.cpp - upstream 0.5.3's SIDECAR, SYSTEM, USER SLOTS, SAMPLE and AUTO pages (sidecar-firmware ace19d7, core/ui), drawn by
// its own code with what test_pages.py gives the Library: golden/pages.txt, a line a picture, its name and its rows. Built as
// the other oracles (README.md):  build/pages_oracle > golden/pages.txt
#include <stdio.h>
#include <string.h>

#include <vector>

#include "fx/send_fx.h"
#include "core_port.h"
#include "hooks.h"
#include "machines.h"
#include "samp/autosamp.h"
#include "samp/sampler.h"
#include "ui/extra.h"
#include "ui/remote.h"
using namespace core;

namespace {
void show(const char* name, const ui::Canvas& c) {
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
void machines(const std::vector<int>& vb, const std::vector<int>& rytm) {   // the Rytm's 33: machine and voice byte of all tracks
  std::vector<uint8_t> m = {0xF0, 0x7D, 0x52, 0x54, 0x33, 1, 0, 12};
  for (int t = 0; t < 12; ++t) m.push_back((uint8_t)rytm[t]), m.push_back((uint8_t)vb[t]);
  m.push_back(0xF7);
  ui::remote_sysex(m.data(), (int)m.size());
}
void fx_is(int s, int type, int post) { fx::control.knob[s][0] = (uint8_t)type, fx::control.knob[s][1] = post ? 127 : 0; }
void status(const char* name, int which) {
  ui::Canvas c;
  ui::remote_render(which ? 4 : 0, 0, nullptr, c);
  show(name, c);
}

struct Pack { const char *id, *name; };
const Pack kMachines[] = {{"org.synth", "SYNTH"}, {"org.drum", "DRUM"}}, kEffects[] = {{"org.echo", "ECHO"}};
const char *slot_id[5] = {"org.synth", "", "gone.one", "", ""}, *slot_name[5] = {"SYNTH", "---", "!GONE", "---", "---"};
bool entry(const Pack* p, int n, int i, char* name, int cap, const char** id) {
  if (i < 0 || i >= n) return false;
  snprintf(name, (size_t)cap, "%s", p[i].name), *id = p[i].id;
  return true;
}
const ui::RemoteSlots kSlots = {
    [] { return 2; }, [](int i, char* n, int cap, const char** id) { return entry(kMachines, 2, i, n, cap, id); },
    [](int s, char* n, int cap) { snprintf(n, (size_t)cap, "%s", slot_name[s]); return slot_id[s]; },
    [](const char* c, char* out, int cap) {
      if (strcmp(c, "um=assign:2:org.drum")) return false;
      slot_id[1] = "org.drum", slot_name[1] = "DRUM...";
      snprintf(out, (size_t)cap, "U2 = org.drum");
      return true;
    },
    [] { return 1; }, [](int i, char* n, int cap, const char** id) { return entry(kEffects, 1, i, n, cap, id); },
    [](int, char* n, int cap) { snprintf(n, (size_t)cap, "---"); return ""; }};
uint32_t ms = 1000;
void slots(const char* name) {
  ui::Canvas c;
  ui::kSlotsPage.draw(c, 0, 1, ms);
  show(name, c);
  ms += 100;
}
// The sampler's pages after some of the console's words
void sampled(const char* name, const ui::ExtraPage& x, std::initializer_list<const char*> words) {
  char out[600];
  for (const char* w : words) (&x == &ui::kSampPage ? samp::command : samp::asamp_command)(w, out, sizeof out);
  ui::Canvas c;
  x.draw(c, 0, 1, ms);
  show(name, c);
  ms += 100;
}
void key(int k) { ui::kSlotsPage.key(k); }
}  // namespace

int main() {
  fx::control.route = fx::kRouteSlot;
  machines(std::vector<int>(12, 0x7F), std::vector<int>(12, 0));
  fx_is(0, 0, 0), fx_is(1, 0, 0);
  status("nothing", 0);
  // BD SD RS CP BT LT MT HT CH OH CY CB: RS none and CP JUNO on one voice, MT 6-OP FM before HT PLAITS, CH SAMPLER, OH DSP SAMPLE, CY MIDI
  machines({0x00, 0x02 | 0x08, 0x7F, 0x07 | 0x08, 0x01 | 0x10, 0x03 | 0x28, 0x05 | 0x48, 0x05, 0x04 | 0x20, 0x04 | 0x20, 0x06, 0x06 | 0x50},
           {0, 0, 0, 0, 0, 0, 0, 0, kRytmSampler, 0, kRytmMidi, 0});
  fx_is(0, 8, 0), fx_is(1, 3, 1);
  status("tracks", 0);
  machines({0x40, 0x02 | 0x70, 0x07 | 0x20, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F}, std::vector<int>(12, 0));
  fx_is(0, 65, 1), fx_is(1, 18, 0);
  status("user", 0);
  ui::remote_pair_code("1234 5678");
  status("code", 0);
  ui::RemoteStatus st = {-1, 0, {-1, -1, -1}, 1, 0, 0, 2, {192, 168, 1, 20}, {"SYNTH", "---", "!GONE", "---", "---"}};
  ui::remote_status(st);
  status("system", 1);
  st.rec = 3, st.rec_secs = 61;
  ui::remote_status(st);
  status("recording", 1);

  ui::remote_slots(&kSlots);
  slots("slots");
  key(0x43), ui::kSlotsPage.enc(1, 8, false);
  slots("slots-pick-1");
  ms += 400, host_fake_time(true, ms * 1000ull), ui::kSlotsPage.enc(1, 8, false);
  slots("slots-pick-2");
  key(0x44);
  slots("slots-set");
  ms += 3000;
  for (int k = 0; k < 5; ++k) key(0x43);
  slots("slots-effects");

  const ui::ExtraPage &s1 = ui::kSampPage, &s2 = ui::kAutoPage;
  sampled("sample", s1, {});
  sampled("sample-thr", s1, {"samp=src:main", "samp=start:thr:-24", "samp=len:8", "samp=slices:grid:8"});
  sampled("sample-voice", s1, {"samp=src:voice:3", "samp=start:play", "samp=len:0", "samp=slices:off"});
  sampled("sample-track", s1, {"samp=src:track:6", "samp=start:bar", "samp=slices:grid:16"});
  sampled("auto-fm", s2, {});
  sampled("auto-juno", s2, {"asamp=src:juno:10", "asamp=notes:c2:c5:3", "asamp=vel:60,120", "asamp=rr:2", "asamp=hold:12000", "asamp=loop:off"});
  sampled("auto-voice", s2, {"asamp=src:voice:3", "asamp=loop:on", "asamp=tail:1000"});
  sampled("auto-track", s2, {"asamp=src:track:4"});
  sampled("auto-ext", s2, {"asamp=src:ext:dev:5:l"});
  sampled("auto-many", s2, {"asamp=notes:0:127:1", "asamp=vel:20,40,60,120"});
  return 0;
}
