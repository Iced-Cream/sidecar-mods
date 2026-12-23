// SPDX-License-Identifier: GPL-3.0-or-later
// tests/library/bundle_check.cpp - the Library's bundle files (services/library/bundlefile.cpp) against 0.5.3's own
// core/bundle/zip.cpp and manifest.cpp: random bundles written by both must be the same bytes, each reads the other's, and
// of damaged ones both must take or refuse the same. `time`: the longest step. Linked with upstream's code: ../../services/Makefile.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "../../services/library/bundlefile.h"
namespace up { extern bool layout_and_render(const bundle::Manifest&, const std::vector<std::string>&, uint32_t, std::string*);
extern bool read(const std::string&, std::string* manifest_dump); }

using namespace bundle;
static std::mt19937 rng(1);
static int R(int n) { return (int)(rng() % (unsigned)n); }
static double worst;
template <class F> static auto timed(F f) {
  const auto a = std::chrono::steady_clock::now();
  auto r = f();
  worst = std::max(worst, std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - a).count());
  return r;
}
#define NEED(x) do { if (!(x)) { printf("FAILED %s:%d %s (round %d)\n", __FILE__, __LINE__, #x, round_); exit(1); } } while (0)
static int round_;

static std::string dump(const Manifest& m) {
  std::string s = std::to_string(m.version) + " " + std::to_string(m.min_reader) + " " + m.created + "|" + m.clock + "|" + m.sidecar + "|" + m.board + "|" + m.rytm_name + "|" + m.key;
  s += " " + std::to_string(m.sqp) + " " + std::to_string(m.song) + " " + std::to_string(m.slots);
  for (int i = 0; i < m.n_formats; ++i) s += std::string(" ") + m.formats[i].name + std::to_string(m.formats[i].ver);
  for (int i = 0; i < m.n; ++i) {
    const Entry& x = m.e[i];
    char h[65];
    core::lib::hex(x.sha, 32, h);
    s += std::string("\n") + x.name + " " + std::to_string(x.kind) + " " + std::to_string(x.size) + " " + h + " " + std::to_string(x.abs_refs) + " " + x.fmt + std::to_string(x.fmt_ver);
    for (int k = 0; k < x.paths; ++k) s += std::string(" ") + m.path[x.first + k];
  }
  for (int i = 0; i < m.n_missing; ++i) s += std::string("\n?") + m.missing[i];
  return s;
}
// The whole file as the Library reads it: false refused
static bool read_here(const std::string& z, std::string* out) {
  static std::vector<Entry> dir;
  static auto m = std::make_unique<Manifest>();
  const char* err = "";
  Dir d;
  const uint8_t* b = (const uint8_t*)z.data();
  if (z.size() < (size_t)kEnd || !get_end(b + z.size() - kEnd, z.size(), &d, &err)) return false;
  dir.assign((size_t)d.n, Entry{});
  uint32_t at = 0;
  for (int i = 0; i < d.n; ++i) {
    const int n = timed([&] { return get_central(b + d.at + at, d.size - at, d, &dir[i], &err); });
    if (n < 0 || (i && dir[i].local <= dir[i - 1].local)) return false;
    at += (uint32_t)n;
  }
  if (at != d.size) return false;
  for (int i = 0; i < d.n; ++i) {
    const uint64_t end = i + 1 < d.n ? dir[i + 1].local : d.at;
    if (!get_local(b + dir[i].local, (uint32_t)(end - dir[i].local), end, &dir[i], &err)) return false;
    if (core::lib::crc32(0, b + dir[i].data, dir[i].size) != dir[i].crc) return false;
  }
  if (strcmp(dir[0].name, "manifest.json")) return false;
  ManifestReader r;
  r.start(z.data() + dir[0].data, dir[0].size, m.get());
  int s;
  while ((s = timed([&] { return r.step(); })) == 1) {}
  if (s < 0) return false;
  *out = dump(*m);
  return true;
}
static std::string word(int n) {
  static const char set[] = "abcXYZ 019-_.\"&%\xC3\xA9";
  std::string s = "f";
  for (int i = R(n); i > 0; --i) s += set[R(15)];
  if (R(4) == 0) s += "\xC3\xA9";
  return s + "x";
}
int main(int argc, char** argv) {
  auto m = std::make_unique<Manifest>();
  static char text[kText];
  static uint8_t head[kLocal + 64];
  const int rounds = argc > 1 && !strcmp(argv[1], "time") ? 2000 : argc > 1 ? atoi(argv[1]) : 2000;
  int taken = 0, refused = 0;
  for (round_ = 0; round_ < rounds; ++round_) {
    m->clear();
    snprintf(m->created, sizeof m->created, "2026-12-23T09:00:00Z"), strcpy(m->clock, R(2) ? "browser" : "none");
    strcpy(m->sidecar, "0.5.3"), strcpy(m->board, "pi4"), snprintf(m->rytm_name, 24, "%s", word(12).c_str());
    snprintf(m->key, 24, "@%03d", R(128) + 1);
    if (R(2)) m->add_format("samplepool", 1), m->add_format("instpool", 1), m->song = R(2);
    std::vector<std::string> data;
    const int n = round_ % 400 == 399 ? 4000 : R(30);
    for (int i = 0; i < n; ++i) {
      const int kind = R(kKinds);
      const std::string p = "/Samples/" + word(20) + std::to_string(i);
      const int e = m->add(("files" + p).c_str(), kind);
      NEED(e == i);
      std::string bytes((size_t)R(R(8) ? 300 : 9000), '\0');
      for (char& c : bytes) c = (char)R(256);
      Entry& x = m->e[e];
      x.size = (uint32_t)bytes.size(), x.crc = core::lib::crc32(0, bytes.data(), bytes.size());
      core::lib::sha256(bytes.data(), bytes.size(), x.sha);
      x.abs_refs = kind == kSfz && R(2);
      if (R(2)) strcpy(x.fmt, "sfz"), x.fmt_ver = R(5);
      for (int k = R(3); k > 0; --k) NEED(m->add_path(e, (p + "/" + std::to_string(k)).c_str()));
      data.push_back(bytes);
    }
    for (int i = R(5); i > 0; --i) m->add_missing(("/Samples/" + word(9)).c_str());
    const uint32_t epoch = 315532800u + (uint32_t)((uint64_t)rng() % 3900000000ull);
    ManifestWriter w;
    w.start(m.get(), text, sizeof text);
    int s;
    while ((s = timed([&] { return w.step(); })) == 1) {}
    std::string theirs;
    if (s < 0) { NEED(!up::layout_and_render(*m, data, epoch, &theirs)); continue; }
    Entry self{};
    strcpy(self.name, "manifest.json"), self.size = w.len(), self.crc = core::lib::crc32(0, text, w.len());
    std::string z, cd;
    const uint32_t dos = dos_time(epoch);
    for (int i = -1; i < m->n; ++i) {
      Entry& x = i < 0 ? self : m->e[i];
      const int k = timed([&] { return put_local(&x, z.size(), dos, head); });
      z.append((char*)head, (size_t)k), z += i < 0 ? std::string(text, w.len()) : data[(size_t)i];
      cd.append((char*)head, (size_t)put_central(x, dos, head));
    }
    const uint32_t at = (uint32_t)z.size();
    z += cd, z.append((char*)head, (size_t)put_end(m->n + 1, at, (uint32_t)cd.size(), head));
    NEED(up::layout_and_render(*m, data, epoch, &theirs));
    if (z != theirs) {
      size_t i = 0;
      while (i < z.size() && i < theirs.size() && z[i] == theirs[i]) ++i;
      printf("differ at %zu (sizes %zu, 0.5.3 %zu): here <%.80s>, 0.5.3 <%.80s>\n", i, z.size(), theirs.size(), z.c_str() + (i > 30 ? i - 30 : 0), theirs.c_str() + (i > 30 ? i - 30 : 0));
      NEED(false);
    }
    std::string a, b;
    NEED(read_here(z, &a) && up::read(z, &b));
    NEED(a == b && a == dump(*m));
    for (int k = 0; k < (n > 100 ? 1 : 6); ++k) {   // damage: in the manifest or anywhere, or cut
      std::string bad = z;
      const int how = R(4);
      if (how == 0) bad.resize((size_t)R((int)bad.size()));
      else if (how == 1) bad[(size_t)R((int)bad.size())] ^= (char)(1 << R(8));
      else if (how == 2) bad[at + (size_t)R((int)(bad.size() - at))] ^= (char)(1 << R(8));
      else {   // the manifest, its CRC made right: the text itself is judged
        bad[self.data + (size_t)R((int)self.size)] = "\"{}[],:0a\\"[R(10)];
        const uint32_t c = core::lib::crc32(0, bad.data() + self.data, self.size);
        for (int i = 0; i < 4; ++i) bad[14 + (size_t)i] = bad[at + 16 + (size_t)i] = (char)(c >> 8 * i);
      }
      std::string da, db;
      const bool ta = read_here(bad, &da), tb = up::read(bad, &db);
      if (ta != tb || da != db) { printf("how %d: here %d, 0.5.3 %d\n", how, ta, tb); NEED(false); }
      ++(ta ? taken : refused);
    }
  }
  printf("%d bundles the same as 0.5.3's; of the damaged ones both took %d and refused %d", rounds, taken, refused);
  printf("; the longest step %.1f us\n", worst);
}
