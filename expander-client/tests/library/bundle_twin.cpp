// SPDX-License-Identifier: GPL-3.0-or-later
// tests/library/bundle_twin.cpp - 0.5.3's own bundle writer and reader, for bundle_check.cpp. Compiled with
// -I<sidecar-firmware>/core, in names of its own so that both can be in one program.
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <strings.h>
#include <vector>

#define sniprintf snprintf
#define core twin
#include "bundle/zip.h"
#include "bundle/manifest.h"
#include "lib/sha256.cpp"
#include "bundle/json.cpp"
#include "bundle/zip.cpp"
#include "bundle/manifest.cpp"
#undef core

#include "../../services/library/bundlefile.h"

namespace up {
using namespace twin::bundle;
static Manifest& mine() {
  static Manifest m{};
  m.alloc(4096, 8192, 256);
  return m;
}
bool layout_and_render(const ::bundle::Manifest& a, const std::vector<std::string>& data, uint32_t epoch, std::string* out) {
  Manifest& m = mine();
  strcpy(m.created, a.created), strcpy(m.clock, a.clock), strcpy(m.sc_version, a.sidecar), strcpy(m.board, a.board);
  strcpy(m.rytm_name, a.rytm_name), strcpy(m.key, a.key), m.f_song = a.song;
  for (int i = 0; i < a.n_formats; ++i) m.add_format(a.formats[i].name, a.formats[i].ver);
  for (int i = 0; i < a.n; ++i) {
    const ::bundle::Entry& x = a.e[i];
    MEntry& e = m.e[m.add_entry(x.name, x.kind)];
    e.size = x.size, e.crc = x.crc, e.abs_refs = x.abs_refs, memcpy(e.sha, x.sha, 32), strcpy(e.fmt, x.fmt), e.fmt_ver = x.fmt_ver;
    for (int k = 0; k < x.paths; ++k) m.add_path(i, a.path[x.first + k]);
  }
  for (int i = 0; i < a.n_missing; ++i) strcpy(m.missing[m.nmissing++], a.missing[i]);
  static char text[kManifestMax];
  static ZEntry z[4097];
  JOut o;
  o.begin(text, sizeof text);
  if (!write_manifest(m, o)) return false;
  memset(z, 0, sizeof z);
  strcpy(z[0].name, "manifest.json"), z[0].size = o.n, z[0].crc = crc32(0, text, o.n);
  for (int i = 0; i < m.ne; ++i) strcpy(z[i + 1].name, m.e[i].name), z[i + 1].size = m.e[i].size, z[i + 1].crc = m.e[i].crc;
  uint16_t d, t;
  Layout L;
  dos_time(epoch, &d, &t);
  if (!layout(z, m.ne + 1, d, t, &L)) return false;
  out->resize(L.total);
  struct Ctx { const std::vector<std::string>* data; } c{&data};
  const auto fn = [](void* x, int e, uint32_t off, uint8_t* buf, uint32_t n) {
    memcpy(buf, (e ? (*static_cast<Ctx*>(x)->data)[(size_t)e - 1].data() : text) + off, n);
    return true;
  };
  return render(z, L, 0, (uint8_t*)&(*out)[0], (uint32_t)L.total, fn, &c);
}
bool read(const std::string& f, std::string* s) {   // as import.cpp's VERIFY, on a file in memory
  static ZEntry z[4097];
  char err[200];
  ZRead r;
  const uint8_t* b = (const uint8_t*)f.data();
  if (f.size() < kEocdTail || !eocd(b + f.size() - kEocdTail, kEocdTail, f.size(), &r, err, sizeof err)) return false;
  if (r.n > 4097 || !central(b + r.cd_off, r, z, 4097, err, sizeof err)) return false;
  for (int i = 0; i < r.n; ++i) {
    const uint64_t next = i + 1 < r.n ? z[i + 1].local : r.cd_off;
    if (!local(b + z[i].local, (uint32_t)(next - z[i].local), &z[i], next, err, sizeof err)) return false;
    if (crc32(0, b + z[i].data, z[i].size) != z[i].crc) return false;
  }
  if (strcmp(z[0].name, "manifest.json")) return false;
  Manifest& m = mine();
  if (!read_manifest(f.data() + z[0].data, z[0].size, &m, err, sizeof err)) return false;
  *s = std::to_string(m.version) + " " + std::to_string(m.min_reader) + " " + m.created + "|" + m.clock + "|" + m.sc_version + "|" + m.board + "|" + m.rytm_name + "|" + m.key;
  *s += " " + std::to_string(m.f_sqp) + " " + std::to_string(m.f_song) + " " + std::to_string(m.f_slots);
  for (int i = 0; i < m.nformats; ++i) *s += std::string(" ") + m.formats[i].name + std::to_string(m.formats[i].ver);
  for (int i = 0; i < m.ne; ++i) {
    const MEntry& x = m.e[i];
    char h[65];
    hex(x.sha, 32, h);
    *s += std::string("\n") + x.name + " " + std::to_string(x.kind) + " " + std::to_string(x.size) + " " + h + " " + std::to_string(x.abs_refs) + " " + x.fmt + std::to_string(x.fmt_ver);
    for (int k = 0; k < x.npaths; ++k) *s += std::string(" ") + m.p[x.first_path + k].path;
  }
  for (int i = 0; i < m.nmissing; ++i) *s += std::string("\n?") + m.missing[i];
  return true;
}
}  // namespace up
