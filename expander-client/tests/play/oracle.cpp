// SPDX-License-Identifier: GPL-3.0-or-later
// tests/play/oracle.cpp - upstream's own sequencer and arpeggiator (sidecar-firmware ace19d7, core/) run over a case, for
// check_play.py: what the Play service is compared with. It links upstream's whole core as upstream's tests do, with the
// notes caught on their way to the machines (README.md has the build line).
//   oracle CASE > LOG
// CASE is described in README.md. LOG, a line an event, H the host frame of the render block it is for:
//   H on V NOTE VEL    a note started on voice V, H off V NOTE   its end, H param V K VALUE   parameter K (0..127.99) moved,
//   H base V K VALUE   where the machine itself holds it, if not at 64
//   H shot NAME OPEN KEYS LEDS PAGELEDS PICTURE   the SEQ page (check_page.py)
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include <unistd.h>

#include "arp/arp.h"
#include "core_port.h"
#include "engine.h"
#include "hooks.h"
#include "inst.h"
#include "lib/library.h"
#include "lib/pools.h"
#include "lib/srclib.h"
#include "machines.h"
#include "md/md.h"
#include "msamp/cardq.h"
#include "pool/pool.h"
#include "seq/patwrite.h"
#include "seq/rytm_dump.h"
#include "seq/seq.h"
#include "song/song.h"
#include "ui/extra.h"
#include "ui/remote.h"
#include "ui/ui.h"
#include "voices.h"

#include "../pi/engine/seqed_pi.h"
#include "../pi/engine/song_pi.h"
#include "views.h"

using namespace core;

static int64_t frame;                    // rytm.h's time
#include "rytm.h"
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
// The Rytm's side of the page: what the last messages set, and its answer to being asked to open or close
int asked = -1;                          // 3A: 1 open, 0 close
std::vector<uint8_t> trig_leds, page_leds, keys;
bool rytm_there = false;                 // the case has a `rytm` line: rytm.h answers
void from_rytm(const uint8_t* m, int n) {
  for (int i = 0; i < n; ++i) rytm_dump::byte(m[i]), patwrite::byte(m[i]), song::byte(m[i]);
}
void out(const uint8_t* m, int n) {
  static std::vector<uint8_t> stock;     // a stock SysEx comes in pieces
  if (n && (!stock.empty() || m[0] != 0xF0 || (n > 1 && m[1] == 0))) {
    if (!rytm_there) return;
    stock.insert(stock.end(), m, m + n);
    if (stock[0] == 0xF0 && stock.back() != 0xF7) return;
    std::vector<uint8_t> whole;
    whole.swap(stock);
    if (whole.back() == 0xF7 || whole[0] != 0xF0) box_midi(whole.data(), (int)whole.size());
    return;
  }
  if (n < 8) return;
  std::vector<uint8_t> b(m + 6, m + n - 1);
  if (m[4] == 0x34) trig_leds = b[0] ? std::vector<uint8_t>(b.begin() + 1, b.end()) : std::vector<uint8_t>();
  if (m[4] == 0x2F) page_leds = b;
  if (m[4] == 0x37) keys = b;
  if (m[4] == 0x3A && b.size() >= 2) asked = b[1];
}
void sx(uint8_t cmd, std::vector<int> body) {
  std::vector<uint8_t> m = {0xF0, 0x7D, 0x52, 0x54, cmd, 1};
  for (int b : body) m.push_back((uint8_t)b);
  m.push_back(0xF7);
  engine_sysex(m.data(), (int)m.size());
  if (rytm_there)                        // (SONG hears the Rytm's whole stream)
    for (uint8_t b : m) song::byte(b);
}
std::vector<int> blk4(int64_t frame) {
  uint32_t b = (uint32_t)(frame / 32) & ((1u << 28) - 1);
  return {(int)(b >> 21 & 0x7F), (int)(b >> 14 & 0x7F), (int)(b >> 7 & 0x7F), (int)(b & 0x7F)};
}
void with(std::vector<int>& a, const std::vector<int>& b) { a.insert(a.end(), b.begin(), b.end()); }
void edit(const std::string& line) {
  char b[900];
  if (!seqed_pi::Command(line.c_str(), b, sizeof b) && !song::command(line.c_str(), b, sizeof b) && !seq::command(line.c_str(), b, sizeof b) && !arp::command(line.c_str(), b, sizeof b))
    fprintf(stderr, "oracle: not taken: %s\n", line.c_str()), exit(1);
  fprintf(stderr, "%s -> %s\n", line.c_str(), b);
}
void settle() {
  for (int i = 0; i < 200000 && project_loading(); ++i) idle_save();
  for (int i = 0; i < 200; ++i) idle_save(), seq::idle();
}
std::string card_dir;
struct Cmd {
  int64_t at;
  std::string s;
};
// The Rytm's text drawing, for a case that has a font of its own (63: ../../services/common/rytm_font.h): each item is a
// strip of columns, set down on upstream's pixels where the item's alignment puts it
struct Char { int advance; std::vector<uint8_t> cols; };
std::map<int, Char> font;
int font_gap = 0;
void font_glyphs(const std::vector<int>& m) {
  font_gap = m[3];
  int c = m[2];
  for (size_t i = 4; i < m.size(); i += 2 + (size_t)m[i], ++c)
    font[c] = {m[i + 1], std::vector<uint8_t>(m.begin() + (long)i + 2, m.begin() + (long)i + 2 + m[i])};
}
void write_words(const ui::Canvas& c, uint8_t* fb) {
  memcpy(fb, c.fb, ui::kBytes);
  for (const ui::TextItem& t : c.txt) {
    std::vector<uint8_t> strip;
    for (const char* s = t.s; *s; ++s) {
      Char g = font.count(*s) ? font[*s] : font['?'];
      g.cols.resize((size_t)g.advance);
      strip.insert(strip.end(), g.cols.begin(), g.cols.end());
    }
    if (strip.empty()) continue;
    strip.resize(strip.size() - (size_t)font_gap);
    const int w = (int)strip.size(), align = t.flags & 3;
    for (int i = 0; i < w; ++i)
      for (int j = 0; j < 5; ++j) {
        const int x = i + (align == 1 ? t.x - w / 2 : align == 2 ? t.x - w : t.x), y = t.y + j;
        if (x < 0 || x > 127 || y > 63) continue;
        uint8_t& b = fb[(7 - y / 8) + 8 * x];
        const bool on = (strip[(size_t)i] >> j & 1) != (t.flags >> 2 & 1);
        b = (uint8_t)(on ? b | 1 << y % 8 : b & ~(1 << y % 8));
      }
  }
}
void pool_work() {
  for (int k = 0; k < 8 && (pools::step() || srclib::step()); ++k) {}
  for (int k = 0; k < 8 && cardq::service(); ++k) {}
}
// A file for a POOL list's row, with a sound of its own
void sound_file(const std::string& name) {
  static uint32_t seed = 1;
  int16_t s[256];
  for (int16_t& x : s) x = (int16_t)((seed = seed * 1103515245u + 12345u) >> 18);
  const uint32_t h[11] = {0x46464952, 36 + sizeof s, 0x45564157, 0x20746D66, 16, 0x00010001, 48000, 96000, 0x00100002, 0x61746164, sizeof s};
  FILE* f = fopen((card_dir + "/Samples/" + name + ".wav").c_str(), "wb");
  if (!f) exit(2);
  fwrite(h, 1, sizeof h, f), fwrite(s, 1, sizeof s, f), fclose(f);
}
// The row takes that file; `-` empties it
void pool_row(const std::string& list, const std::string& row, const std::string& name) {
  char b[400];
  const std::string line = "pool=" + list + (name == "-" ? ":clear:" + row + ":yes" : ":set:" + row + ":/Samples/" + name + ".wav");
  pools::command(line.c_str(), b, sizeof b);
  for (int i = 0; i < 400 && (i < 5 || pools::pending()); ++i) pool_work();
  fprintf(stderr, "%s -> %s\n", line.c_str(), b);
}
bool key_taken(int code) { return keys.size() > 3 + (size_t)(code / 7) && (keys[3 + code / 7] >> (code % 7) & 1); }
void shot(const std::string& name) {
  static ui::Canvas c;
  uint8_t fb[ui::kBytes];
  // The names a page gives DSP SAMPLE's knobs ask only whether there is sample RAM, as there is on the Pi
  rytm::SampleRamPool* const ram = psram;
  if (!psram) psram = (rytm::SampleRamPool*)fb;
  const char* title = ui::remote_page_title();
  const auto is = [&](const char* t) { return title && !strcmp(title, t); };
  const ui::ExtraPage& page = is("SONG") ? ui::kSongPage : is("FILL") ? ui::kFillPage : is("ARP") ? ui::kArpPage : is("POLY") ? ui::kPolyPage : ui::kSeqPage;
  page.draw(c, 0, 1, (uint32_t)now_ms());
  psram = ram;
  if (font.empty()) ui::preview(c, fb);
  else write_words(c, fb);
  // the keys that come and go: a trig key, YES, UP, DATA's push
  printf("%lld shot %s %d %d%d%d%d ", now_h(), name.c_str(), ui::remote_open(), key_taken(0), key_taken(0x44), key_taken(0x42), key_taken(0x78));
  for (uint8_t b : trig_leds) printf("%02x", b);
  printf("- ");
  for (uint8_t b : page_leds) printf("%02x", b);
  printf("- ");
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
  FILE* f = argc > 1 ? fopen(argv[1], "r") : nullptr;
  if (!f) return 2;
  std::vector<Cmd> cmds;
  int64_t frames = 480000;
  double period = 5760, bpm = 125;
  int vb[12], rytm[12] = {}, len = 16, speed = 2;
  long long last = 0;
  bool func = false;
  for (int& x : vb) x = 0x7F;
  char l[400], list[8], row[8], name[40];
  std::vector<std::vector<std::string>> rows;
  while (fgets(l, sizeof l, f)) {
    l[strcspn(l, "#\r\n")] = 0;
    long long at;
    int n = 0, t, x;
    if (sscanf(l, "frames %lld", &at) == 1) frames = at;
    else if (sscanf(l, "bpm %lf", &bpm) == 1) period = 48000 * 60 / bpm / 4;
    else if (sscanf(l, "row %7s %7s %39s", list, row, name) == 3) rows.push_back({list, row, name});
    else if (!strcmp(l, "rytm")) rytm_there = true;
    else if (sscanf(l, "machine %d %i", &t, &x) == 2) vb[t - 1] = x, rytm[t - 1] = strstr(l, "sampler") ? kRytmSampler : 0;
    else if (sscanf(l, "midi %d %d", &t, &x) == 2) vb[t - 1] = x, rytm[t - 1] = kRytmMidi;
    else if (sscanf(l, "scale %d %d", &t, &x) == 2) len = t, speed = x;
    else if (sscanf(l, "%lld %n", &at, &n) == 1 && n) cmds.push_back({last = l[0] == '+' ? last + at : at, l + n});
  }
  char tmpl[] = "/tmp/play_oracle_XXXXXX";
  if (!mkdtemp(tmpl) || system(("mkdir -p '" + std::string(tmpl) + "/Samples'").c_str())) return 2;
  card_dir = tmpl;
  host_set_card(tmpl);
  hooks.to_rytm = out;
  host_fake_time(true, g_us);
  if (!engine_begin()) return 2;
  seqed_pi::Tick();                      // (the undo history is the touch editor's)
  song_pi::Want(true);
  ui::remote_rytm_040(true);             // (the Rytm's side as 0.5.3 ships it: DSP SAMPLE's knob A is SMP)
  const uint8_t proj[] = {0xF0, 0x7D, 0x52, 0x54, 0x10, 'O', 'R', 'A', 'C', 'L', 'E', 0xF7};
  engine_sysex(proj, sizeof proj);
  settle();
  if (!rows.empty()) {                   // the project's POOL lists, which upstream's engine starts elsewhere
    for (auto& r : rows) sound_file(r[2]);
    for (const Cmd& x : cmds)
      if (sscanf(x.s.c_str(), "row %7s %7s %39s", list, row, name) == 3 && name[0] != '-') sound_file(name);
    card_ok = true;
    cardq::reset(), cardq::set_worker(true);
    lib::begin(true), srclib::begin(true), pools::begin(true);
    for (int i = 0; i < 200000 && (i < 50 || lib::busy() || lib::stats().state != lib::kReady); ++i) lib::step();
    for (int i = 0; i < 20; ++i) pool_work();
    for (auto& r : rows) pool_row(r[0], r[1], r[2]);
    settle();
  }
  set_up_song(), set_up_patterns();
  int knob[12][16];
  auto sound = [&](int r) {              // the track's sound as the Rytm reports it: MD and SAMPLER by the tag, too
    std::vector<int> m;
    for (int k = 0; k < 16; ++k) with(m, {knob[r][k], 0});
    const int tag = (vb[r] & 0x78) == kMd ? md::kLayoutTag : rytm[r] == kRytmSampler ? kSmplTag : 0;
    if (tag) with(m, {tag >> 7, tag & 127});
    std::vector<uint8_t> x = {0xF0, 0x7D, 0x52, 0x54, 0x03, (uint8_t)vb[r]};
    x.insert(x.end(), m.begin(), m.end()), x.push_back(0xF7);
    engine_sysex(x.data(), (int)x.size());
  };
  for (auto& r : knob)
    for (int& x : r) x = 64;
  for (int r = 0; r < 12; ++r)
    if (vb[r] != 0x7F) sound(r);
  std::vector<int> all = {0, 12};
  for (int r = 0; r < 12; ++r) with(all, {rytm[r], vb[r]});
  sx(0x33, all);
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
    frame = h;
    std::vector<std::string> now;
    if (box_stop) box_stop = 0, now.push_back("stop");
    for (int i = 0; i < ntodo; ++i) now.push_back(todo[i].s);
    ntodo = 0;
    for (; c < cmds.size() && cmds[c].at <= h; ++c) now.push_back(cmds[c].s);
    for (const std::string& cmd : now) {
      std::istringstream in(cmd);
      std::string w;
      in >> w;
      int a = 0, b = 0;
      if (w == "edit" || w == "touch") {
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
      } else if (w == "page") {      // <track> its SEQ page opened, 0 the page closed
        in >> a;
        if (a) sx(0x30, {0x0F + a, 1, 0});
        else trig_leds.clear(), func = false, sx(0x30, {0, 0, 0});   // (closed: the box lights its own keys, and none is held)
      } else if (w == "knob") {      // <track> <P1..P16> <0..127>
        int x = 64;
        in >> a >> b >> x;
        knob[a - 1][b - 1] = x, sound(a - 1), sx(0x2A, {a - 1, b - 1, 1, x, 0});
      } else if (w == "open") {      // <page> by its keys' code (upstream's ui/page_keys.h)
        in >> a;
        if (a == 38) sx(0x30, {4, 1, 0});                             // ARP and POLY CONFIG: the port's numbers for the MENU's rows
        else if (a == 39) ui::poly_page_open(-1, false), ui::remote_show_page("POLY");
        else sx(0x49, {1, a});
      } else if (w == "hello") {     // the mod's: it keeps the arpeggiators with the sounds
        sx(0x35, {0, 0, 8});
      } else if (w == "poly") {      // <track> its POLY CONFIG, from the box's track menu
        in >> a;
        sx(0x30, {0x1F + a, 1, 0});
      } else if (w == "row") {
        std::string r, name;
        in >> w >> r >> name, pool_row(w, r, name);
      } else if (w == "rytm") {
        std::getline(in, w);
        rytm_command(w.c_str() + 1);
      } else if (w == "midi") {      // the Rytm's own channel messages
        uint8_t m[3];
        int q = 0;
        in >> std::hex >> a >> std::dec >> b >> q;
        m[0] = (uint8_t)a, m[1] = (uint8_t)b, m[2] = (uint8_t)q;
        from_rytm(m, (a & 0xE0) == 0xC0 ? 2 : 3);
      } else if (w == "nrpn") {
        int q = 0, x = 0;
        in >> a >> b >> q >> x;
        const uint8_t st = (uint8_t)(0xB0 | (a - 1));
        const uint8_t m[] = {st, 99, (uint8_t)b, st, 98, (uint8_t)q, st, 6, (uint8_t)(x >> 7), st, 38, (uint8_t)(x & 127)};
        from_rytm(m, sizeof m);
      } else if (w == "name" || w == "fx") {   // (Play's: upstream has its own project and send FX)
      } else if (w == "select") {    // the box's selected track
        in >> a;
        sx(0x49, {2, a - 1, 0, 'X', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
      } else if (w == "key" || w == "tap") {
        in >> std::hex >> a >> std::dec, b = 1;
        if (w == "key") in >> b;
        if (a == 0x80) func = b != 0;
        sx(0x31, {a >> 7, a & 127, b});
        if (w == "tap") sx(0x31, {a >> 7, a & 127, 0}), func &= a != 0x80;
      } else if (w == "turn") {
        in >> a >> b;
        sx(0x32, {a, b + 64, func});
      } else if (w == "view") {      // <seq|song> <name>: what the touchscreen's page shows
        static sidecar_seq_view_t sv;
        static sidecar_song_view_t gv;
        static unsigned sn = 0, gn = 0;
        std::string name;
        in >> w >> name;
        seqed_pi::View(&sv, &sn), song_pi::View(&gv, &gn);
        printf("%lld view %s %s ", (long long)h, w.c_str(), name.c_str());
        w == "seq" ? print_seq(&sv, seqed_pi::Playhead()) : print_song(&gv);
        printf("\n");
      } else if (w == "shot") {
        in >> w;
        shot(w);
      } else if (w == "master") {    // the pattern's change length in sixteenths
        in >> a;
        sx(0x2D, {4, 127, len & 127, len >> 7, speed, 0, a & 127, a >> 7});
      } else if (w == "raw") {       // a whole message: only the font's
        std::vector<int> m;
        for (int x; in >> std::hex >> x;) m.push_back(x);
        if (m[0] == 0x63) font_glyphs(m);
      } else {
        std::vector<int> m;          // <hex of a 2D's body>
        for (int x; sscanf(w.c_str(), "%x", &x) == 1;) {
          m.push_back(x);
          if (!(in >> w)) break;
        }
        sx(0x2D, m);
      }
    }
    if (!rytm_there) nanswers = xanswers = 0;
    for (int i = 0; i < nanswers;) {
      if (answers[i].at > h) { ++i; continue; }
      static uint8_t d[DUMP];
      const int n = answers[i].n;
      memmove(answers + i, answers + i + 1, (size_t)(--nanswers - i) * sizeof *answers);
      if (n < 0) sx(0x2D, {11, 0});
      else dump_of(n, d), from_rytm(d, DUMP);
    }
    for (int i = 0; i < xanswers;) {
      if (xq[i].at > h) { ++i; continue; }
      static uint8_t d[XPAT + 15];
      const int id = xq[i].id;
      memmove(xq + i, xq + i + 1, (size_t)(--xanswers - i) * sizeof *xq);
      from_rytm(d, x_dump(id, d));
    }
    ::playing = playing;
    if (playing) {
      int64_t tf = t0 + (int64_t)(k * period / mult + 0.5);
      if (tf <= h) {
        std::vector<int> m = blk4(tf);
        m.push_back(12);
        for (int r = 0; r < 12; ++r) with(m, {r, (int)((k - base) % len), len, speed});
        sx(0x2C, m);
        if (xnext >= 0 && (k - base) % 16 == 0) snprintf(todo[ntodo++].s, 64, "switch %d", xnext), xnow = xnext, xnext = -1;
        ++k;
      }
    }
    if (h % 48 == 0) seq::tick(now_ms());
    if (h % 48 == 0) ui::remote_tick((uint32_t)now_ms());
    if (int to = asked; to >= 0) asked = -1, trig_leds.clear(), func &= to != 0, sx(0x30, {0, to, 0});
    if (h % 48 == 0 && rytm_there) song::tick((uint32_t)now_ms());
    if (h % 48 == 0) seqed_pi::Tick(), song_pi::Tick();
    if (h % 480 == 0) idle_save(), seq::idle();
    if (h % 48 == 0 && rytm_there) idle_save();
    seq::pre_block();
    for (int vi = 0; vi < kVoices; ++vi)
      for (int q = 0; q < 16; ++q)
        if (v[vi].p[q] != was[vi][q]) printf("%lld param %d %d %.4f\n", (long long)h, vi, q, was[vi][q] = v[vi].p[q]);
    g_us += 250;
    host_fake_time(true, g_us);
  }
  return 0;
}
