// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/web_json.h - a topic's JSON for the web page (web.h) into a buffer, in place of the Writer of
// sidecar-firmware's pi/engine/ws_session.h. Nothing of the C library but memcpy.
#pragma once
#include <stdint.h>
#include <string.h>

namespace web {

struct Json {
  char* b;
  int cap, n = 0;
  bool cut = false;                      // it did not fit
  Json(char* buf, int size) : b(buf), cap(size) {}
  Json& s(const char* t) {
    int k = 0;
    while (t[k]) ++k;
    if (n + k > cap) return cut = true, *this;
    memcpy(b + n, t, (size_t)k), n += k;
    return *this;
  }
  Json& i(int v) {
    char d[12];
    int k = sizeof d;
    uint32_t u = v < 0 ? 0u - (uint32_t)v : (uint32_t)v;
    d[--k] = 0;
    do d[--k] = (char)('0' + u % 10), u /= 10;
    while (u);
    if (v < 0) d[--k] = '-';
    return s(d + k);
  }
  Json& flag(bool on) { return s(on ? "true" : "false"); }
  template <int N>
  Json& str(const char (&t)[N]) { return str(t, N); }   // a field that may have no 0 at its end
  Json& str(const char* t, int most) {
    s("\"");
    for (int k = 0; k < most && t[k]; ++k) {
      const char c[3] = {t[k] == '"' || t[k] == '\\' ? '\\' : (uint8_t)t[k] < 0x20 || (uint8_t)t[k] > 0x7E ? ' ' : t[k], t[k], 0};
      const char one[2] = {c[0], 0};
      s(c[0] == '\\' ? c : one);
    }
    return s("\"");
  }
  template <class T>
  Json& list(const T* a, int count) {
    s("[");
    for (int k = 0; k < count; ++k) s(k ? "," : "").i((int)a[k]);
    return s("]");
  }
};

}  // namespace web
