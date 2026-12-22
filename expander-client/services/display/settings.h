// SPDX-License-Identifier: GPL-3.0-or-later
// services/display/settings.h - Display's own console lines, as upstream's pi/engine/kernel.cpp and ui_style.h,
// ui_contrast.h take them (sidecar-firmware ace19d7); cpumhz= and fan= are the runtime's.
#pragma once
#include "pipe.h"

namespace settings {

struct Word { const char* word; uint8_t value; };
inline bool pick(const char* v, const Word* w, int n, uint8_t* out) {
  for (int i = 0; i < n; ++i)
    if (strcmp(v, w[i].word) == 0) return *out = w[i].value, true;
  return false;
}
inline bool number(const char** p, unsigned max, unsigned* out) {   // digits, and stops at what follows
  unsigned v = 0;
  const char* s = *p;
  for (; *s >= '0' && *s <= '9' && v <= max; ++s) v = v * 10 + (unsigned)(*s - '0');
  if (s == *p || v > max) return false;
  *p = s, *out = v;
  return true;
}

inline void defaults(pipe::Settings* s) {
  memset(s, 0, sizeof *s);
  s->version = pipe::Settings::kVersion, s->bright = 100, s->saver = 60;
}

enum Took { kNotMine, kBad, kDone };
// A line, "<name>=<value>": taken into s, or left as it was.
inline Took line(const char* l, pipe::Settings* s) {
  static const Word kStyles[] = {{"oled", 0}, {"0", 0}, {"sidecar", 1}, {"classic", 1}, {"1", 1},
                                 {"guide", 2}, {"grid", 2}, {"square", 2}, {"2", 2}, {"3", 2}};
  static const Word kLooks[] = {{"studio", 0}, {"stage", 1}};
  static const Word kContrasts[] = {{"off", 0}, {"0", 0}, {"blue", 1}, {"1", 1}, {"green", 2}, {"2", 2}, {"viper", 3}, {"3", 3}};
  const char* v = strchr(l, '=');
  if (!v) return kNotMine;
  const size_t n = (size_t)(v++ - l);
  auto is = [&](const char* name) { return strlen(name) == n && strncmp(l, name, n) == 0; };
  auto took = [](bool ok) { return ok ? kDone : kBad; };
  unsigned a = 0, b = 0;
  if (is("uistyle")) return took(pick(v, kStyles, 10, &s->style));
  if (is("uilook")) return took(pick(v, kLooks, 2, &s->look));
  if (is("uicontrast")) return took(pick(v, kContrasts, 8, &s->contrast));
  if (is("touchtest")) {
    if ((*v != '0' && *v != '1') || v[1]) return kBad;
    s->touch_hidden = *v == '0';
    return kDone;
  }
  if (is("brightness")) {
    if (!number(&v, 100, &a) || *v || a < 5) return kBad;
    s->bright = (uint8_t)a;
    return kDone;
  }
  if (is("screensaver")) {
    if (!number(&v, 1440, &a) || *v) return kBad;
    s->saver = (uint16_t)a;
    return kDone;
  }
  if (is("touchcal")) {
    touch_cal_t c;
    if (touch_cal_parse(v, &c)) s->cal = c, s->calibrated = 1;
    else if (!*v || strcmp(v, "off") == 0) s->calibrated = 0;
    else return kBad;
    return kDone;
  }
  if (is("res")) {                          // the pages' size: 800x480, 1024x600, 1280x720 or auto
    if (strcmp(v, "auto") == 0) return s->w = s->h = 0, kDone;
    if (!number(&v, 1280, &a) || *v++ != 'x' || !number(&v, 720, &b) || *v) return kBad;
    if (!((a == 800 && b == 480) || (a == 1024 && b == 600) || (a == 1280 && b == 720))) return kBad;
    s->w = (uint16_t)a, s->h = (uint16_t)b;
    return kDone;
  }
  return kNotMine;
}

}  // namespace settings
