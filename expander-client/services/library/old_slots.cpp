// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/old_slots.cpp - see old_slots.h.
#include "old_slots.h"

namespace old {
namespace {
constexpr uint64_t kAgainUs = 50000;
constexpr int kTries = 40, kBite = 1024;       // characters a step
void trim(char* s) {
  size_t n = strlen(s);
  while (n && s[n - 1] == ' ') s[--n] = 0;
}
}  // namespace

void Slots::init(const int* adopt_job) {
  memset(static_cast<void*>(this), 0, sizeof *this);
  adopt = adopt_job;
}
void Slots::stop() {
  if (job > 0) exb_job_cancel(job);            // (the memory is this instance's again)
  st = kIdle, job = 0, over = false;
}
void Slots::start(const char* k) {
  struct exb_project p;
  stop();
  for (int& x : n) x = -1;
  key[0] = names[0] = 0, several = false, found = m = tries = 0, retry_at = 0, pos = 0, parsing = prev = false, what = kMap;
  st = kWait;
  if (k) txt::copy(key, sizeof key, k);
  else if (exb_project(&p)) st = kIdle, over = true;
  else txt::copy(name, sizeof name, p.name), trim(name);
}
bool Slots::done(const struct exb_event& e) {
  if (job <= 0 || e.a != (uint32_t)job) return false;
  job = tries = 0;
  if (st == kFile) {
    if (e.b == EXB_DONE_ABSENT && !prev) return prev = true;   // (0.5.3 was cut between its two renames)
    n[what] = !e.b && e.n <= (uint32_t)kMost ? (int)e.n : e.b == EXB_DONE_ABSENT ? -1 : -2;
    text[what][n[what] < 0 ? 0 : n[what]] = 0;
    return next(), true;
  }
  if (e.b) return next(), true;
  len = (int)e.n, at = 0, eof = len < (int)sizeof buf, parsing = true, pos += e.n;
  return true;
}
void Slots::line() {
  char k[kKey], w[kKey];
  ln[m] = 0, m = 0;
  if (!project(ln, k, w) || txt::same(k, "@000")) return;
  trim(w);
  if (!txt::same(w, name)) return;
  txt::copy(key, sizeof key, k);
  txt::Out o(names + strlen(names), (int)(sizeof names - strlen(names)));
  o.raw(found++ ? ", " : "").raw(k);
}
void Slots::next() {
  parsing = prev = false;
  if (st == kFile) {
    if (++what == kTexts) st = kIdle, over = true;
    return;
  }
  if (found > 1) {
    char t[159];
    txt::Out o(t, sizeof t);
    exb_log(o.raw("um: several 0.5.3 projects are named ").raw(name).raw(" (").raw(names).raw("): pool=import:<key> takes one").b);
    several = over = true, st = kIdle;
    return;
  }
  if (!found) key_of_name(name, key);
  st = kFile;
}
void Slots::step(uint64_t now) {
  if (st == kIdle || job > 0 || now < retry_at) return;
  if (st == kWait) {
    if (*adopt > 0) return;
    st = key[0] ? kFile : kIndex;
  }
  if (parsing) {
    for (int b = 0; b < kBite && at < len; ++b) {
      const char c = buf[at++];
      if (c == '\n') line();
      else if (c != '\r' && m < (int)sizeof ln - 1) ln[m++] = c;
    }
    if (at < len) return;
    parsing = false;
    if (!eof) return;
    if (m) line();
    return next();
  }
  static const char* const kFolders[kTexts] = {"slots/", "slots/", "fxslots/"};
  char p[80];
  txt::Out o(p, sizeof p);
  o.raw("shared/rytm/");
  if (st == kIndex) o.raw("projects.txt");
  else o.raw(kFolders[what]).raw(key).raw(what == kInf ? ".inf" : ".txt").raw(prev ? ".prev" : "");
  job = st == kIndex ? exb_file_read(p, pos, buf, sizeof buf) : exb_file_read(p, 0, text[what], kMost + 1);
  if (job > 0) return;
  job = 0, retry_at = now + kAgainUs;          // (too many jobs)
  if (++tries < kTries) return;
  tries = 0;
  if (st == kFile) n[what] = -2;
  next();
}
uint32_t Slots::due(uint64_t now) const {
  if (st == kIdle || job > 0 || (st == kWait && *adopt > 0)) return ~0u;
  return now < retry_at ? (uint32_t)(retry_at - now) : 0;
}

}  // namespace old
