// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/user_slots.cpp - what FILL's page asks of the machine in a user slot (upstream core/user/um.cpp's fill_knobs,
// knob_names and presets). Its knobs are read from an instance that a track has of it: a plugin's service has its manifest as
// text views (../../plugins/README.md, "The page"). The names of its presets are Library's (../library/user_presets.h): asked
// for, a piece at a time, as the page opens on such a track and when Library says that the list is another.
#include "user/um.h"

#include <string.h>

#include "exb.h"
#include "machines.h"
#include "page.h"
#include "play.h"
#include "requests.h"
#include "ui/remote.h"

namespace core {
namespace um {
namespace {
constexpr int kSlots = 5, kKnobs = 16, kNames = 36, kLists = 16, kPresets = 127, kPresetName = 14;   // (upstream's rmp_format.h, rmp_presets.h)
constexpr int kInfo = 0x1100, kList = 0x2000, kTypes = 0x1200, kTypeList = 0x3000;
constexpr int kLookList = 3, kTextPreset = 6, kTextPool = 7;       // plugins/describe.py's LOOKS and TEXTS
constexpr uint32_t kAgainMs = 1000;
constexpr int kTries = 5;
struct Names {                               // a slot's presets, as Library said
  uint8_t n, rev;
  char name[kPresets][kPresetName];
} have[kSlots], in;                          // in: those on their way
uint8_t want, known;                         // slots to ask for; slots whose list was asked for or needed, a bit each
int slot = -1, from, tries, lib = -1;        // the one on its way, -1 none, and its next name
bool asked;
uint32_t asked_ms, gen;
struct Shown {                               // the last list of names read: the page asks for the same few at every draw
  int inst, p, dep, n;
  char name[kNames][8];
} shown;

int number(const char* s) {
  int v = 0;
  for (; *s >= '0' && *s <= '9'; ++s) v = v * 10 + *s - '0';
  return v;
}
bool view(int inst, int id, struct exb_view* v) { return memset(v, 0, sizeof *v), exb_view(inst, id, v) == 0 && v->lines; }
// The track that plays slot s and an instance of it: the selected one first
int track_of(int s, int* inst) {
  const int sel = page::selected_track();
  for (int i = -1; i < seq::kRytmTracks; ++i) {
    const int r = i < 0 ? sel : i;
    if (r < 0 || r >= seq::kRytmTracks) continue;
    const int vb = ui::remote_track_machine(r);
    if (vb >= 0 && vb != 0x7F && user_slot_of(machine_of((uint8_t)vb)) == s && voice::part(r, inst) > 0) return r;
  }
  return -1;
}
// P p's names where they follow another knob's value: the view of the list in force, and how many it has. false: its own
bool by_type(int inst, int r, int p, int* dep, int* base, int* count) {
  struct exb_view v;
  if (!view(inst, kTypes, &v) || number(v.text[0]) != p || !number(v.text[1])) return false;
  int counts[kLists], n = 0;
  for (int l = 3; l < v.lines; ++l)
    for (const char* s = v.text[l]; *s && n < kLists; ++s) {
      counts[n++] = number(s);
      while (s[1] && *s != ' ') ++s;
    }
  const int at = voice::held(r, number(v.text[1]) - 1);
  if (!n) return false;
  const int l = eng_zone((float)(at < 0 ? 0 : at >> 7), n);
  return *dep = l, *base = kTypeList + l * 256, *count = counts[l], true;
}
void restart() { slot = -1, asked = false; }
}  // namespace

int fill_knobs(int s, FillKnob* out, int max) {
  int inst, n = 0;
  const int r = s >= 0 && s < kSlots ? track_of(s, &inst) : -1;
  for (int k = 0; r >= 0 && k < kKnobs && n < max; ++k) {
    struct exb_view v;
    struct exb_param p;
    memset(&p, 0, sizeof p);
    if (!view(inst, kInfo + k, &v) || exb_param_info(inst, k, &p)) continue;
    int count = number(v.text[3]), dep, base;
    const int text = number(v.text[2]);
    if (text != kTextPreset && text != kTextPool) {
      if (number(v.text[1]) != kLookList) continue;
      by_type(inst, r, k + 1, &dep, &base, &count);
      if (!count) continue;
    }
    FillKnob& f = out[n++];
    memset(&f, 0, sizeof f);
    f.p = (uint8_t)(k + 1), f.kind = text == kTextPreset ? kFillPreset : text == kTextPool ? kFillPool : kFillList;
    f.count = (uint8_t)(count > kNames ? kNames : count);
    for (int i = 0; i < (int)sizeof f.label - 1 && i < EXB_NAME_MAX && p.name[i]; ++i) f.label[i] = p.name[i];
  }
  return n;
}
int knob_names(int s, int p, char (*names)[8]) {
  int inst, dep = -1, base = kList + (p - 1) * 256, n = 0;
  const int r = s >= 0 && s < kSlots && p >= 1 && p <= kKnobs ? track_of(s, &inst) : -1;
  struct exb_view v;
  if (r < 0) return 0;
  if (!by_type(inst, r, p, &dep, &base, &n)) n = view(inst, kInfo + p - 1, &v) ? number(v.text[3]) : 0;
  if (shown.inst != inst || shown.p != p || shown.dep != dep || shown.n != n) {
    memset(&shown, 0, sizeof shown);
    shown.inst = inst, shown.p = p, shown.dep = dep, shown.n = n;
    for (int i = 0; i < n && i < kNames; ++i) {
      if (i % 8 == 0 && !view(inst, base + i / 8, &v)) v.lines = 0;
      if (i % 8 < v.lines) memcpy(shown.name[i], v.text[i % 8], sizeof shown.name[i] - 1);
    }
  }
  n = n > kNames ? kNames : n;
  return memcpy(names, shown.name, sizeof shown.name[0] * (size_t)n), n;
}
int presets(int s) {
  if (s < 0 || s >= kSlots) return 0;
  if (!(known >> s & 1)) known |= (uint8_t)(1u << s), want |= (uint8_t)(1u << s), tries = 0;
  return have[s].n;
}
const char* preset_name(int s, int i) { return s >= 0 && s < kSlots && i >= 0 && i < have[s].n ? have[s].name[i] : ""; }

void reset() {
  memset(have, 0, sizeof have), memset(&shown, 0, sizeof shown), shown.inst = -1;
  want = known = 0, lib = -1, tries = 0, ++gen, restart();
}
void grants() {                              // an instance may be another plugin's now
  int first, count;
  const int now = exb_part(req::kLibrary, -1, &first, &count) == 0 ? first : -1;
  if (now != lib) lib = now, want |= known, tries = 0, restart();
  shown.inst = -1, ++gen;
}
void opened() { known = 0; }                 // the page: what it needs is asked for again
uint32_t changes() { return gen; }
bool busy() { return asked; }
// 'U' 'F' slot, rev, all, from, n, n names (a length, its bytes); n 0 of some: the list is another
bool message(int who, const uint8_t* d, int n) {
  if (who != lib || n < 7 || d[0] != 'U' || d[1] != 'F') return false;
  const int s = d[2], all = d[4] < kPresets ? d[4] : kPresets;
  if (s >= kSlots) return true;
  if (!d[6] && all) {
    if (known >> s & 1) want |= (uint8_t)(1u << s), tries = 0;
    if (slot == s) restart();
    return true;
  }
  if (!asked || s != slot || d[5] != from) return true;
  asked = false, tries = 0;
  if (from && d[3] != in.rev) return from = 0, true;    // (changed on the way: from its start)
  if (!from) memset(&in, 0, sizeof in), in.rev = d[3], in.n = (uint8_t)all;
  int k = 7;
  for (int i = 0; i < d[6] && from < all && k < n && k + 1 + d[k] <= n; ++i, ++from) {
    memcpy(in.name[from], d + k + 1, d[k] < kPresetName ? d[k] : kPresetName - 1);
    k += 1 + d[k];
  }
  if (from < all) return true;
  if (memcmp(&have[s], &in, sizeof in)) have[s] = in, ++gen;
  want &= (uint8_t)~(1u << s), restart();
  return true;
}
// The next piece, if one is wanted and none is on its way
void tick(uint32_t ms) {
  if (!want || lib < 0 || (asked && ms - asked_ms < kAgainMs)) return;
  asked = false;
  if (tries >= kTries) return;
  if (slot < 0) slot = __builtin_ctz(want), from = 0;
  const uint8_t m[4] = {'U', 'Q', (uint8_t)slot, (uint8_t)from};
  asked = true, asked_ms = ms, ++tries;
  exb_send(lib, EXB_EV_MSG, 0, 0, m, sizeof m, 0);
}
}  // namespace um
}  // namespace core
