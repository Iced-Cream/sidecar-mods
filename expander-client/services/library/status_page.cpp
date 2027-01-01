// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/status_page.cpp - see status_page.h.
#include "status_page.h"

#include <string.h>

#include "chop_page.h"
#include "machines.h"
#include "touch.h"
#include "../common/look.h"
#include "../common/send_names.h"
#include "slots_page.h"
#include "ui/widgets.h"

using namespace core;

namespace {
constexpr int kFromMod = 0x3FFF;
constexpr int kYes = 0x44;
constexpr int kFx = 2, kFirstUser = send_names::kFirstUser;
constexpr uint8_t kNoMachine = 0x7F, kMidi = 0x01, kSampler = 0x21;
constexpr uint32_t kSay = 2 + kVoices + 2 * kFx + 5;

struct Told {
  uint8_t machine[kVoices];
  uint8_t track[req::kTracks];
  bool tracks;                               // it said those too
  struct Fx {
    uint8_t type, post;
  } fx[kFx];
  uint32_t ip;
};
Told now_;
recorder::Recorder* rec_;
const outside::Outside* out_;
const sdtest::Test* card_;
struct { int8_t track; bool here; } key_;    // where the keyboards' last key went, as PLAY says; track -1 none yet
uint8_t held_[req::kTracks];                 // PLAY's: the instances that a held note sounds on
bool held_said_;
uint32_t blocks_;                            // of the box's sound, when they last moved
uint64_t moved_;                             // 0: they never did
bool sounds(const struct exb_board& b) {     // it runs: a figure comes once a second
  const uint64_t now = exb_now();
  if (b.blocks != blocks_) blocks_ = b.blocks, moved_ = now;
  return moved_ && now - moved_ < 2500000;
}

// What each of upstream's voices takes: its tracks' machines and their insert chains (upstream's render of a voice has both), in
// thousandths of one render core over the runtime's last second
struct { int load[kVoices]; bool muted[kVoices]; uint64_t at; } uses_;

// LIVE IN's own word (../livein/livein_svc.cpp), by its instance
struct Live { uint16_t who; int16_t db10; bool any, open, muted; } live_[req::kTracks];

const char* machine(uint8_t m) {
  return m == kNoMachine ? "-" : machine_short(status_page::code_of(m));
}
const char* type_name(int t, char* b, int cap) {
  if (const char* n = send_names::builtin(t)) return n;
  if (t < kFirstUser || t >= kFirstUser + user::kFx) return "?";
  char nm[16];
  if (slots_page::shown(user::kU + t - kFirstUser, nm, sizeof nm)[0]) sniprintf(b, cap, "%.12s", nm);
  else sniprintf(b, cap, "UFX%d", t - kFirstUser + 1);
  return b;
}

int percent(int16_t load) { return load < 0 ? -1 : (load + 5) / 10; }

void sidecar(ui::Canvas& c, int page, int npages, uint32_t) {
  using namespace ui;
  static const char* const kTrack[kVoices] = {"BD", "SD", "RS", "BT", "LT", "MT", "CH", "CY"};
  char b[kTextLen + 1];
  c.clear();
  header(c, kStatusTitle, page, npages, nullptr);
  for (int n = 0; n < kVoices; ++n) {
    const int x = 32 * (n & 3), y = 13 + 11 * (n >> 2);
    c.fill(Rect{(int16_t)x, (int16_t)(y - 1), 10, 7}, kOn);
    c.put_text(kSlotFree + 2 * n, kRSmall, x + 1, y, kTrack[n], kTextInvert);
    c.put_text(kSlotFree + 2 * n + 1, kRSmall, x + 21, y, machine(now_.machine[n]), kAlignCentre);
  }
  for (int s = 0; s < kFx; ++s) {
    const int y = 38 + 9 * s, t = now_.fx[s].type;
    char nm[16];
    c.fill(Rect{1, (int16_t)(y - 1), 17, 7}, kOn);
    sniprintf(b, sizeof b, "FX%d", s + 1);
    c.put_text(kSlotFree + 16 + 3 * s, kRSmall, 2, y, b, kTextInvert);
    c.put_text(kSlotFree + 17 + 3 * s, kRSmall, 24, y, type_name(t, nm, sizeof nm));
    c.put_text(kSlotFree + 18 + 3 * s, kRSmall, 126, y, !t ? nullptr : now_.fx[s].post ? "POST" : "PRE", kAlignRight);
  }
  if (remote_pair_code_now()[0]) {
    sniprintf(b, sizeof b, "PAIR %s", remote_pair_code_now());
    c.put_text(kSlotFree + 22, kRSmall, 64, 31, b, kAlignCentre);
  }
  if (status_page::keyboard(b, sizeof b)) footer(c, b);
  else footer(c, "YES: MENU  NO: LEAVE");
}

void system(ui::Canvas& c, int page, int npages, uint32_t) {
  using namespace ui;
  char b[kTextLen + 1];
  c.clear();
  header(c, "SYSTEM 0.5.3", page, npages, nullptr);
  for (int u = 0; u < user::kU; ++u) {
    char nm[16];
    slots_page::shown(u, nm, sizeof nm);
    sniprintf(b, sizeof b, "U%d %.8s", u + 1, nm);
    c.put_text(kSlotFree + u, kRSmall, 2 + 64 * (u & 1), 12 + 8 * (u >> 1), b);
  }
  const recorder::Shown r = rec_->shown();
  const int state = r.state + kRecIdle;
  if (state == kRecRecording) {
    const unsigned long s = r.frames / 48000;
    c.fill(Rect{66, 29, 3, 3}, kOn);
    sniprintf(b, sizeof b, "REC %lu:%02lu", s / 60, s % 60);
    c.put_text(kSlotFree + 5, kRSmall, 71, 28, b);
  } else {
    c.put_text(kSlotFree + 5, kRSmall, 66, 28, !r.ready ? "REC OFF" : state == kRecArmed ? "REC ARM" : state == kRecIdle ? "REC IDLE" : "REC");
  }
  const struct exb_board bd = status_page::board();
  c.put_text(kSlotFree + 6, kRSmall, 2, 37, sounds(bd) ? "OB OK" : "OB STOP");
  sniprintf(b, sizeof b, "UND %lu", (unsigned long)bd.underruns);
  c.put_text(kSlotFree + 7, kRSmall, 44, 37, b);
  card_->line(b, sizeof b);
  c.put_text(kSlotFree + 11, kRSmall, 86, 37, b);
  for (int k = 0; k < 3; ++k) {
    const Rect o = {(int16_t)(2 + 42 * k), 46, 18, 5};
    const int pct = percent(bd.load[k + 1]);           // (core 0 takes the interrupts)
    c.rect(o, kOn);
    if (pct >= 0) {
      if (const int w = pct * (o.w - 2) / 100) c.fill(Rect{(int16_t)(o.x + 1), (int16_t)(o.y + 1), (int16_t)w, 3}, kOn);
      sniprintf(b, sizeof b, "%d%%", pct);
    } else {
      c.dither(Rect{(int16_t)(o.x + 1), (int16_t)(o.y + 1), (int16_t)(o.w - 2), 3});
      strcpy(b, "-");
    }
    c.put_text(kSlotFree + 8 + k, kRSmall, o.x + o.w + 2, 46, b);
  }
  const uint32_t a = now_.ip;
  static const char* const kVia[] = {"ETH", "WIFI", "USB"};
  const char* const via = bd.net && bd.via < 3 ? kVia[bd.via] : "NET";
  if (a) sniprintf(b, sizeof b, "%s UP %lu.%lu.%lu.%lu", via, (unsigned long)(a >> 24), (unsigned long)(a >> 16 & 255), (unsigned long)(a >> 8 & 255), (unsigned long)(a & 255));
  else sniprintf(b, sizeof b, bd.net == EXB_NET_UP ? "%s UP, NO ADDRESS" : bd.net ? "NET DOWN" : "NET -", via);
  footer(c, b);
}
bool sidecar_key(int k) { return k == kYes ? ui::menu_open(), true : false; }

// All the knobs are theirs and do nothing, as upstream's
const ui::ExtraPage kSidecarX = {ui::kStatusTitle, nullptr, sidecar, nullptr, sidecar_key, 0xFF};
const ui::ExtraPage kSystemX = {"SYSTEM", nullptr, system, nullptr, nullptr, 0xFF};
}  // namespace

namespace status_page {
void begin(recorder::Recorder* r, const outside::Outside* o, const sdtest::Test* t) {
  rec_ = r, out_ = o, card_ = t;
  key_ = {-1, false}, held_said_ = false;
  now_ = {}, blocks_ = 0, moved_ = 0, uses_ = {};
  for (Live& l : live_) l = {0xFFFF, 0, false, false, false};
  memset(now_.machine, kNoMachine, sizeof now_.machine);
}
bool msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (who != kFromMod || n < kSay || d[0] != 'P' || d[1] != 'T') return false;
  memcpy(now_.machine, d + 2, kVoices);
  for (int s = 0; s < kFx; ++s) now_.fx[s] = {d[2 + kVoices + 2 * s], d[3 + kVoices + 2 * s]};
  const uint8_t* a = d + 2 + kVoices + 2 * kFx;
  now_.ip = 0, pages::changed();
  for (int k = 0; k < 5; ++k) now_.ip |= (uint32_t)(a[k] & 127) << (7 * k);
  now_.tracks = n >= kSay + req::kTracks;
  if (now_.tracks) memcpy(now_.track, d + kSay, req::kTracks);
  return true;
}
bool from_play(uint16_t who, const uint8_t* d, uint32_t n) {
  if (who == kFromMod || n < 2 || d[0] != 'K') return false;
  if (d[1] == 'N' && n >= 4 && d[2] < req::kTracks) key_ = {(int8_t)d[2], d[3] != 0}, pages::changed();
  else if (d[1] == 'I' && n >= 2 + req::kTracks) memcpy(held_, d + 2, sizeof held_), held_said_ = true;
  else return false;
  return true;
}
bool keyboard(char* b, int cap) {            // upstream's core/keys.cpp line(), less the keyboard's name
  static const char* const kName[req::kTracks] = {"BD", "SD", "RS", "CP", "BT", "LT", "MT", "HT", "CH", "OH", "CY", "CB"};
  if (key_.track < 0) return false;
  sniprintf(b, cap, "KEYS > %s %s", kName[key_.track], key_.here ? "POLY" : "RYTM");
  return true;
}
bool live(uint16_t who, const uint8_t* d, uint32_t n) {
  if (who == kFromMod || n < 6 || d[0] != 'L' || d[1] != 'S') return false;
  for (Live& l : live_)
    if (l.who == who) l.db10 = (int16_t)(d[2] | d[3] << 8), l.open = d[4], l.muted = d[5], l.any = true;
  return true;
}
struct exb_board board() {
  struct exb_board b;
  if (exb_board(&b) == 0) return b;
  b = {}, b.temp_c = -1;
  for (auto& l : b.load) l = -1;
  return b;
}
bool plays(int voice) { return now_.machine[voice & 7] != kNoMachine; }
uint8_t machine_of(int voice) { return now_.machine[voice & 7]; }
bool machine_on(int track, uint8_t* flag) {
  if (now_.tracks) *flag = now_.track[track];
  return now_.tracks;
}
int code_of(uint8_t flag) { return flag == kMidi ? kMidiMachine : flag == kSampler ? kSmplMachine : flag; }
static const uint8_t kOutput[kVoices] = {0, 3, 1, 4, 6, 5, 7, 2};   // of upstream's voices BD BT SD LT CH/OH MT/HT CY/CB RS/CP

static void uses(uint64_t now) {
  if (uses_.at && now - uses_.at < 1000000) return;
  uses_.at = now;
  for (int n = 0; n < kVoices; ++n) uses_.load[n] = 0, uses_.muted[n] = false;
  const auto add = [](int n, int r, int part) {
    int first, count;
    if (exb_part(r, part, &first, &count) != 0) return;
    for (int i = first; i < first + count; ++i) {
      struct exb_usage u;
      if (exb_usage(i, &u) != 0) continue;
      if (u.load > 0) uses_.load[n] += u.load;
      uses_.muted[n] |= u.muted != 0;
    }
  };
  for (int n = 0; n < kVoices; ++n)
    for (int t = 0; t < req::kTracks; ++t) {
      if (chop_page::output_of(t) != kOutput[n]) continue;
      for (int p = 0; p < voices::kParts; ++p) add(n, t, p);
      add(n, req::kInsert + t, 0);
    }
}

// Upstream's core/livein/livein.cpp status_short
static void live_name(int out, bool runs, char* b, int cap) {
  for (int t = 0; t < req::kTracks; ++t) {
    uint8_t flag = 0;
    if (chop_page::output_of(t) != out || (machine_on(t, &flag) && code_of(flag) != kLiveMachine)) continue;
    const int inst = touch_voice::inst_of(t, kLiveMachine);
    if (inst < 0) continue;
    Live& l = live_[t];
    if (l.who != inst) l = {(uint16_t)inst, 0, false, false, false};
    const uint8_t q[3] = {'V', 'L', (uint8_t)(look::kTouch | (l.any ? 0 : look::kAll))};
    exb_send(inst, EXB_EV_MSG, 0, 0, q, sizeof q, 0);
    if (!runs) return void(sniprintf(b, cap, "LIVE NO IN"));
    if (!l.any) return;                      // (its name alone, until it has answered)
    if (l.muted) return void(sniprintf(b, cap, "LIVE MUTED"));
    if (!l.open) return void(sniprintf(b, cap, "LIVE GATED"));
    return void(sniprintf(b, cap, "LIVE %dDB", l.db10 <= -990 ? -99 : (l.db10 - 5) / 10));
  }
}

void figures(txt::Out* o) {
  const struct exb_board b = board();
  const int cores = b.cores < 8 ? b.cores : 8;
  o->raw("{\"engine\":{\"cores\":[");
  for (int c = 0; c < cores; ++c) {
    if (c) o->ch(',');
    if (b.load[c] < 0) o->raw("null");
    else o->num((uint32_t)b.load[c] / 10).ch('.').num((uint32_t)b.load[c] % 10);
  }
  o->raw("],\"blockMax\":").num(b.block_max_us).raw(",\"passMax\":").num(b.pass_us).raw(",\"budget\":").num(b.block_us);
  o->raw("},\"underruns\":").num(b.underruns);
  if (b.card_mb) o->raw(",\"sd\":{\"freeMB\":").num(b.card_free_mb).raw(",\"totalMB\":").num(b.card_mb).ch('}');
  o->ch('}');
}
void json(txt::Out* o) {
  const auto name = [](uint8_t flag) { return flag == kNoMachine ? "RYTM" : user_slot_of(code_of(flag)) >= 0 ? "USER" : machine(flag); };
  o->raw("{\"machines\":[");
  for (int n = 0; n < kVoices; ++n) o->raw(n ? "," : "").json(name(now_.machine[kOutput[n]]));
  o->raw("],\"src\":[");
  for (int t = 0; t < req::kTracks; ++t) {
    o->raw(t ? ",{\"m\":" : "{\"m\":").json(now_.tracks ? name(now_.track[t]) : "?").raw(",\"vb\":");
    (now_.tracks ? o->num(now_.track[t]) : o->raw("-1")).ch('}');
  }
  o->raw("]}");
}
void home(dpy::Status* v) {                  // upstream's pi/engine/kernel.cpp UiStatus
  for (int n = 0; n < kVoices; ++n) {
    const uint8_t m = now_.machine[kOutput[n]];
    if (m != kNoMachine) sniprintf(v->track[n], sizeof v->track[n], "%s", user_slot_of(code_of(m)) >= 0 ? "USER" : machine(m));
  }
  uses(exb_now());
  for (int n = 0; n < kVoices; ++n) v->s.vload[n] = uses_.load[n], v->s.vmuted[n] = uses_.muted[n];
  char nm[16];
  for (int s = 0; s < kFx; ++s)
    sniprintf(v->s.fx_type[s], sizeof v->s.fx_type[s], "%s", type_name(now_.fx[s].type, nm, sizeof nm)), v->s.fx_post[s] = now_.fx[s].post;
  for (int u = 0; u < user::kU; ++u) {
    char* const to = v->s.uslot[u];
    slots_page::shown(u, nm, sizeof nm);
    const size_t n = strlen(nm);
    sniprintf(to, sizeof v->s.uslot[u], "%s", nm);
    v->s.uslot_state[u] = nm[0] == '-' ? 0 : nm[0] == '!' ? 2 : n > 3 && !strcmp(nm + n - 3, "...") ? 6 : 1;   // rmp_slot_state's
  }
  if (const uint32_t a = now_.ip) sniprintf(v->s.ip, sizeof v->s.ip, "%u.%u.%u.%u", (unsigned)(a >> 24), (unsigned)(a >> 16 & 255), (unsigned)(a >> 8 & 255), (unsigned)(a & 255));
  struct exb_project p;
  if (exb_project(&p) == 0) sniprintf(v->s.project, sizeof v->s.project, "%s", p.name);
  const recorder::Shown r = rec_->shown();
  v->s.rec = r.state == recorder::kArmed ? 1 : r.state == recorder::kRecording ? 2 : 0;
  v->s.rec_secs = r.frames / 48000;
  sniprintf(v->s.build, sizeof v->s.build, "0.5.3 on Expander");
  sniprintf(v->s.link, sizeof v->s.link, "usb");
  const struct exb_board b = board();
  for (int c = 0; c < SIDECAR_UI_CORES; ++c) v->s.load[c] = percent(b.load[c]);
  v->s.underruns = b.underruns;
  if (out_->port == outside::kThere) sniprintf(v->s.gadget, sizeof v->s.gadget, "sidecar"), v->s.mac = out_->mac;   // (else -1: no device)
  v->s.temp_c = b.temp_c < 0 ? 0 : b.temp_c, v->s.temp_warn = b.hot, v->s.clock_low_mhz = b.low_mhz;
  v->s.blocks = b.blocks;
}
void health(sidecar_status_view_t* v, const dpy::Status& home, const card::Index& idx, bool playing) {   // upstream's kernel.cpp StatusFill
  const sidecar_ui_status_t& s = home.s;
  const struct exb_board b = board();
  memset(v, 0, sizeof *v);
  v->valid = b.cores != 0;
  for (int n = 0; n < kVoices; ++n) sniprintf(v->mach[n], sizeof v->mach[n], "%s", home.track[n]), v->vload[n] = s.vload[n], v->muted[n] = s.vmuted[n];
  const bool runs = sounds(b);
  for (int n = 0; n < kVoices; ++n)
    if (const uint8_t m = now_.machine[kOutput[n]]; m != kNoMachine && code_of(m) == kLiveMachine) live_name(kOutput[n], runs, v->mach[n], sizeof v->mach[n]);
  // Upstream's pi/engine/status_pi.cpp: what the sequencer plays chords on. Its instances are a pool of their own there; here the
  // box asks for more than one on a track that does, and those are counted
  int load = 0, sounds_on = 0;
  for (int t = 0; t < req::kTracks; ++t) {
    int first, count, all = 0;
    for (int p = 0; p < voices::kParts; ++p) {
      if (exb_part(t, p, &first, &count) != 0) continue;
      all += count;
      for (int i = first; i < first + count && count > 1; ++i)
        if (struct exb_usage u; exb_usage(i, &u) == 0 && u.load > 0) load += u.load;
    }
    if (all < 2) continue;
    v->inst_total += all, sounds_on += held_said_ ? held_[t] : 0;
    for (int n = 0; n < kVoices; ++n)
      if (uint8_t flag = 0; chop_page::output_of(t) == kOutput[n] && machine_on(t, &flag) && flag != kNoMachine && flag == now_.machine[kOutput[n]])
        sniprintf(v->mach[n], sizeof v->mach[n], "%.6s x%d", home.track[n], all);
  }
  v->inst_used = sounds_on, v->inst_cpu100 = sounds_on ? load * 10 / sounds_on : -1;
  int play, count;
  const uint8_t ask[2] = {'P', 'I'};
  if (v->inst_total && exb_part(req::kPlay, -1, &play, &count) == 0) exb_send(play, EXB_EV_MSG, 0, 0, ask, sizeof ask, 0);
  for (int c = 0; c < SST_CORES; ++c) v->load[c] = s.load[c];
  v->block_max_us = b.block_max_us, v->block_budget_us = b.block_us, v->pass_max_us = b.pass_us, v->underruns = b.underruns;
  v->temp_c = b.temp_c, v->temp_warn = b.hot, v->clock_low_mhz = b.low_mhz, v->cpu_mhz = b.mhz;
  memcpy(v->fx_type, s.fx_type, sizeof v->fx_type), memcpy(v->fx_post, s.fx_post, sizeof v->fx_post);
  v->rytm = 1, v->ob = runs, v->blocks = b.blocks;
  memcpy(v->link, s.link, sizeof v->link);
  sniprintf(v->gadget, sizeof v->gadget, "%s", s.gadget[0] ? s.gadget : "-"), v->mac = s.mac;
  v->net = b.net, v->wifi = b.via == EXB_VIA_WIFI;
  memcpy(v->ip, s.ip, sizeof v->ip);
  sniprintf(v->pair, sizeof v->pair, "%s", core::ui::remote_pair_code_now()[0] ? core::ui::remote_pair_code_now() : "-");   // (only while one is asked for)
  v->card_free_mb = b.card_free_mb, v->card_total_mb = b.card_mb;
  v->lib_state = idx.phase, v->lib_files = (unsigned)idx.live, v->lib_pending = (unsigned)idx.unhashed;
  v->lib_hashed = v->lib_files > v->lib_pending ? v->lib_files - v->lib_pending : 0;
  v->lib_pct = v->lib_files ? v->lib_hashed * 100 / v->lib_files : 100;
  if (playing && v->lib_pending) sniprintf(v->lib_waiting, sizeof v->lib_waiting, "PLAYING");
  memcpy(v->build, s.build, sizeof v->build);
  sniprintf(v->rytm_mod, sizeof v->rytm_mod, "CLIENT MOD");
}
const pages::Page kSidecar = {&kSidecarX, 10, 200000, nullptr, nullptr, nullptr};
const pages::Page kSystem = {&kSystemX, 0, 200000, nullptr, nullptr, nullptr};
}  // namespace status_page
