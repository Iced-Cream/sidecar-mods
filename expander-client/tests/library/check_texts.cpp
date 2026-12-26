// SPDX-License-Identifier: GPL-3.0-or-later
// tests/library/check_texts.cpp - the texts of a project bundle that the port has as records (services/library/kit_texts.h)
// against upstream 0.5.3's own readers and writers of them: core/lfo.cpp, core/mod/scene.cpp, core/mod/xypad.cpp and
// core/seq/seq.cpp's tracks.txt, whose sources are read in here for what they keep to themselves.
//   check_texts N        N random texts of each kind, three in four with something damaged (but
//                      tracks.txt, of which both read what they find and pass over the rest)
// Each is read by both: both take it whole or neither does, and what each then writes is the same. The text of our own
// record, read back, is the same record.
#include "lfo.cpp"
//
#include "mod/scene.cpp"
//
#include "mod/xypad.cpp"
//
#include "seq/seq.cpp"

#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>

#include "../../services/library/kit_texts.h"

std::mt19937 rng(1);
int up_to(int n) { return (int)(rng() % (unsigned)n); }
std::string num(int v) { return std::to_string(v); }

// ---- upstream's side: its load()'s own loop over a text, and what save() would write
namespace core {
const uint8_t* bytes(const std::string& t) { return (const uint8_t*)t.data(); }
bool up_lfo(const std::string& t, std::string* out) {
  for (auto& s : lfo::g_set) lfo::defaults(&s);
  char b[96];
  uint32_t at = 0;
  bool ok = true;
  for (int k; (k = fmt::next_line(bytes(t), (uint32_t)t.size(), &at, b, sizeof b)) >= 0;)
    if (k && b[0] != '#') ok &= lfo::from_line(b);
  *out = "# Sidecar LFOs: NAME TARGET PARAM WAVE RATE SYNC RETRIG DEPTH BASE DESIGN\n";
  for (int i = 0; i < lfo::kLfos; ++i) {
    lfo::Settings& s = lfo::g_set[i];
    s.base = 64;                                      // (not used since 0.2.0, nor is the parameter of no target)
    if (!s.target) s.param = 0;
    lfo::to_line(i, b, sizeof b), *out += b;
  }
  return ok;
}
bool up_scene(const std::string& t, std::string* out) {
  scene::clear_state(), scene::g_st.fader = 0;
  fmt::Sniffed sn;
  bool ok = fmt::text_header(fmt::Bytes{bytes(t), (uint32_t)t.size()}, "scene", &sn) && sn.version == 2;
  char b[96];
  uint32_t at = 0;
  for (int k; (k = fmt::next_line(bytes(t), (uint32_t)t.size(), &at, b, sizeof b)) >= 0;)
    if (k && b[0] != '#') ok &= scene::take_line(b);
  out->assign(scene::g_text, scene::to_text());
  return ok;
}
bool up_xy(const std::string& t, std::string* out) {
  xypad::clear_cfg();
  fmt::Sniffed sn;
  bool ok = !(fmt::text_header(fmt::Bytes{bytes(t), (uint32_t)t.size()}, "xy", &sn) && sn.version > 1);
  char b[96];
  uint32_t at = 0;
  for (int k; (k = fmt::next_line(bytes(t), (uint32_t)t.size(), &at, b, sizeof b)) >= 0;) {
    const char* q = xypad::skip(b);
    if (*q && *q != '#') ok &= xypad::take_line(q);
  }
  out->assign(xypad::g_text, xypad::to_text());
  return ok;
}
bool up_tracks(const std::string& t, std::string* out) {
  char d[64], fn[96], b[2048];
  card_ok = true, seq::folder(d, sizeof d), snprintf(fn, sizeof fn, "%s/tracks.txt", d);
  store::want(fn), store::put(fn, bytes(t), (uint32_t)t.size());
  seq::quant = 0, seq::load_tracks();
  *out = "";
  const std::string all(b, (size_t)seq::tracks_text(b, sizeof b));
  for (size_t at = 0; at < all.size();) {             // (without its own latency, and the mask nothing reads)
    const size_t end = all.find('\n', at) + 1;
    const std::string line = all.substr(at, end - at);
    if (line.rfind("mask=", 0) && line.rfind("lat", 0)) *out += line;
    at = end;
  }
  return !seq::tracks_locked;
}
std::string target(bool any) {
  static const char* const kNone[] = {"V0:P1", "V13:P1", "RT1:0", "RFX:3", "Q2:P1", "V", ":"};
  for (int k = 0; k < 200; ++k) {
    char b[24];
    const mod::Tid t = (mod::Tid)up_to(65536);
    if (mod::kind_of(t) != mod::kLoop && (mod::name(t, b, sizeof b), b[0])) return b;   // (0.5.3 has its looper off)
  }
  return any ? kNone[up_to(7)] : "V1:P1";
}
}  // namespace core

// ---- random texts
std::string design() {
  std::string h;
  for (int k = 0; k < 16; ++k) h += "0123456789abcdef"[up_to(8)], h += "0123456789abcdef"[up_to(16)], h += (char)('0' + up_to(3));
  return h;
}
std::string lfo_text() {
  std::string t = "# Sidecar LFOs: NAME TARGET PARAM WAVE RATE SYNC RETRIG DEPTH BASE DESIGN\n";
  static const char* const kTargets[] = {"OFF", "V1", "V8", "MFX", "FX1", "FX2", "S1", "I2", "B1", "O3", "M2", "RT3", "RFX", "SFX", "v2", "V13", "C2"};
  const bool old = !up_to(6);
  for (int i = 0; i < (old ? 8 : 26); ++i) {
    if (!up_to(8)) continue;
    const std::string full = core::target(false), name = !up_to(100) ? full.substr(0, full.find(':')) : kTargets[up_to(up_to(200) ? 11 : 17)];
    t += old ? num(i + 1) : (i / 2 == 12 ? "FX" : "T" + num(i / 2 + 1)) + (i & 1 ? "B" : "A");
    t += " " + name + " " + num(up_to(up_to(5) ? 16 : 300)) + " " + num(up_to(up_to(5) ? 8 : 20)) + " " + num(up_to(up_to(5) ? 19 : 200));
    t += " " + num(up_to(3)) + " " + num(up_to(4)) + " " + num(up_to(160) - 80) + " " + num(up_to(128)) + " " + design().substr(0, up_to(9) ? 48 : up_to(48)) + "\n";
  }
  return t;
}
std::string scene_text() {
  std::string t = up_to(12) ? "#sidecar scene 2\n" : up_to(2) ? "#sidecar scene 1\n" : up_to(2) ? "#sidecar scene 3\n" : "";
  t += "AB " + num(up_to(13)) + " " + num(up_to(13)) + "\nF " + num(up_to(16384)) + "\nS " + num(1 + up_to(12)) + "\n";
  for (int k = up_to(80); k > 0; --k) t += "L " + num(1 + up_to(up_to(4) ? 3 : 12)) + " " + core::target(!up_to(200)) + " " + num(up_to(16384)) + "\n";
  if (!up_to(20))
    for (int k = 0; k < 90; ++k) t += "L 1 " + core::target(false) + " 5\n";
  return t;
}
std::string xy_text() {
  std::string t = up_to(12) ? "#sidecar xy 1\n" : up_to(2) ? "#sidecar xy 2\n" : "";
  t += "H " + num(up_to(2)) + "\n";
  for (int k = up_to(9); k > 0; --k) t += (up_to(2) ? "X " : "Y ") + num(1 + up_to(4)) + " " + (up_to(4) ? core::target(!up_to(20)) : "MORPH") + " " + num(up_to(201) - 100) + "\n";
  return t;
}
std::string tracks_text() {
  std::string t = "mask=0x0" + num(up_to(100)) + "\nlat=" + num(up_to(900)) + "\nquant=" + num(up_to(2)) + "\npin=0x" + "0123456789abcdef"[up_to(16)] +
                  "0123456789abcdef"[up_to(16)] + "0123456789abcdef"[up_to(16)] + "\npinseq=" + num(up_to(2)) + "\nlatset=0\n";
  for (int r = 1; r <= 12; ++r) {
    if (up_to(3)) continue;
    t += "poly=" + num(r) + ":" + num(up_to(9)) + "," + num(up_to(3)) + "," + num(up_to(9)) + "," + num(up_to(128)) + "," + num(up_to(128)) + "," + num(up_to(5));
    if (up_to(4)) t += "," + num(up_to(7) - 3);
    if (t.back() != '\n' && up_to(2)) t += "," + num(up_to(2));
    t += "\n";
  }
  return t;
}
void damage(std::string* t) {
  for (int k = 1 + up_to(3); k > 0 && !t->empty(); --k) {
    const size_t at = (size_t)up_to((int)t->size());
    switch (up_to(6)) {
      case 0: t->erase(at, 1); break;
      case 1: (*t)[at] = " #0123456789-+:ABXYLFSxyz\t"[up_to(26)]; break;
      case 2: t->insert(at, 1, " \t\n\r9-"[up_to(6)]); break;
      case 3: t->resize(at); break;
      case 4: t->insert(at, "\r\n\n# more\n"); break;
      default: t->erase(at, 1 + (size_t)up_to(12)); break;
    }
  }
}

int main(int argc, char** argv) {
  using namespace kit_texts;
  const int n = argc > 1 ? atoi(argv[1]) : 20000;
  static uint8_t rec[kRecord], back[kRecord];
  static char out[kText];
  int bad = 0;
  setvbuf(stdout, nullptr, _IOLBF, 0);
  for (int w = 0; w < kTexts; ++w) {
    int took = 0;
    for (int i = 0; i < n && bad < 5; ++i) {
      std::string t = w == kLfo ? lfo_text() : w == kScene ? scene_text() : w == kXy ? xy_text() : tracks_text(), there;
      if (w != kTracks && up_to(4)) damage(&t);
      const bool up = w == kLfo ? core::up_lfo(t, &there) : w == kScene ? core::up_scene(t, &there) : w == kXy ? core::up_xy(t, &there) : core::up_tracks(t, &there);
      memset(rec, 0xEE, sizeof rec);
      const int k = record((What)w, t.data(), (uint32_t)t.size(), rec);
      const std::string here = k ? std::string(out, (size_t)text((What)w, rec, k, out, sizeof out)) : "";
      const int again = k ? record((What)w, here.data(), (uint32_t)here.size(), back) : 0;
      if ((k > 0) == up && (!up || (here == there && again == k && !memcmp(rec, back, (size_t)k)))) {
        took += up;
        continue;
      }
      ++bad;
      printf("%s %d: upstream %s, here %s\n", kName[w], i, up ? "takes it" : "does not", k ? "takes it" : "does not");
      if (k && up) {
        size_t at = 0;
        while (at < here.size() && here[at] == there[at]) ++at;
        for (const std::string* o : std::initializer_list<const std::string*>{&there, &here}) {
          const size_t from = at ? o->rfind('\n', at - 1) + 1 : 0;
          printf("  %s\n", o->substr(from, o->find('\n', from) - from).c_str());
        }
      }
      printf("  the text: %s\n", t.c_str());
    }
    printf("%s: %d texts, %d taken whole\n", kName[w], n, took);
  }
  return bad != 0;
}
