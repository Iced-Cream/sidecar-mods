// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/scene_line.h - MORPH on the touchscreen: what its page shows (sidecar-firmware ace19d7
// pi/engine/morph_pi.cpp's FillView) and what its keys say, the console's scene=... (core/mod/scene.cpp's command and
// state_line). Included at the end of modulation_svc.cpp, after page_state.h.
#pragma once

namespace core {
namespace ui {                                  // (../../upstream/core/ui/page_morph.cpp, in morph_page.cpp)
void morph_value_text(uint16_t tid, uint16_t v, char* b, int cap);
bool morph_stale(uint16_t tid);
}  // namespace ui
}  // namespace core

namespace {
struct SceneLine {
  const char* f[6];                             // the fields between ':'
  int len[6], n;

  SceneLine(const char* l, int size) : f{}, len{}, n(0) {
    for (int i = 0, from = 0; i <= size; ++i)
      if (i == size || l[i] == ':') {
        if (n == 6) { n = 0; return; }
        f[n] = l + from, len[n++] = i - from, from = i + 1;
      }
  }
  bool is(int i, const char* w) const {         // in any case, as upstream's
    if (i >= n || len[i] != (int)strlen(w)) return false;
    for (int k = 0; k < len[i]; ++k)
      if (upper(f[i][k]) != upper(w[k])) return false;
    return true;
  }
  bool dec(int i, int lo, int hi, int* v) const {
    return i < n && len[i] && f[i][0] >= '0' && f[i][0] <= '9' && number(f[i], len[i], lo, hi, v);
  }
  bool value(int i, int* out) const {           // "50", "50.5", "127.99": x 128, rounded
    if (i >= n || !len[i] || f[i][0] < '0' || f[i][0] > '9') return false;
    const char *p = f[i], *e = p + len[i];
    int w = 0, part = 0, of = 1;
    while (p < e && *p >= '0' && *p <= '9' && w < 1000) w = w * 10 + (*p++ - '0');
    if (p < e && *p == '.')
      for (++p; p < e && *p >= '0' && *p <= '9'; ++p)
        if (of < 10000) part = part * 10 + (*p - '0'), of *= 10;
    if (p != e) return false;
    const int64_t v = ((int64_t)(w * 128) * of + part * 128 + of / 2) / of;
    return v <= kFaderMax && (*out = (int)v, true);
  }
  bool target(int i, Tid* t) const {            // two fields: "V1:P3"
    return i + 1 < n && len[i] && len[i + 1] && parse(f[i], len[i] + 1 + len[i + 1], t);
  }
};
const char* const kQpNames[] = {"muted", "off", "always"};
static_assert(kQpMutedOnly == 0 && kQpOff == 1 && kQpAlways == 2, "their order");
}  // namespace

void Mod::scene_line(int from, const char* l, int size, uint32_t now, Text& o, char* m) {
  const SceneLine x(size > 6 ? l + 6 : l, size > 6 ? size - 6 : 0);
  int a = 0, b = 0;
  Tid t = 0;
  bool ok = false;
  if (size == 5) {
    ok = true;                                  // the state alone
  } else if (x.is(0, "ab")) {
    if ((ok = x.n == 3 && x.dec(1, 0, kScenes, &a) && x.dec(2, 0, kScenes, &b))) core::scene::set_ab(a - 1, b - 1);
  } else if (x.is(0, "fader")) {
    if ((ok = x.n == 2 && x.dec(1, 0, kFaderMax, &a))) moved(sc.move(a, kConsole, kSmoothMs, now));
  } else if (x.is(0, "sel")) {
    if ((ok = x.n == 2 && x.dec(1, 1, kScenes, &a))) core::scene::set_sel(a - 1);
  } else if (x.is(0, "clear")) {
    if ((ok = x.n == 2 && x.dec(1, 1, kScenes, &a))) core::scene::clear(a - 1);
  } else if (x.is(0, "copy")) {
    if ((ok = x.n == 3 && x.dec(1, 1, kScenes, &a) && x.dec(2, 1, kScenes, &b)))
      if (sc.copy(a - 1, b - 1)) scene_dirty = true;
  } else if (x.is(0, "qperf")) {
    for (int k = 0; k < 3; ++k)
      if (x.n == 2 && x.is(1, kQpNames[k])) return qp_mode((uint8_t)k), o.s("scene: qperf ").s(kQpNames[k]), say(from, o);
  } else if (x.is(0, "lock")) {
    if ((ok = x.n == 5 && x.dec(1, 1, kScenes, &a) && x.target(2, &t) && x.value(4, &b))) {
      if (!Scenes::target_ok(t)) {
        no(o).s("scene: NOT A SCENE TARGET (");
        for (int i = 0; i < size && i < 60; ++i) o.c(l[i]);
        return o.c(')'), say(from, o);
      }
      if (!core::scene::lock(a - 1, t, (uint16_t)b)) return no(o).s("scene: SCENE FULL (").d(kLocks).s(" locks)"), say(from, o);
    }
  } else if (x.is(0, "unlock")) {
    ok = x.n == 4 && x.dec(1, 1, kScenes, &a) && x.target(2, &t) && core::scene::unlock(a - 1, t);
  }
  if (!ok) {
    cannot(o, "scene", l, size, "scene=ab:A:B | fader:V | sel:N | lock:N:NAME:V | unlock:N:NAME | clear:N | copy:N:M | qperf:muted|off|always");
    return say(from, o);
  }
  o.s("scene: A ").d(sc.a + 1).s(" B ").d(sc.b + 1).s(" fader ").d(sc.fader).s(" (").d(sc.played).s(" played) sel ").d(sc.sel + 1);
  o.s(" edit ").s(edit_side == 0 ? "A" : edit_side == 1 ? "B" : "off");
  bool first = true;
  for (int i = 0; i < kScenes; ++i) {           // as many to a message as fit whole
    if (!sc.s[i].n) continue;
    char one[24];
    Text y(one, sizeof one);
    y.c('S').d(i + 1).c(' ').d(sc.s[i].n).s(sc.s[i].n == 1 ? " lock" : " locks");
    if (o.n + 2 + y.n > kLineMax) say(from, o), o = Text(m + 2, kLineMax + 1), o.s("scene");
    o.s(first ? ": " : ", ").s(one), first = false;
  }
  if (scene_locked) o.s(" - SCENES LOCKED (NEWER FILE)");
  say(from, o);
}

void Mod::compose_morph() {
  sidecar_morph_view_t& v = morph_view;
  memset(&v, 0, sizeof v);
  v.valid = 1, v.fader = (unsigned short)sc.fader;
  v.a = (signed char)sc.a, v.b = (signed char)sc.b, v.sel = (signed char)sc.sel;
  v.edit = (unsigned char)(edit_side + 1), v.locked = scene_locked;
  static_assert(SMO_SCENES == kScenes, "the page's scenes");
  for (int k = 0; k < kScenes; ++k) v.nlocks[k] = sc.s[k].n;
  const Scene& s = sc.s[sc.sel];
  int top = wants.morph_top;
  top = top < 0 ? 0 : top >= s.n ? (s.n ? s.n - 1 : 0) : top;
  v.top = (unsigned char)top;
  for (int i = top; i < s.n && v.nrows < SMO_ROWS; ++i) {
    sidecar_morph_row_t& r = v.row[v.nrows++];
    const Tid t = s.l[i].t;
    core::mod::name(t, r.name, sizeof r.name), core::mod::label(t, r.label, sizeof r.label);
    core::ui::morph_value_text(t, s.l[i].v, r.value, sizeof r.value);
    r.stale = core::ui::morph_stale(t);
    const Span g = modsvc::range(t);
    const bool off = knob_offset(kind_of(t));
    r.lo = (short)(off || g.lo < 0 ? 0 : (int)g.lo), r.hi = (short)(off || g.hi > 127 ? 127 : (int)g.hi);
    if (r.hi <= r.lo) r.hi = (short)(r.lo + 1);
    int u = (s.l[i].v + 64) / 128;
    u = u < r.lo ? r.lo : u > r.hi ? r.hi : u;
    r.v = (unsigned char)((u - r.lo) * 127 / (r.hi - r.lo));
  }
  v.gen = hash(&v, offsetof(sidecar_morph_view_t, gen));
}
