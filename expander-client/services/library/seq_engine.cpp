// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/seq_engine.cpp - see seq_engine.h.
#define CORE_POLY 1                     // as Play is built (../Makefile): without it upstream's pattern.cpp is empty
#include "seq_engine.h"

#include "../play/store.cpp"
#include "../../upstream/core/seq/pattern.cpp"

namespace seq_engine {
using namespace core;
namespace {
seq::Pattern p;                         // (62 KB: this blob's, not on a step's stack)
store::Meta meta;
store::Pos at;
bool moved(const store::Pos& was) { return was.track != at.track || was.page != at.page; }
}  // namespace

void begin(int index, int item) { store::begin(p, meta, at, index, item); }
int load() {
  const store::Pos was = at;
  if (store::load(p, meta, at)) return at = {-1, 0}, 0;
  return moved(was) ? 1 : -1;
}
bool kept() {
  if (meta.locked || meta.head) return true;
  for (const auto& t : meta.page)
    for (const uint32_t s : t)
      if (s) return true;
  return false;
}
bool locked() { return meta.locked; }
int pack(uint8_t* out, int cap) {
  bool any = p.seed || p.seed_fixed || p.key || p.scale || p.qnt;
  for (const seq::Track& t : p.t) any |= t.rytm >= 0;
  return any ? seq::pack(p, out, cap) : 0;
}
bool unpack(const uint8_t* d, int n) { return seq::unpack(p, p.index, d, n) && !p.nkeep && !seq::unpack_unkept(); }
int save() {
  const store::Pos was = at;
  if (store::save(p, meta, at)) return 0;
  return moved(was) ? 1 : -1;
}
}  // namespace seq_engine
