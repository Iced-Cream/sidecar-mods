// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/bundlefile.cpp - see bundlefile.h.
#include <stddef.h>

extern "C" int sniprintf(char* out, size_t cap, const char* f, ...);   // ../play/libc.cpp

#include "bundlefile.h"
#include "text.h"

#include "../../upstream/core/bundle/json.cpp"
#include "../../upstream/core/lib/sha256.cpp"

namespace bundle {
namespace {
constexpr int kReader = 1;                          // the newest min_reader read here
constexpr uint32_t kLocalSig = 0x04034b50, kCentralSig = 0x02014b50, kEndSig = 0x06054b50;
const char* const kKindNames[kKinds] = {"pool", "project", "sample", "sfz", "take", "song", "seq", "package", "rytm"};

uint8_t* p16(uint8_t* p, uint32_t v) { return p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p + 2; }
uint8_t* p32(uint8_t* p, uint32_t v) { return p16(p16(p, v), v >> 16); }
uint32_t g16(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
uint32_t g32(const uint8_t* p) { return g16(p) | g16(p + 2) << 16; }
uint32_t chain_of(const char* s) {
  uint32_t h = 2166136261u;
  for (; *s; ++s) h = (h ^ (uint8_t)*s) * 16777619u;
  return (h ^ h >> 12) & 4095;
}
bool path_ok(const char* p) { return p[0] == '/' && name_ok(p + 1); }
}  // namespace

bool name_ok(const char* n) {
  const size_t l = strlen(n);
  if (!l || l >= (size_t)kName) return false;
  for (size_t i = 0, from = 0; i <= l; ++i) {
    const uint8_t c = (uint8_t)n[i];
    if (c == '/' || !c) {
      const size_t k = i - from;
      if (!k || (n[from] == '.' && (k == 1 || (k == 2 && n[from + 1] == '.')))) return false;
      from = i + 1;
    } else if (c < 0x20 || c == 0x7F || c == '\\' || c == ':') {
      return false;
    }
  }
  return true;
}

void Manifest::clear() {
  memset(this, 0, offsetof(Manifest, e));
  version = 1, min_reader = 1;
  for (int& c : chain) c = -1;
}
int Manifest::find(const char* name) const {
  int i = chain[chain_of(name)];
  while (i >= 0 && !txt::same(e[i].name, name)) i = e[i].next;
  return i;
}
int Manifest::add(const char* name, int kind) {
  if (n >= kEntries || !name_ok(name) || txt::same(name, "manifest.json") || find(name) >= 0) return -1;
  Entry& x = e[n];
  memset(&x, 0, sizeof x);
  txt::copy(x.name, sizeof x.name, name);
  x.kind = (uint8_t)kind, x.first = n_paths;
  int& c = chain[chain_of(name)];
  x.next = c, c = n;
  return n++;
}
bool Manifest::add_path(int i, const char* p) {
  if (n_paths >= kPaths || i != n - 1 || !path_ok(p)) return false;
  txt::copy(path[n_paths++], kCardPath, p);
  return ++e[i].paths, true;
}
void Manifest::add_missing(const char* p) {
  if (n_missing < kMissing) txt::copy(missing[n_missing++], kCardPath, p);
}
void Manifest::add_format(const char* name, int ver) {
  for (int i = 0; i < n_formats; ++i)
    if (txt::same(formats[i].name, name)) {
      if (ver > formats[i].ver) formats[i].ver = ver;
      return;
    }
  if (n_formats >= 8 || !name[0] || strlen(name) >= sizeof formats[0].name) return;
  txt::copy(formats[n_formats].name, sizeof formats[0].name, name), formats[n_formats++].ver = ver;
}

void ManifestWriter::start(const Manifest* what, char* buf, uint32_t cap) {
  o.begin(buf, cap), m = what, at = rytm = -1, bytes = 0;
  for (int& c : count) c = 0;
}
int ManifestWriter::step() {
  const auto text = [this](const char* before, const char* s) { o.raw(before), o.str(s); };
  const auto number = [this](const char* before, uint64_t v) { o.raw(before), o.num(v); };
  if (at < 0) {
    number("{\"format\":\"sidecar-bundle\",\"version\":", (uint64_t)m->version);
    number(",\"min_reader\":", (uint64_t)m->min_reader);
    text(",\"created\":", m->created), text(",\"clock\":", m->clock);
    text(",\n\"sidecar\":{\"version\":", m->sidecar), text(",\"board\":", m->board);
    text("},\n\"project\":{\"rytm_name\":", m->rytm_name), text(",\"key\":", m->key);
    o.raw("},\n\"prints\":[],\n\"fxprints\":[],\n\"slots\":[");
    for (int i = 0; i < m->n_slots; ++i) {
      number(i ? ",{\"slot\":" : "{\"slot\":", (uint64_t)m->slot_no[i]), text(",\"id\":", m->slot_id[i]), text(",\"ver\":", m->slot_ver[i]);
      text(",\"name\":", m->slot_name[i]), number(",\"fp\":", (uint64_t)m->slot_fp[i]), o.raw(",\"packages\":{}}");
    }
    o.raw("],\n\"fxslots\":[],\n\"global_info\":{\"sendfx_route\":\"\",\"fx_in\":\"\"}");
    number(",\n\"formats\":{\"sqp\":", (uint64_t)m->sqp), number(",\"song\":", (uint64_t)m->song);
    number(",\"slots\":", (uint64_t)m->slots);
    for (int i = 0; i < m->n_formats; ++i) o.raw(","), o.key(m->formats[i].name), o.num((uint64_t)m->formats[i].ver);
    o.raw("},\n\"entries\":[");
  } else if (at < m->n) {
    const Entry& x = m->e[at];
    char h[65];
    core::lib::hex(x.sha, 32, h);
    text(at ? ",\n{\"name\":" : "\n{\"name\":", x.name), text(",\"kind\":", kKindNames[x.kind]);
    number(",\"size\":", x.size), text(",\"sha256\":", h);
    for (int k = 0; k < x.paths; ++k) text(k ? "," : ",\"paths\":[", m->path[x.first + k]);
    if (x.paths) o.raw("]");
    if (x.kind == kSfz) o.raw(x.abs_refs ? ",\"abs_refs\":true" : ",\"abs_refs\":false");
    if (x.fmt[0]) text(",\"format\":{\"name\":", x.fmt), number(",\"version\":", (uint64_t)x.fmt_ver), o.raw("}");
    o.raw("}");
    bytes += x.size, ++count[x.kind];
    if (x.kind == kRytm) rytm = at;
  } else if (at < m->n + m->n_missing) {
    text(at == m->n ? "],\n\"missing\":[" : ",", m->missing[at - m->n]);
  } else {
    if (!m->n_missing) o.raw("],\n\"missing\":[");
    if (rytm >= 0) {
      char h[65];
      core::lib::hex(m->e[rytm].sha, 32, h);
      text("],\n\"rytm_file\":{\"name\":", m->e[rytm].name), number(",\"size\":", m->e[rytm].size), text(",\"sha256\":", h), o.raw("}");
    } else {
      o.raw("],\n\"rytm_file\":null");
    }
    number(",\n\"totals\":{\"entries\":", (uint64_t)m->n), number(",\"bytes\":", bytes);
    number(",\"samples\":", (uint64_t)(count[kSample] + count[kTake])), number(",\"songs\":", (uint64_t)count[kSong]);
    number(",\"patterns\":", (uint64_t)count[kSeq]), number(",\"packages\":", (uint64_t)count[kPackage]), o.raw("}}\n");
    return o.over ? -1 : 0;
  }
  ++at;
  return o.over ? -1 : 1;
}

void ManifestReader::start(const char* text, uint32_t n, Manifest* to) {
  j.begin(text, n), m = to, in = 0, format = entries = false, err[0] = 0;
  m->clear();
  m->version = m->min_reader = 0;
  if (n > kText) bad("over 1 MB");
  else if (!j.obj_begin()) bad(j.err);
}
bool ManifestReader::bad(const char* what) {
  if (!err[0]) sniprintf(err, sizeof err, "manifest: %s", what);
  return false;
}
bool ManifestReader::str(char* out, int cap, const char* what) { return j.str(out, (uint32_t)cap) || bad(what); }
bool ManifestReader::num(int64_t* v, int64_t lo, int64_t hi, const char* what) {
  return (j.num(v) && *v >= lo && *v <= hi) || bad(what);
}
int ManifestReader::step() {   // a member, an entry or a missing file
  if (err[0]) return -1;
  char k[64], v[kCardPath];
  if (in) {
    if (!j.arr_more()) in = 0;
    else if (in == 1) entry();
    else if (str(v, sizeof v, "missing")) m->add_missing(v);
  } else if (j.next_key(k, sizeof k)) {
    member(k);
  } else if (!j.err) {
    return end();
  }
  if (j.err) bad(j.err);
  return err[0] ? -1 : 1;
}
bool ManifestReader::member(const char* key) {
  char k[64], v[kCardPath];
  int64_t x;
  if (txt::same(key, "format")) {
    if (!j.str(v, sizeof v) || !txt::same(v, "sidecar-bundle")) return bad("not a Sidecar bundle");
    return format = true;
  }
  if (txt::same(key, "version")) return num(&x, 1, 1000000, "version") && (m->version = (int)x, true);
  if (txt::same(key, "min_reader")) return num(&x, 1, 1000000, "min_reader") && (m->min_reader = (int)x, true);
  if (txt::same(key, "created")) return str(m->created, sizeof m->created, "created");
  if (txt::same(key, "clock")) return str(m->clock, sizeof m->clock, "clock");
  const bool sidecar = txt::same(key, "sidecar");
  if (sidecar || txt::same(key, "project")) {
    if (!j.obj_begin()) return bad(key);
    while (j.next_key(k, sizeof k)) {
      bool ok;
      if (sidecar && txt::same(k, "version")) ok = j.str(m->sidecar, sizeof m->sidecar);
      else if (sidecar && txt::same(k, "board")) ok = j.str(m->board, sizeof m->board);
      else if (!sidecar && txt::same(k, "rytm_name")) ok = j.str(m->rytm_name, sizeof m->rytm_name);
      else if (!sidecar && txt::same(k, "key")) ok = j.str(m->key, sizeof m->key);
      else ok = j.skip();
      if (!ok) return bad(key);
    }
    return true;
  }
  if (txt::same(key, "slots")) {   // the user machines it wants (project/slots.txt is what counts)
    if (!j.arr_begin()) return bad("slots");
    while (j.arr_more()) {
      if (m->n_slots >= 5) return bad("too many slots");
      if (!j.obj_begin()) return bad("slots");
      const int s = m->n_slots++;
      while (j.next_key(k, sizeof k)) {
        const bool ok = txt::same(k, "id") ? j.str(m->slot_id[s], sizeof m->slot_id[s])
                      : txt::same(k, "ver") ? j.str(m->slot_ver[s], sizeof m->slot_ver[s]) : j.skip();
        if (!ok) return bad("slots");
      }
    }
    return true;
  }
  if (txt::same(key, "formats")) {
    if (!j.obj_begin()) return bad("formats");
    while (j.next_key(k, sizeof k)) {
      if (!num(&x, 0, 1000, "formats")) return false;
      if (txt::same(k, "sqp")) m->sqp = (int)x;
      else if (txt::same(k, "song")) m->song = (int)x;
      else if (txt::same(k, "slots")) m->slots = (int)x;
      else m->add_format(k, (int)x);
    }
    return true;
  }
  if (txt::same(key, "entries")) return in = 1, entries = true, j.arr_begin() || bad("entries");
  if (txt::same(key, "missing")) return in = 2, j.arr_begin() || bad("missing");
  return j.skip() || bad(j.err ? j.err : "a value");
}
bool ManifestReader::entry() {
  char k[64], v[80], name[kName] = "", fmt[16] = "";
  uint8_t sha[32];
  int kind = -1, first = m->n_paths;
  int64_t size = -1, ver = 0;
  bool abs = false, has_sha = false;
  if (!j.obj_begin()) return bad("entries");
  while (j.next_key(k, sizeof k)) {
    if (txt::same(k, "name")) {
      if (!str(name, sizeof name, "an entry name")) return false;
    } else if (txt::same(k, "kind")) {
      if (!str(v, 16, "an entry kind")) return false;
      kind = -1;
      for (int i = 0; i < kKinds; ++i)
        if (txt::same(v, kKindNames[i])) kind = i;
    } else if (txt::same(k, "size")) {
      if (!num(&size, 0, 0xFFFFFFFFll, "an entry size")) return false;
    } else if (txt::same(k, "sha256")) {
      if (!str(v, sizeof v, "an entry sha256") || !(has_sha = core::lib::unhex(v, sha, 32))) return bad("an entry's sha256");
    } else if (txt::same(k, "abs_refs")) {
      if (!j.boolean(&abs)) return bad("abs_refs");
    } else if (txt::same(k, "format")) {
      if (!j.obj_begin()) return bad("an entry format");
      while (j.next_key(k, sizeof k)) {
        if (txt::same(k, "name")) { if (!str(fmt, sizeof fmt, "an entry format")) return false; }
        else if (txt::same(k, "version")) { if (!num(&ver, 0, 1000000, "an entry format version")) return false; }
        else if (!j.skip()) return bad("an entry format");
      }
    } else if (txt::same(k, "paths")) {
      if (!j.arr_begin()) return bad("paths");
      while (j.arr_more()) {
        if (m->n_paths >= kPaths) return bad("too many paths");
        char* p = m->path[m->n_paths];
        if (!str(p, kCardPath, "a path")) return false;
        if (!path_ok(p)) return bad("an unsafe path");
        ++m->n_paths;
      }
    } else if (!j.skip()) {
      return bad("entries");
    }
  }
  if (j.err) return bad(j.err);
  if (!name_ok(name)) return bad("an unsafe entry name");
  if (kind < 0) return bad("an entry of an unknown kind");
  if (size < 0) return bad("an entry without a size");
  if (!has_sha) return bad("an entry's sha256");
  if (m->n >= kEntries) return bad("too many entries");
  const int i = m->add(name, kind);
  if (i < 0) return bad("an entry named twice");
  Entry& x = m->e[i];
  x.size = (uint32_t)size, x.abs_refs = abs, x.first = first, x.paths = m->n_paths - first, x.fmt_ver = (int)ver;
  memcpy(x.sha, sha, 32), txt::copy(x.fmt, sizeof x.fmt, fmt);
  return true;
}
int ManifestReader::end() {
  j.ws();
  if (j.at != j.n) bad("text after the manifest");
  else if (!format) bad("not a Sidecar bundle");
  else if (!m->version || !m->min_reader) bad("no version");
  else if (m->min_reader > kReader)
    sniprintf(err, sizeof err, "this bundle needs a newer Sidecar (bundle reader %d, this one reads %d)", m->min_reader, kReader);
  else if (!entries) bad("no entries");
  else if (!m->key[0]) bad("no project key");
  return err[0] ? -1 : 0;
}

int put_local(Entry* e, uint64_t at, uint32_t dos, uint8_t* b) {
  const uint32_t nl = (uint32_t)strlen(e->name);
  const uint64_t base = at + 30 + nl;
  const uint32_t pad = (uint32_t)((kAlign - (base + 6) % kAlign) % kAlign) + 6;   // Android zipalign's field, 0xD935
  if (base + pad + e->size > kMost) return 0;
  e->local = (uint32_t)at, e->data = (uint32_t)(base + pad);
  uint8_t* p = p16(p16(p16(p32(b, kLocalSig), 10), 0x0800), 0);   // (UTF-8 names, stored)
  p = p32(p32(p32(p16(p16(p, dos), dos >> 16), e->crc), e->size), e->size);
  p = p16(p16(p, nl), pad);
  memcpy(p, e->name, nl), p += nl;
  memset(p, 0, pad);
  p16(p16(p16(p, 0xD935), pad - 4), kAlign);
  return (int)(30 + nl + pad);
}
int put_central(const Entry& e, uint32_t dos, uint8_t* b) {
  const uint32_t nl = (uint32_t)strlen(e.name);
  uint8_t* p = p16(p16(p16(p16(p32(b, kCentralSig), 0x0314), 10), 0x0800), 0);
  p = p32(p32(p32(p16(p16(p, dos), dos >> 16), e.crc), e.size), e.size);
  p = p16(p16(p16(p16(p16(p, nl), 0), 0), 0), 0);
  p = p32(p32(p, 0100644u << 16), e.local);
  memcpy(p, e.name, nl);
  return (int)(46 + nl);
}
int put_end(int n, uint32_t cd_at, uint32_t cd_size, uint8_t* b) {
  p16(p32(p32(p16(p16(p16(p16(p32(b, kEndSig), 0), 0), (uint32_t)n), (uint32_t)n), cd_size), cd_at), 0);
  return kEnd;
}
uint32_t dos_time(uint32_t t) {
  if (t < 315532800u) t = 315532800u;   // 1980
  uint32_t days = t / 86400 - 3652, y = 1980;
  const uint32_t s = t % 86400;
  for (uint32_t k; days >= (k = y % 4 || y == 2100 ? 365 : 366); ++y) days -= k;
  static const uint8_t kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  uint32_t mo = 0;
  for (uint32_t k; days >= (k = kDays[mo] + (mo == 1 && !(y % 4) && y != 2100)); ++mo) days -= k;
  return ((y - 1980) << 9 | (mo + 1) << 5 | (days + 1)) << 16 | s / 3600 << 11 | s / 60 % 60 << 5 | s % 60 / 2;
}

bool get_end(const uint8_t* p, uint64_t file, Dir* d, const char** err) {
  const auto no = [err](const char* why) { return *err = why, false; };
  if (file < (uint64_t)kEnd || file > kMost) return no(file > kMost ? "over 4 GB: not a bundle" : "not a bundle (too short)");
  if (g32(p) != kEndSig) return no("not a bundle (no ZIP end record, or a ZIP comment)");
  d->n = (int)g16(p + 10), d->size = g32(p + 12), d->at = g32(p + 16);
  if (g16(p + 4) || g16(p + 6) || g16(p + 8) != g16(p + 10)) return no("a split ZIP: not a bundle");
  if (d->at == 0xFFFFFFFFu || d->n == 0xFFFF) return no("a ZIP64 archive: not a bundle");
  if ((uint64_t)d->at + d->size + kEnd != file) return no("the ZIP directory is not where the end record says");
  if (d->n < 1) return no("an empty ZIP");
  if (d->n > kEntries + 1) return no("too many entries for this Sidecar");
  return true;
}
int get_central(const uint8_t* p, uint32_t left, const Dir& d, Entry* e, const char** err) {
  const auto no = [err](const char* why) { return *err = why, -1; };
  if (left < 46 || g32(p) != kCentralSig) return no("a damaged ZIP directory");
  const uint32_t nl = g16(p + 28), all = 46 + nl + g16(p + 30) + g16(p + 32), flags = g16(p + 8);
  if (nl >= (uint32_t)kName || all > left) return no("a damaged ZIP directory");
  memset(e, 0, sizeof *e);
  memcpy(e->name, p + 46, nl);
  if (strlen(e->name) != nl || !name_ok(e->name)) return no("an unsafe entry name");
  if (flags & 9 || g16(p + 10)) return no("an encrypted, compressed or streamed entry: not a bundle's");
  e->crc = g32(p + 16), e->size = g32(p + 20), e->local = g32(p + 42);
  if (g32(p + 24) != e->size) return no("sizes differ in the ZIP directory");
  if (e->local >= d.at) return no("an entry starts past its data");
  return (int)all;
}
bool get_local(const uint8_t* p, uint32_t n, uint64_t end, Entry* e, const char** err) {
  const auto no = [err](const char* why) { return *err = why, false; };
  if (n < 30 || g32(p) != kLocalSig) return no("a damaged local header");
  const uint32_t nl = g16(p + 26);
  if (nl != strlen(e->name) || 30 + nl > n || memcmp(p + 30, e->name, nl)) return no("an entry's names differ");
  if (g16(p + 6) & 9 || g16(p + 8) || g32(p + 14) != e->crc || g32(p + 18) != e->size || g32(p + 22) != e->size)
    return no("an entry's headers differ");
  const uint64_t data = (uint64_t)e->local + 30 + nl + g16(p + 28);
  if (data + e->size > end) return no("an entry's data overlaps the next");
  return e->data = (uint32_t)data, true;
}

}  // namespace bundle
