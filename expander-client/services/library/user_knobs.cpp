// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/user_knobs.cpp - see user_knobs.h. To the mod (a text is its length and its bytes; a knob 0..15 is P1..P16):
//
//   'U' 'K' slot, 0                                  not now
//   'U' 'K' slot, 1, flags, type, dep, title         flags 1: P9..P16 are knobs (the manifest's page2 is "params"). type: the knob whose
//                                                    value names others, dep: the one that picks its list, 1..16, 0 none
//   'U' 'K' slot, 2, first, 4, four knobs            look (0 dial, 1 centred, 2 fader, 3 list), text (plugins/describe.py's TEXTS), names,
//                                                    lowest, highest, default, label, name; both empty: no such knob
//   'U' 'N' slot, knob, all, place, first, n, names  a list's names, n from first on, at place + first of the mod's 128. knob 255: no more
//   'U' 'L' slot, t0, t1, d0, d1, n, n times knob's number 1..16, label, name
//                                                    what the knobs are called while the type knob is t0..t1 and the other d0..d1
//   'U' 'Z' slot, 1, P1..P4's labels, n, n zones     an effect's, for the SEND FX pages: a zone is its knob 0..3, its lowest value,
//                                                    1 shows a number | 2 a detent is a zone, its name
#include "user_knobs.h"

#include "row_slots.h"

namespace user {
namespace {
using View = struct exb_view;
constexpr uint64_t kAgainUs = 20000;
constexpr uint32_t kCtl = 0x1100, kList = 0x2000, kTypes = 0x1200, kTypeSet = 0x1300, kTypeList = 0x3000;

int number(const char* s) {
  int v = 0;
  for (; *s >= '0' && *s <= '9'; ++s) v = v * 10 + *s - '0';
  return v;
}
bool view(int inst, uint32_t id, View* v) { return memset(v, 0, sizeof *v), exb_view(inst, (int)id, v) == 0 && v->lines; }
int text(uint8_t* to, const char* s, int most) {
  int n = 0;
  for (; n < most && s[n]; ++n) to[1 + n] = (uint8_t)s[n];
  return to[0] = (uint8_t)n, 1 + n;
}
int zone(int v, int n) { return v * n >> 7; }
int zone_lo(int k, int n) { return (k * 128 + n - 1) / n; }
}  // namespace

bool Knobs::types(int inst, Types* t) {
  View v;
  memset(t, 0, sizeof *t);
  if (!view(inst, kTypes, &v)) return false;
  t->knob = number(v.text[0]), t->dep = number(v.text[1]);
  for (const char* s = v.text[2]; *s && t->n_params < 8; ++s) {
    t->param[t->n_params++] = (uint8_t)number(s);
    while (s[1] && *s != ' ') ++s;
  }
  for (int l = 3; l < v.lines; ++l)
    for (const char* s = v.text[l]; *s && t->n_lists < kLists; ++s) {
      t->count[t->n_lists++] = (uint8_t)number(s);
      while (s[1] && *s != ' ') ++s;
    }
  return t->knob >= 1 && t->knob <= kKnobs && t->dep <= kKnobs && t->n_lists && t->count[0];
}

bool Knobs::msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (n < 5 || d[0] != 'U' || who != rows::kFromMod || (d[1] != 'D' && d[1] != 'N' && d[1] != 'L')) return false;
  if (d[2] >= kAll || (d[1] == 'L' && n < 7)) return true;
  Job j = {(char)d[1], d[2], 0, 0, (uint16_t)rows::get14(d + 3), 0, 0};
  if (d[1] == 'L') j.t = d[5] & 127, j.d = d[6] & 127;
  for (int i = 0; i < n_jobs; ++i)                 // the newer question is the one that counts
    if (jobs[i].what == j.what && jobs[i].slot == j.slot) return jobs[i] = j, true;
  if (n_jobs < kAskers) jobs[n_jobs++] = j;        // (else it asks again)
  return true;
}
bool Knobs::right(const Job& j) const {
  View v;
  return slots->offer[j.slot].state == Slots::kPlays && view(j.inst, 0x1000, &v) && v.lines >= 3 && !strncmp(v.text[2], slots->id(j.slot), 32);
}
void Knobs::step(uint64_t now) {
  if (now < again) return;
  while (n_jobs) {
    if (!send(&jobs[0])) return (void)(again = now + kAgainUs);
    if (jobs[0].at < 0) memmove(jobs, jobs + 1, sizeof jobs[0] * (size_t)--n_jobs);
  }
}
bool Knobs::send(Job* j) {
  if (!right(*j)) {
    const uint8_t m[4] = {'U', 'K', j->slot, 0};
    if (exb_tell(m, sizeof m)) return false;
    return j->at = -1, true;
  }
  if (j->slot >= kU) return effect(j);
  return j->what == 'N' ? names(j) : j->what == 'L' ? labels(j) : j->at ? knobs(j) : head(j);
}
bool Knobs::head(Job* j) {
  View v;
  Types t;
  uint8_t m[32] = {'U', 'K', j->slot, 1};
  const bool named = types(j->inst, &t);
  if (!view(j->inst, 0x1000, &v)) return j->at = -1, true;
  m[4] = !strcmp(v.text[5], "params"), m[5] = (uint8_t)(named ? t.knob : 0), m[6] = (uint8_t)(named ? t.dep : 0);
  if (exb_tell(m, 7 + text(m + 7, v.text[6][0] ? v.text[6] : v.text[0], 12))) return false;
  return j->at = 1, true;
}
bool Knobs::knobs(Job* j) {
  uint8_t m[6 + 4 * (6 + 5 + 13)] = {'U', 'K', j->slot, 2, (uint8_t)(4 * (j->at - 1)), 4};
  int n = 6;
  for (int k = m[4]; k < m[4] + 4; ++k) {
    View v;
    struct exb_param p;
    memset(&p, 0, sizeof p);
    const bool have = view(j->inst, kCtl + (uint32_t)k, &v) && exb_param_info(j->inst, k, &p) == 0;
    const int count = have ? number(v.text[3]) : 0;
    const bool knob = have && (v.text[0][0] || p.mod != EXB_MOD_OFF || number(v.text[2]));   // (a P without one: describe.py)
    m[n++] = (uint8_t)(knob ? number(v.text[1]) : 0), m[n++] = (uint8_t)(knob ? number(v.text[2]) : 0), m[n++] = (uint8_t)(count > kNames ? 0 : count);
    m[n++] = (uint8_t)(knob ? p.lo >> 7 : 0), m[n++] = (uint8_t)(knob ? p.hi >> 7 : 127), m[n++] = (uint8_t)(knob ? p.def >> 7 : 64);
    char name[sizeof p.name + 1];
    txt::copy(name, sizeof name, p.name, sizeof p.name);
    n += text(m + n, knob ? v.text[0] : "", 4), n += text(m + n, knob ? name : "", 12);
  }
  if (exb_tell(m, n)) return false;
  return j->at = j->at < 4 ? j->at + 1 : -1, true;
}
bool Knobs::list(Job* j, int knob, int base, int count, int place) {
  View v;
  const int first = 8 * j->sub, n = count - first < 8 ? count - first : 8;
  uint8_t m[8 + 8 * (1 + kNameChars)] = {'U', 'N', j->slot, (uint8_t)knob, (uint8_t)count, (uint8_t)place, (uint8_t)first, (uint8_t)n};
  int at = 8;
  if (!view(j->inst, (uint32_t)(base + j->sub), &v)) v.lines = 0;
  for (int i = 0; i < n; ++i) at += text(m + at, i < v.lines ? v.text[i] : "", kNameChars);
  if (exb_tell(m, at)) return false;
  j->sub = first + n < count ? j->sub + 1 : 0;
  return true;
}
// The knobs' lists one after another in the mod's 128 names, and after them the one TYPE has now. A list with no room there has none
bool Knobs::names(Job* j) {
  Types t;
  const int type = types(j->inst, &t) && t.dep ? t.knob - 1 : -1;
  int place = 0;
  for (int k = 0; k < kKnobs; ++k) {
    View v;
    const int count = k != type && view(j->inst, kCtl + (uint32_t)k, &v) ? number(v.text[3]) : 0;
    if (!count || place + count > kNames) continue;
    if (k < j->at) { place += count; continue; }
    j->at = k;
    if (!list(j, k, (int)kList + k * 256, count, place)) return false;
    if (!j->sub) ++j->at;
    return true;
  }
  const uint8_t m[8] = {'U', 'N', j->slot, 255, 0, 0, 0, 0};
  if (exb_tell(m, sizeof m)) return false;
  return j->at = -1, true;
}
bool Knobs::labels(Job* j) {
  Types t;
  if (!types(j->inst, &t)) return j->at = -1, true;
  const int l = t.dep ? zone(j->d, t.n_lists) : 0, n = t.count[l], k = n ? zone(j->t, n) : 0;
  if (!n) return j->at = -1, true;
  if (!j->at) {
    int set = k;
    View v;
    for (int i = 0; i < l; ++i) set += t.count[i];
    uint8_t m[8 + 8 * (1 + 5 + 13)] = {'U', 'L', j->slot, (uint8_t)zone_lo(k, n), (uint8_t)(zone_lo(k + 1, n) - 1),
                                       (uint8_t)(t.dep ? zone_lo(l, t.n_lists) : 0), (uint8_t)(t.dep ? zone_lo(l + 1, t.n_lists) - 1 : 127), (uint8_t)t.n_params};
    int at = 8;
    if (!view(j->inst, kTypeSet + (uint32_t)set, &v)) return j->at = -1, true;
    for (int i = 0; i < t.n_params; ++i) {       // the short name in 5 columns, then the long
      const char* s = i < v.lines ? v.text[i] : "";
      char label[5] = "";
      int c = 0;
      for (; c < 4 && s[c] && s[c] != ' '; ++c) label[c] = s[c];
      label[c] = 0;
      m[at++] = t.param[i], at += text(m + at, label, 4), at += text(m + at, strlen(s) > 5 ? s + 5 : "", 12);
    }
    if (exb_tell(m, at)) return false;
    return j->at = t.dep ? 1 : -1, true;
  }
  int place = 0;
  for (int i = 0; i < kKnobs; ++i) {
    View v;
    const int count = i != t.knob - 1 && view(j->inst, kCtl + (uint32_t)i, &v) ? number(v.text[3]) : 0;
    if (place + count <= kNames) place += count;
  }
  if (place + n <= kNames) {
    if (!list(j, t.knob - 1, (int)kTypeList + l * 256, n, place)) return false;
    if (j->sub) return true;
  }
  return j->at = -1, true;
}

// As 0.5.3's fx_labels_build and fx_zones (core/user/um.cpp): a list knob's equal zones, neighbours of one name joined, a name's '#' the
// number. Lists that don't fit the 12 zones read as numbers
bool Knobs::effect(Job* j) {
  enum { kZones = 12, kChars = 5 };
  struct Zone { uint8_t knob, lo, show, step; char name[kChars + 1]; } z[kZones];
  int nz = 0, at = 4;
  uint8_t m[5 + 4 * 5 + kZones * (3 + 1 + kChars)] = {'U', 'Z', j->slot, 1};
  for (int k = 0; k < 4; ++k) {
    View v;
    const bool have = view(j->inst, kCtl + (uint32_t)k, &v);
    at += text(m + at, have ? v.text[0] : "", 4);
    const int n = have && number(v.text[1]) == 3 ? number(v.text[3]) : 0, first = nz;
    bool fits = n >= 2, number_shown = false;
    for (int i = 0; fits && i < n; ++i) {
      View names;
      char name[16];
      if (!view(j->inst, kList + (uint32_t)(k * 256 + i / 8), &names)) names.lines = 0;
      txt::copy(name, sizeof name, i % 8 < names.lines ? names.text[i % 8] : "");
      size_t len = strlen(name);
      const bool show = len && name[len - 1] == '#';
      if (show) name[--len] = 0;
      name[kChars] = 0;
      if (nz > first && z[nz - 1].show == show && !strcmp(z[nz - 1].name, name)) continue;
      if (nz == kZones) { fits = false; break; }
      z[nz].knob = (uint8_t)k, z[nz].lo = (uint8_t)zone_lo(i, n), z[nz].show = show, z[nz].step = 0;
      memcpy(z[nz++].name, name, sizeof z[0].name);
      number_shown |= show;
    }
    if (!fits || nz - first < 2) nz = first;
    for (int i = first; i < nz; ++i) z[i].step = !number_shown;
  }
  m[at++] = (uint8_t)nz;
  for (int i = 0; i < nz; ++i) {
    m[at++] = z[i].knob, m[at++] = z[i].lo, m[at++] = (uint8_t)(z[i].show | z[i].step << 1);
    at += text(m + at, z[i].name, kChars);
  }
  if (exb_tell(m, at)) return false;
  return j->at = -1, true;
}

}  // namespace user
