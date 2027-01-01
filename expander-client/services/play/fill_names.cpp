// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/fill_names.cpp - what upstream core/seq/filltargets.cpp asks of the machines for FILL's targets and their
// values' names: MD's engines and types, PLAITS' models, the built-in presets of JUNO and 6-OP FM (the banks their
// services play). The project's lists are
// pool_rows.cpp's, a user slot's machine is user_slots.cpp's.
#include "glue/md_tables.h"
#include "juno_patches.h"
#include "machines.h"
#include "md/md.h"
#include "plaits/resources.h"
#include "platform.h"
#include "presets/preset_index.h"
#include "ui/page.h"

namespace core {
namespace md {
int engines() { return MDT_ENGINES; }
int types(int e) { return e >= 0 && e < MDT_ENGINES ? mdt_count[e] : 0; }
const char* engine_name(int e) { return e >= 0 && e < MDT_ENGINES ? mdt_engine_names[e] : ""; }
const char* type_name(int e, int t) { return t >= 0 && t < types(e) ? mdt_type_names[mdt_base[e] + t] : ""; }
}  // namespace md

namespace ui {
const Page* page_for_machine(int machine) {  // (upstream core/ui/pages.cpp's list on the PLAITS page)
  static const char names[] =
      "VA VCF\0PHASEDST\0WAVETERR\0STR MACH\0CHIPTUNE\0VA\0WAVESHAP\0"
      "2-OP FM\0GRANULAR\0HARMONIC\0WAVETABL\0CHORDS\0SPEECH\0SWARM\0PARTICLE\0STRING\0MODAL\0";
  static const Cell cells[] = {{kList, 0, 0, 1, 1, {0, kNone, kNone, kNone}, 0, names}};
  static const Page plaits = {"PLAITS", kPlaits, 1, cells, {}, {}};
  return machine == kPlaits ? &plaits : nullptr;
}
}  // namespace ui

namespace presets {
constexpr int kFmBank = 32, kFmBanks = 3;
int built_in_rows(int kind) { return kind == kIxJuno ? 128 : kFmBank * kFmBanks; }
const char* built_in_name(int kind, int r, char* b, int cap) {
  if (kind == kIxJuno) return sniprintf(b, (size_t)cap, "%s", juno::kPatches[r & 127].name), b;
  static const uint8_t* const banks[kFmBanks] = {plaits::syx_bank_0, plaits::syx_bank_1, plaits::syx_bank_2};
  const uint8_t* v = banks[r / kFmBank % kFmBanks] + 128 * (r % kFmBank) + 118;   // a packed voice's name, its last ten bytes
  char s[11];
  int n = 0;
  for (int i = 0; i < 10; ++i) {
    const char c = v[i] & 0x7F;
    s[n++] = c >= 0x20 && c <= 0x7E ? c : '_';
  }
  while (n && s[n - 1] == ' ') --n;
  s[n] = 0;
  return sniprintf(b, (size_t)cap, "%s", s), b;
}
}  // namespace presets
}  // namespace core
