// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/old_presets.cpp - see old_presets.h.
#include "old_presets.h"

namespace old {

using presets::kFm;
using presets::kJuno;
using presets::kKinds;
using presets::Row;

namespace {
constexpr uint64_t kAgainUs = 50000;
constexpr int kTries = 40, kBite = 1024;       // characters a step
const char* const kNames[kKinds] = {"JUNO", "FM"};
void trim(char* s) {
  size_t n = strlen(s);
  while (n && s[n - 1] == ' ') s[--n] = 0;
}
bool hex(const char* s, int n, uint8_t* out) {   // n bytes
  for (int i = 0; i < 2 * n; ++i) {
    const int c = txt::lower((uint8_t)s[i]), v = digit((char)c) ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
    if (v < 0) return false;
    out[i / 2] = (uint8_t)(i & 1 ? out[i / 2] | v : v << 4);
  }
  return true;
}
}  // namespace

void preset_line(int kind, const char* s, Row* r) {
  memset(r, 0, sizeof *r);
  if (kind == kJuno) {
    if (!hex(s, presets::kJunoBytes, r->b)) return;
    if (s[36] == '\t') txt::copy(r->name, presets::kName, s + 37);
    r->used = r->have = true;
    return;
  }
  if (!hex(s, 16, r->md5) || s[32] != '\t' || !digit(s[33])) return;
  const char* p = s + 33;
  int v = 0;
  for (; digit(*p); ++p)
    if ((v = v * 10 + (*p - '0')) >= presets::kBank) return;
  r->voice = (uint8_t)v, r->used = true;
  if (*p != '\t') return;
  const char* tab = txt::find(++p, '\t');
  txt::copy(r->name, presets::kFmName, p, tab ? (size_t)(tab - p) : strlen(p));
  r->have = tab && hex(tab + 1, presets::kFmBytes, r->b);
}

void preset_row(presets::Lists* l, int kind, const char* s) {
  presets::Lists::List& x = l->l[kind];
  Row* r = &x.row[x.n];
  preset_line(kind, s, r);
  if (r->used && !r->have)                     // of before 0.4.0: a ROM bank's voice is here, a card's comes with the card's index
    for (int b = 0; b < presets::kRomBanks; ++b)
      if (!memcmp(r->md5, l->rom_md5[b], 16)) memcpy(r->b, presets::rom_voice(b * presets::kBank + r->voice), presets::kFmBytes), r->have = true;
  ++x.n;
}

void Presets::init(presets::Lists* lists, const int* adopt_job) {
  memset(static_cast<void*>(this), 0, sizeof *this);
  l = lists, adopt = adopt_job;
}
void Presets::stop() {
  if (job > 0) exb_job_cancel(job);            // (the memory is this instance's again)
  st = kIdle, job = 0;
}
void Presets::start() {
  struct exb_project p;
  stop();
  if (!(wants(kJuno) || wants(kFm)) || exb_project(&p)) return l->imported();
  txt::copy(name, sizeof name, p.name), trim(name);
  key[0] = several[0] = 0, found = taken = 0, asked = false, st = kWait;
}
bool Presets::start(const char* k) {
  if (st != kIdle || !l->ready() || !is_key(k) || !(wants(kJuno) || wants(kFm))) return false;
  txt::copy(key, sizeof key, k);
  l->load = presets::Lists::kLoads;            // they wait again
  return taken = 0, asked = true, st = kWait, true;
}
void Presets::open(int s, int k) {
  st = (uint8_t)s, kind = k, job = tries = n = at = len = 0, retry_at = 0, pos = 0;
  prev = eof = parsing = false;
}
void Presets::read(uint64_t now) {
  if (now < retry_at) return;
  char p[80] = "shared/rytm/projects.txt";
  if (st == kFile) {
    txt::Out o(p, sizeof p);
    o.raw(kind == kJuno ? "shared/rytm/juno/" : "shared/rytm/fm/").raw(key).raw(".txt").raw(prev ? ".prev" : "");
  }
  job = exb_file_read(p, pos, buf, sizeof buf);
  if (job > 0) return;
  job = 0, retry_at = now + kAgainUs;          // (too many jobs)
  if (++tries < kTries) return;
  if (st == kFile) l->lock(kind, "0.5.3's file cannot be read");
  next();
}
bool Presets::done(const struct exb_event& e) {
  if (job <= 0 || e.a != (uint32_t)job) return false;
  job = 0;
  if (e.b == EXB_DONE_ABSENT && !pos) {
    if (st == kFile && !prev) prev = true;     // (0.5.3 was cut between its two renames)
    else next();
  } else if (e.b) {
    if (st == kFile) l->lock(kind, "0.5.3's file cannot be read");
    next();
  } else {
    len = (int)e.n, at = 0, eof = len < (int)sizeof buf, parsing = true;
    if (!pos && st == kFile) l->l[kind].n = 0, taken |= 1 << kind;
    pos += (uint32_t)len;
  }
  return true;
}
void Presets::line() {
  text[n] = 0, n = 0;
  if (st == kFile) {
    return preset_row(l, kind, text);
  }
  char k[kKey], m[kKey];
  if (!project(text, k, m) || txt::same(k, "@000")) return;
  trim(m);
  if (!txt::same(m, name)) return;
  txt::copy(key, sizeof key, k);
  txt::Out o(several + strlen(several), (int)(sizeof several - strlen(several)));
  o.raw(found++ ? ", " : "").raw(k);
}
void Presets::next() {
  parsing = false;
  if (st == kIndex) {
    if (found > 1) {
      char t[159];
      txt::Out o(t, sizeof t);
      exb_log(o.raw("presets: several 0.5.3 projects are named ").raw(name).raw(" (").raw(several).raw("): pool=import:<key> takes one").b);
      return end();
    }
    if (!found) key_of_name(name, key);
    open(kFile, kJuno);
  } else if (kind == kJuno) {
    open(kFile, kFm);
  } else {
    end();
  }
}
void Presets::end() {
  st = kIdle;
  char t[159];
  txt::Out o(t, sizeof t);
  o.raw("presets: taken over from 0.5.3 (").raw(key).ch(')');
  for (int k = 0; k < kKinds; ++k) {
    presets::Lists::List& x = l->l[k];
    if (!(taken >> k & 1) || x.locked) continue;
    l->trim(k), x.own = true, x.dirty = k == kJuno ? 1 : 6;
    o.raw(k && taken & 1 ? ", " : ": ").raw(kNames[k]).ch(' ').num((uint32_t)l->used(k));
  }
  if (taken) exb_log(t);
  l->imported();
}
void Presets::step(uint64_t now) {
  if (st == kIdle || job > 0) return;
  if (st == kWait) {
    if (*adopt > 0) return;
    if (asked) open(kFile, kJuno);
    else open(kIndex, 0);
  }
  if (st == kFile && !wants(kind)) return next();
  if (!parsing) return read(now);
  const int cap = st == kIndex ? (int)sizeof text : kind == kJuno ? kJunoLine : kPresetLine;
  for (int b = 0; b < kBite && at < len; ++b) {
    const char c = buf[at++];
    if (c == '\n') {
      line();
      if (st == kFile && l->l[kind].n == presets::kRows) return next();
    } else if (c != '\r' && n < cap - 1) {
      text[n++] = c;
    }
  }
  if (at < len) return;
  parsing = false;
  if (!eof) return;
  if (n) line();
  next();
}
uint32_t Presets::due(uint64_t now) const {
  if (st == kIdle || job > 0 || (st == kWait && *adopt > 0)) return ~0u;
  return now < retry_at ? (uint32_t)(retry_at - now) : 0;
}

}  // namespace old
