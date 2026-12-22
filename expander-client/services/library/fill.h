// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/fill.h - "pool=smp:fill:B:/Samples/Drums": a folder's files into a bank's empty rows, by name, as
// upstream's (pools.cpp fill_step). A file whose content the list has already keeps its row. Not an edit to undo, as upstream: only empty rows are taken.
//
// The folder's files come from the card's index, the next few by name at a time: no list of a folder is kept. Each one's
// content is waited for, so that two names of one content are one row.
#pragma once
#include "index.h"
#include "pools.h"

namespace pools {

struct Fill {
  bool on;

  void init(Pools* p, card::Index* i) { on = false, l = p, idx = i; }
  // False: not now, or not to be filled
  bool start(int list_, int bank_, const char* path) {
    if (on || list_ < 0 || list_ > kTables || bank_ < 0 || bank_ >= kBanks || !l->ready() || l->l[list_].locked) return false;
    txt::copy(folder, sizeof folder, path);
    size_t n = strlen(folder);
    if (n && folder[n - 1] == '/') folder[--n] = 0;
    if (!txt::starts(folder, "/shared")) return false;
    list = list_, bank = bank_, filled = 0, at = 0, n_next = 0, taken = -1, after[0] = 0, gen = l->loads;
    return on = true;
  }
  void step(bool playing) {
    if (!on || !l->ready() || !idx->whole) return;
    if (gen != l->loads) return (void)(on = false);   // another project's list
    if (taken < 0) {   // the next files by name
      for (int k = 0, found = 0; k < 128 && found < 16 && at < idx->files; ++k, ++at) found += look(at);
      if (at < idx->files) return;
      if (!n_next) return end();
      taken = 0;
    }
    for (int k = 0; k < 2 && taken < n_next; ++k) {
      const int i = next[taken];
      const card::File& f = idx->f[i];
      if ((f.flags & (card::kLive | card::kHashed | card::kUnreadable)) == card::kLive) return idx->hash_soon(i);   // waited for
      txt::copy(after, sizeof after, f.path), ++taken;
      if (!(f.flags & card::kLive)) continue;
      int c;
      const int r = l->add_file(list, bank, f.path, &c, playing);
      if (r == kOk) ++filled;
      if (r == kErrFull || r == kErrLocked) return end();
    }
    if (taken == n_next) taken = -1, n_next = 0, at = 0;
  }
  // Work for a step now, but not while a hash is waited for: its end is an event
  bool busy() const {
    if (!on || !l->ready() || !idx->whole) return false;
    return taken < 0 || taken == n_next || (idx->f[next[taken]].flags & (card::kLive | card::kHashed | card::kUnreadable)) != card::kLive ||
           !idx->hash_wanted(next[taken]);
  }

 private:
  static constexpr int kNext = 32;
  bool look(int i) {   // true: it was one
    const card::File& f = idx->f[i];
    const size_t n = strlen(folder);
    if (!(f.flags & card::kLive) || strlen(f.path) <= n || f.path[n] != '/' || txt::find(f.path + n + 1, '/')) return false;
    if (!audio(f.path) || !same_start(f.path, n) || (after[0] && card::cmp_nocase(f.path + n, after + n) <= 0)) return false;
    int at_ = 0;
    for (int end = n_next; at_ < end;) {
      const int mid = (at_ + end) / 2;
      if (card::cmp_nocase(f.path + n, idx->f[next[mid]].path + n) < 0) end = mid;
      else at_ = mid + 1;
    }
    if (at_ == kNext) return true;
    if (n_next < kNext) ++n_next;
    for (int k = n_next - 1; k > at_; --k) next[k] = next[k - 1];
    next[at_] = (uint16_t)i;
    return true;
  }
  static bool audio(const char* p) { return txt::ends_nocase(p, ".wav") || txt::ends_nocase(p, ".aif") || txt::ends_nocase(p, ".aiff"); }
  bool same_start(const char* p, size_t n) const {
    for (size_t k = 0; k < n; ++k)
      if (txt::lower((uint8_t)p[k]) != txt::lower((uint8_t)folder[k])) return false;
    return true;
  }
  void end() {
    char t[96 + kPath];
    txt::Out o(t, sizeof t);
    o.raw("pools: ").raw(list ? "WAVETABLES" : "SAMPLES").raw(" bank ").ch((char)('A' + bank)).raw(": ").num((uint32_t)filled);
    exb_log(o.raw(" rows filled from ").raw(for_page()).b);
    on = false;
  }
  const char* for_page() const { return folder[7] ? folder + 7 : "/"; }

  Pools* l;
  card::Index* idx;
  int list, bank, filled, at, n_next, taken;   // taken: of `next`, -1 while they are looked for
  uint32_t gen;
  uint16_t next[kNext];
  char folder[kPath], after[kPath];
};

}  // namespace pools
