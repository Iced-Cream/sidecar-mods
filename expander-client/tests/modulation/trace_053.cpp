// SPDX-License-Identifier: GPL-3.0-or-later
// tests/modulation/trace_053.cpp - what upstream Sidecar 0.5.3 plays in a scenario (check.py), for the MODULATION
// service to be held against. It is built inside a sidecar-firmware checkout, as one of its core tests (check.py --help).
//   trace_053 SCENARIO    "MS VOICE p0 .. p15" (a value x 128) for each voice whose values changed, right after a
//                         report and after each millisecond's tick; first "list VOICE MASK", the list knobs; "line MS TEXT"
//                         what the console answers, "view MS ..." what the XY page shows, "mview MS ..." the MORPH page, "iview MS ..." and "fview MS ..." INSERTS and MASTER, "rytm MS HEX" what goes to the
//                         Rytm for its own parameters, scene and macros (5A 01 02 .. 0A); once the scenario has set one
//                         of the effects, "fx MS I P2..P5", "ins MS CHAIN A1..A4 B1..B4 E1..E4 S1..S6" and
//                         "mfx MS 0 LEV MIX1..B3B", what they play
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <unistd.h>

#include "check.h"
#include "core.h"
#include "hooks.h"
#include "fx/insert.h"
#include "fx/master.h"
#include "fx/out.h"
#include "fx/send_fx.h"
#include "machines.h"
#include "mod/learn.h"
#include "mod/mod.h"
#include "mod/scene.h"
#include "mod/xypad.h"
#include "ui/remote.h"

#include "../../pi/engine/morph_pi.cpp"           // (what the touchscreen's MORPH and XY pages show)
#include "../../pi/engine/xypad_pi.cpp"
#include "insfx_pi.inc"                           // (its INSERTS and MASTER pages: insfx_pi.cpp without the Pi's core_port.h)

using namespace core;

static uint64_t g_us = 1000000;
static float g_said[kVoices][16];
static bool g_any = false, g_outs = false;   // g_outs: the scenario sets a voice's LEV, PAN, WID: "out MS VOICE LEV PAN WID"
static int g_out[kVoices][3];
static bool g_effects = false, g_sends = false;
static void row(int ms, const char* what, int i, int* was, const int* now, int n) {
  if (!memcmp(was, now, (size_t)n * sizeof *now)) return;
  memcpy(was, now, (size_t)n * sizeof *now);
  printf("%s %d %d", what, ms, i);
  for (int k = 0; k < n; ++k) printf(" %d", now[k]);
  printf("\n");
}
static void say_effects(int ms) {
  static int fx_was[2][4], ins_was[ins::kChains][18], mfx_was[11];
  int now[18];
  for (int i = 0; i < 2; ++i) {
    for (int k = 0; k < 4; ++k) now[k] = fx::control.knob[i][2 + k];
    row(ms, "fx", i, fx_was[i], now, 4);
  }
  for (int c = 0; c < ins::kChains; ++c) {
    for (int k = 0; k < 8; ++k) now[k] = ins::control.play[c][k >> 2][k & 3];
    for (int k = 0; k < 4; ++k) now[8 + k] = ins::eq_playing(c, k);
    for (int k = 0; k < 6; ++k) now[12 + k] = ins::sc_playing(c, k);
    row(ms, "ins", c, ins_was[c], now, 18);
  }
  now[0] = master::played_lev();
  for (int k = 0; k < master::kAllSlots; ++k) now[1 + k] = master::played_mix(k);
  row(ms, "mfx", 0, mfx_was, now, 11);
}
static void say_sends(int ms) {
  static int snd_was[fx::kTracks][2], isn_was[kVoices][ins::kBuses];
  int now[3];
  for (int t = 0; t < fx::kTracks; ++t) now[0] = fx::control.send[t][0], now[1] = fx::control.send[t][1], row(ms, "snd", t, snd_was[t], now, 2);
  for (int i = 0; i < kVoices; ++i) {
    for (int b = 0; b < ins::kBuses; ++b) now[b] = ins::control.send[i][b];
    row(ms, "isn", i, isn_was[i], now, ins::kBuses);
  }
}
static void effects() {                              // the scenario's from here on, every knob at 0
  if (g_effects) return;
  g_effects = true;
  for (int i = 0; i < 2; ++i)
    for (int k = 0; k < 4; ++k) fx::set_knob_base(i, 2 + k, 0);
  for (int c = 0; c < ins::kChains; ++c) {
    ins::set_sc_mode(c, sc::kDuck, true);
    for (int k = 0; k < 8; ++k) ins::set_param(c, k >> 2, k & 3, 0);
    for (int k = 0; k < 4; ++k) ins::set_eq(c, k, 0);
    for (int k = 0; k < 6; ++k) ins::set_sc_param(c, k, 0);
  }
  master::set_lev(0);
  for (int k = 0; k < master::kAllSlots; ++k) master::set_mix(k, 0);
}
static void say(int ms) {
  for (int vi = 0; vi < kVoices; ++vi) {
    if (g_any && !memcmp(g_said[vi], (const float*)v[vi].p, sizeof g_said[vi])) continue;
    memcpy(g_said[vi], (const float*)v[vi].p, sizeof g_said[vi]);
    printf("%d %d", ms, vi);
    for (float x : g_said[vi]) printf(" %.3f", x * 128.0f);
    printf("\n");
  }
  g_any = true;
  if (g_effects) say_effects(ms);
  if (g_sends) say_sends(ms);
  for (int vi = 0; vi < kVoices && g_outs; ++vi) {
    const int o[3] = {out::control.lev[vi], out::control.pan[vi], out::control.wid[vi]};
    if (!memcmp(o, g_out[vi], sizeof o)) continue;
    memcpy(g_out[vi], o, sizeof o);
    printf("out %d %d %d %d %d\n", ms, vi, o[0] * 128, o[1] * 128, o[2] * 128);
  }
}
static void report(int vi, bool trig, const int* p) {
  std::vector<uint8_t> m = {0xF0, 0x7D, 0x52, 0x54, (uint8_t)(trig ? 0x04 : 0x03), (uint8_t)(kPlaits | vi)};
  if (trig) m.push_back(60), m.push_back(100);
  for (int k = 0; k < 16; ++k) m.push_back((uint8_t)(p[k] >> 7)), m.push_back((uint8_t)(p[k] & 127));
  m.push_back(0xF7);
  engine_sysex(m.data(), (int)m.size());
}
static void show(int ms, const sidecar_xy_view_t* v) {          // the same words from both sides
  printf("view %d hold %d touch %d active %d at %d %d", ms, v->hold, v->touching, v->active, v->x, v->y);
  for (int k = 0; k < 2 * SXY_SLOTS; ++k)
    if (v->s[k / SXY_SLOTS][k % SXY_SLOTS].name[0])
      printf(" %d:%s=%s%+d", k, v->s[k / SXY_SLOTS][k % SXY_SLOTS].name, v->s[k / SXY_SLOTS][k % SXY_SLOTS].label,
             v->s[k / SXY_SLOTS][k % SXY_SLOTS].depth);
  for (int k = 0; k < 16; ++k) printf(" %s", v->vl[2][k]);
  for (int k = 0; k < 2 * 4; ++k) printf(" %s", v->fl[k / 4][k % 4]);
  for (int k = 0; k < 13 * 12; ++k) printf(" %s", v->il[k / 12][k % 12]);
  printf("\n");
}
static void show_morph(int ms, const sidecar_morph_view_t* v) {
  printf("mview %d fader %d a %d b %d sel %d edit %d locked %d top %d n", ms, v->fader, v->a, v->b, v->sel, v->edit, v->locked, v->top);
  for (int k = 0; k < SMO_SCENES; ++k) printf(" %d", v->nlocks[k]);
  for (int k = 0; k < v->nrows; ++k)
    printf(" | %s=%s %s %d %d..%d%s", v->row[k].name, v->row[k].label, v->row[k].value, v->row[k].v, v->row[k].lo, v->row[k].hi, v->row[k].stale ? " gone" : "");
  printf("\n");
}
static void show_fx(int ms, const sidecar_insfx_view_t* v, const sidecar_mfx_view_t* m) {
  for (int c = 0; c < SIF_CHAINS; ++c)
    for (int s = 0; s < 2; ++s) {
      const sidecar_insfx_slot_t* x = &v->slot[c][s];
      printf("iview %d %d%c %d %s", ms, c, 'A' + s, x->type, x->name);
      for (int k = 0; k < 4; ++k) printf(" | %s %d %d %d %s", x->label[k], x->v[k], x->base[k], x->def[k], x->val[k]);
      printf(" ; %s\n", v->peq[c]);
    }
  for (int i = 0; i < SIF_VOICES; ++i) {
    printf("iview %d out %d %d", ms, i, v->out_route[i]);
    for (int k = 0; k < 3; ++k) printf(" | %d %d %d %s", v->out_v[i][k], v->out_base[i][k], v->out_def[k], v->out_val[i][k]);
    printf("\n");
  }
  printf("iview %d valid %d buses %s %d %s %d %d\n", ms, v->valid, v->bus_fx[0], v->bus_post[0], v->bus_fx[1], v->bus_post[1], v->bus_post[2]);
  printf("fview %d valid %d on %d byp %d mix %d lev %d %d ; %s\n", ms, m->valid, m->on, m->byp, m->mix, m->lev, m->lev_def, m->peq);
  for (int i = 0; i < SMF_SLOTS; ++i) {
    const sidecar_mfx_slot_t* x = &m->slot[i];
    printf("fview %d %d %d %s > %s send %d mix %d %d amp %d pair %d", ms, i, x->type, x->name, x->next, x->send, x->mix, x->mixdef, x->amp, x->pair);
    for (int k = 0; k < 4; ++k) printf(" | %s %d %d %d %s", x->label[k], x->v[k], x->base[k], x->def[k], x->val[k]);
    printf("\n");
  }
}
static int g_now = 0, g_top = 0;
static void out(const uint8_t* m, int n) {
  if (n < 8 || m[4] != 0x5A || m[6] < 2 || m[6] == 7 || m[6] == 8 || m[6] > 10) return;
  printf("rytm %d ", g_now);
  for (int k = 4; k < n - 1; ++k) printf("%02x", m[k]);
  printf("\n");
}
static void box(uint8_t kind, std::vector<uint8_t> d) {         // a message of the Rytm's mod
  std::vector<uint8_t> m = {0xF0, 0x7D, 0x52, 0x54, kind, 1};
  m.insert(m.end(), d.begin(), d.end()), m.push_back(0xF7);
  engine_sysex(m.data(), (int)m.size());
}
static void put_lfo(int i, const lfo::Settings& s) { CHECK(lfo::set(i, s)); }
static bool target(lfo::Settings* s, mod::Tid t) {   // the LFO list's target and parameter of an id
  if (!t) return s->target = 0, true;
  for (int g = 1; g < lfo::kTargets; ++g)
    for (int p = 0; p < lfo::params_of(g); ++p)
      if (lfo::target_ok(0, g) && lfo::tid_of(g, p) == t) return s->target = (uint8_t)g, s->param = (uint8_t)p, true;
  return false;
}

int main(int argc, char** argv) {
  CHECK(argc == 2);
  FILE* f = fopen(argv[1], "r");
  CHECK(f);
  char tmpl[] = "/tmp/modtrace_XXXXXX";
  CHECK(mkdtemp(tmpl));
  CHECK(system((std::string("mkdir -p '") + tmpl + "/Samples'").c_str()) == 0);
  host_set_card(tmpl);
  host_fake_time(true, g_us);
  CHECK(engine_begin());
  const uint8_t pr[] = {0xF0, 0x7D, 0x52, 0x54, 0x10, 'T', 0xF7};
  engine_sysex(pr, sizeof pr);
  for (int i = 0; i < 100000 && project_loading(); ++i) idle_save();
  ui::list_pacing(false);
  hooks.to_rytm = ::out;
  lfo::reset(), scene::reset(), learn::reset(), xypad::reset();
  scene::set_qp_mode(scene::kQpAlways);            // (0.5.3 trusts the mute only after a hello; the scenario says mode 2)
  int zero[16] = {0};
  for (int vi = 0; vi < kVoices; ++vi) report(vi, false, zero);
  for (int vi = 0; vi < kVoices; ++vi) {
    unsigned mask = 0;
    for (int k = 0; k < 16; ++k) mask |= (unsigned)ui::remote_is_list(vi, k) << k;
    printf("list %d %u\n", vi, mask);
  }
  uint64_t t0 = g_us, tick_us = 20833, next = 0;
  bool clk = false;
  int now = 0;
  auto to = [&](int ms) {                            // the ticks of now .. ms - 1
    for (; now < ms; ++now) {
      g_us = t0 + (uint64_t)now * 1000;
      host_fake_time(true, g_us);
      while (clk && next <= g_us) {
        host_fake_time(true, next), fx::clock_in(0xF8), host_fake_time(true, g_us);
        next += tick_us;
      }
      g_now = now;
      mod::tick(now_us());
      say(now);
    }
    g_us = t0 + (uint64_t)now * 1000, host_fake_time(true, g_us);
  };
  char line[400], w[16];
  int ms, a, b, c, d, n;
  while (fgets(line, sizeof line, f)) {
    if (sscanf(line, "%d %15s %n", &ms, w, &n) != 2) continue;
    to(ms);
    const char* q = line + n;
    if (!strcmp(w, "report")) {
      int p[16], k = 0;
      CHECK(sscanf(q, "%d %d%n", &a, &b, &n) == 2);
      for (q += n; k < 16 && sscanf(q, "%d%n", &p[k], &n) == 1; ++k) q += n;
      CHECK(k == 16);
      report(a, b != 0, p), say(now);
    } else if (!strcmp(w, "tgt")) {
      CHECK(sscanf(q, "%d %d", &a, &b) == 2);
      lfo::Settings s = lfo::get(a);
      CHECK(target(&s, (mod::Tid)b));
      put_lfo(a, s);
    } else if (!strcmp(w, "set")) {                  // wave rate sync retrig depth
      CHECK(sscanf(q, "%d %d %d", &a, &b, &c) == 3);
      lfo::Settings s = lfo::get(a);
      if (b == 0) s.wave = (uint8_t)c;
      if (b == 1) s.rate = (uint8_t)c;
      if (b == 2) s.sync = (uint8_t)c;
      if (b == 3) s.retrig = (uint8_t)c;
      if (b == 4) s.depth = (int8_t)c;
      put_lfo(a, s);
    } else if (!strcmp(w, "design")) {
      CHECK(sscanf(q, "%d %d %d %d", &a, &b, &c, &d) == 4);
      lfo::Settings s = lfo::get(a);
      s.step[b] = (int8_t)c, s.shape[b] = (uint8_t)d;
      put_lfo(a, s);
    } else if (!strcmp(w, "lock")) {
      CHECK(sscanf(q, "%d %d %d", &a, &b, &c) == 3 && scene::lock(a, (mod::Tid)b, (uint16_t)c));
    } else if (!strcmp(w, "unlock")) {
      CHECK(sscanf(q, "%d %d", &a, &b) == 2 && scene::unlock(a, (mod::Tid)b));
    } else if (!strcmp(w, "ab")) {
      CHECK(sscanf(q, "%d %d", &a, &b) == 2);
      scene::set_ab(a, b);
    } else if (!strcmp(w, "fader")) {
      CHECK(sscanf(q, "%d %d", &a, &b) == 2);
      scene::set_fader((uint16_t)a, b);
    } else if (!strcmp(w, "qperf")) {
      CHECK(sscanf(q, "%d %d", &a, &b) == 2);
      scene::qperf(a, 0, (uint8_t)b);
    } else if (!strcmp(w, "qmode")) {
      CHECK(sscanf(q, "%d", &a) == 1);
      scene::set_qp_mode(a);
    } else if (!strcmp(w, "hold")) {
      CHECK(sscanf(q, "%d %d", &a, &b) == 2);
      mod::manual((mod::Tid)a, (float)b / 128.0f);
    } else if (!strcmp(w, "midi")) {                 // a controller: its port, status and two bytes
      CHECK(sscanf(q, "%d %d %d %d", &a, &b, &c, &d) == 4);
      learn::midi(a, (uint8_t)b, (uint8_t)c, (uint8_t)d);
    } else if (!strcmp(w, "want")) {                 // (the service's side: the page is on)
    } else if (!strcmp(w, "view")) {
      sidecar_xy_view_t x;
      xypad_pi::FillView(&x, true), show(ms, &x);
    } else if (!strcmp(w, "mwant")) {                // the MORPH page is on, its first row
      CHECK(sscanf(q, "%d", &g_top) == 1);
    } else if (!strcmp(w, "mview")) {
      sidecar_morph_view_t x;
      morph_pi::FillView(&x, g_top), show_morph(ms, &x);
    } else if (!strcmp(w, "fwant")) {
    } else if (!strcmp(w, "fview")) {
      sidecar_insfx_view_t x;
      sidecar_mfx_view_t y;
      insfx_pi::Fill(&x, nullptr), insfx_pi::FillMaster(&y), show_fx(ms, &x, &y);
    } else if (!strcmp(w, "fxline")) {               // a line of those pages' keys, the answer not said
      std::string l(q);
      while (!l.empty() && l.back() == '\n') l.pop_back();
      char o[4000];
      effects();
      CHECK(ins::command(l.c_str(), o, sizeof o) || master::command(l.c_str(), o, sizeof o));
    } else if (!strcmp(w, "line")) {                 // the console's: "line MS ANSWER"
      std::string l(q);
      while (!l.empty() && l.back() == '\n') l.pop_back();
      char o[4000];
      CHECK(learn::command(l.c_str(), o, sizeof o) || xypad::command(l.c_str(), o, sizeof o) ||
            scene::command(l.c_str(), o, sizeof o));
      if (o[0]) printf("line %d %s\n", ms, o);
    } else if (!strcmp(w, "knob")) {                 // a voice's LEV, PAN or WID
      CHECK(sscanf(q, "%d %d %d", &a, &b, &c) == 3);
      out::set_param(a, b, c), g_outs = true;
    } else if (!strcmp(w, "effect")) {               // a send FX's P2 + K
      CHECK(sscanf(q, "%d %d %d", &a, &b, &c) == 3);
      effects(), fx::set_knob_base(a, 2 + b, (uint8_t)c);
    } else if (!strcmp(w, "type")) {                 // a send FX's TYPE
      CHECK(sscanf(q, "%d %d", &a, &b) == 2);
      effects(), fx::set_knob_base(a, 0, (uint8_t)b);
    } else if (!strcmp(w, "chain")) {                // a chain's knob, as kIns counts them
      CHECK(sscanf(q, "%d %d %d", &a, &b, &c) == 3);
      effects();
      if (b < 8) ins::set_param(a, b >> 2, b & 3, c);
      else if (b < 12) ins::set_eq(a, b - 8, c);
      else ins::set_sc_param(a, b - 12, c);
    } else if (!strcmp(w, "bw")) {                   // BASE and WIDTH of a send FX
      CHECK(sscanf(q, "%d %d %d", &a, &b, &c) == 3);
      effects(), ins::set_eq_bw(ins::kBus0 + a, b, c);
    } else if (!strcmp(w, "send")) {                 // Rytm track A's send to FX B
      CHECK(sscanf(q, "%d %d %d", &a, &b, &c) == 3);
      g_sends = true, fx::set_send_base(a, b, (uint8_t)c);
    } else if (!strcmp(w, "level")) {                // voice A's level into bus B
      CHECK(sscanf(q, "%d %d %d", &a, &b, &c) == 3);
      g_sends = true, ins::set_send(a, b, c);
    } else if (!strcmp(w, "mfx")) {
      CHECK(sscanf(q, "%d %d", &a, &b) == 2);
      effects(), a ? master::set_mix(a - 1, b) : master::set_lev(b);
    } else if (!strcmp(w, "note")) {                 // a track of the Rytm's, as its MIDI has it
      CHECK(sscanf(q, "%d", &a) == 1);
      lfo::midi_in((uint8_t)(0x90 | a), 60, 100);
    } else if (!strcmp(w, "kit")) {
      CHECK(sscanf(q, "%d", &a) == 1);
      const uint8_t k[] = {0xF0, 0x7D, 0x52, 0x54, 0x3B, 1, (uint8_t)a, 0xF7};
      engine_sysex(k, sizeof k);
    } else if (!strcmp(w, "rytm")) {                 // a link made anew or not, and the tracks' own machines, 127 none
      CHECK(sscanf(q, "%d%n", &a, &n) == 1);
      std::vector<uint8_t> t = {0, 12};
      for (q += n; sscanf(q, "%d%n", &b, &n) == 1; q += n) t.push_back(b == 127 ? 44 : (uint8_t)b), t.push_back(b == 127 ? kPlaits : 0x7F);
      CHECK(t.size() == 26);
      if (a) box(0x35, {0, 1, 127, 63});
      box(0x33, t);
    } else if (!strcmp(w, "bpm")) {
      CHECK(sscanf(q, "%d", &a) == 1);
      tick_us = 2500000 / a;
    } else if (!strcmp(w, "start")) {
      fx::clock_in(0xFA), clk = true, next = g_us;
    } else if (!strcmp(w, "stop")) {
      fx::clock_in(0xFC), clk = false;
    } else if (!strcmp(w, "end")) {
      break;
    } else {
      CHECK(!"a line this does not know");
    }
  }
  return 0;
}
