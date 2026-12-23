// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/takes.cpp - see takes.h.
#include "takes.h"

namespace takes {
namespace {
constexpr int kBite = 8;                  // folders a step takes in

// "_YYYY-MM-DD_HHMM" at s: FAT's date and time, 0 not one
uint32_t date_at(const char* s) {
  static const char kForm[] = "_0000-00-00_0000";
  uint32_t v[5] = {};
  int k = 0;
  for (int i = 0; kForm[i]; ++i) {
    if (kForm[i] != '0') {
      if (s[i] != kForm[i]) return 0;
      k += i > 0;
      continue;
    }
    if (s[i] < '0' || s[i] > '9') return 0;
    if (i == 14) ++k;                     // (the minutes)
    v[k] = v[k] * 10 + (uint32_t)(s[i] - '0');
  }
  if (v[0] < 1980 || v[0] > 2107 || !v[1] || v[1] > 12 || !v[2] || v[2] > 31 || v[3] > 23 || v[4] > 59) return 0;
  return (v[0] - 1980) << 25 | v[1] << 21 | v[2] << 16 | v[3] << 11 | v[4] << 5;
}
}  // namespace

uint32_t made(const char* name, uint32_t time) {
  for (const char* s = name; *s; ++s)
    if (*s == '_')
      if (const uint32_t t = date_at(s)) return t;
  return time >> 25 >= 2020 - 1980 ? time : 0;
}

void Takes::init() {
  n = got = at = job = 0;
  ready = full = failed = again = held = last = false;
  gen = 0;
}
void Takes::put(const char* take, uint32_t t) {
  if (n == kTakes) return (void)(full = true);
  txt::copy(name[n], kName, take), stamp[n] = t;
  int lo = 0, hi = n;                     // the first place whose take is older
  while (lo < hi) {
    const int mid = (lo + hi) / 2;
    if (newer(n, order[mid])) hi = mid;
    else lo = mid + 1;
  }
  memmove(order + lo + 1, order + lo, (size_t)(n - lo) * sizeof order[0]);
  order[lo] = (uint16_t)n++;
}
void Takes::add(const char* take) {
  if (find(take) < 0) put(take, made(take, 0)), ++gen;
}
int Takes::find(const char* take) const {
  for (int k = 0; k < n; ++k)
    if (txt::same(name[order[k]], take)) return k;
  return -1;
}
bool Takes::done(const struct exb_event& e) {
  if (job <= 0 || e.a != (uint32_t)job) return false;
  job = 0, at = 0, got = e.b ? 0 : (int)e.n, last = got < kPage;
  failed = e.b && e.b != EXB_DONE_ABSENT;   // (no folder yet: no takes)
  if (last && !got) ready = !failed, ++gen;
  return true;
}
void Takes::step() {
  if (held || job > 0) return;
  if (again) {
    again = ready = full = false, n = got = at = 0;
    job = exb_file_list(TAKES_FOLDER, 0, page, kPage);
  } else if (at < got) {
    for (int k = 0; k < kBite && at < got; ++k, ++at) {
      const struct exb_file& f = page[at];
      if (f.dir && f.name[0] != '.' && strlen(f.name) < (size_t)kName) put(f.name, made(f.name, f.time));
    }
    if (at < got) return;
    if (last) return (void)(ready = true, ++gen);
    job = exb_file_list(TAKES_FOLDER, page[got - 1].at + 1, page, kPage);
  } else {
    return;
  }
  if (job <= 0) job = 0, got = at = 0, failed = true, ++gen;
}
void Takes::next(char* out, unsigned cap, const char* slug, uint32_t local) const {
  char base[kName] = "";
  if (local) rec::stamp_name(base, sizeof base, slug, local);
  const int k = rec::next_number(name, n, slug, local != 0, base);
  if (local) rec::variant(out, cap, base, k);
  else rec::seq_name(out, cap, slug, k);
}

}  // namespace takes
