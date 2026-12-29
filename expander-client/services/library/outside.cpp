// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/outside.cpp - see outside.h.
#include "outside.h"

#include <math.h>

#include "exb.h"
#include "voices.h"

namespace outside {
namespace {
constexpr int kBox = 1, kKey = 0x31;            // the record: of the box, not of a project
constexpr uint8_t kVersion = 1;                 // version, on, ch, att
constexpr float kUnity = 8192.0f;               // the wire's GAIN_UNITY
bool number(const char* s, int most, uint8_t* to) {
  int v = 0;
  if (!*s) return false;
  for (; *s; ++s)
    if (*s < '0' || *s > '9' || (v = 10 * v + *s - '0') > most) return false;
  return *to = (uint8_t)v, true;
}
int on_off(const char* s) { return txt::same(s, "on") || txt::same(s, "1") ? 1 : txt::same(s, "off") || txt::same(s, "0") ? 0 : -1; }
}  // namespace

bool Outside::msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (who != rows::kFromMod || n != 3 || d[0] != 'S' || d[1] != 'R') return false;
  const Port p = d[2] <= kThere ? (Port)d[2] : kUnknown;
  if (p != port) port = p, changed = true;
  return tell = true;
}
void Outside::step() {
  if (!read) {
    uint8_t r[4];
    const int n = exb_rec_get(kBox, kKey, r, sizeof r);
    if (n == -2) return;                        // (not yet: nor may the mod be told)
    read = changed = true;
    if (n > 0 && r[0] > kVersion) locked = true;
    else if (n == (int)sizeof r && r[2] < kA4Channels - 1 && r[3] <= kMostDown) a4 = r[1] == 1, ch = r[2], att = r[3];
  }
  if (dirty) {
    const uint8_t r[4] = {kVersion, a4, ch, att};
    dirty = exb_rec_put(kBox, kKey, r, sizeof r) != 0;
  }
  if (tell) {
    const int g = (int)(kUnity * powf(10.0f, -(float)att / 20.0f) + 0.5f);
    const uint8_t m[6] = {'S', 'R', (uint8_t)(mac | a4 << 1), ch, (uint8_t)(g & 127), (uint8_t)(g >> 7)};
    tell = exb_tell(m, sizeof m) != 0;
  }
}
void Outside::say(const char* what, txt::Out* o) const {
  if (*what == 'm') {
    o->raw("mac: ").raw(port == kThere ? (mac ? "on, the computer's OUT plays into the Rytm" : "off, the computer only records") : "no audio device on USB-C");
    return;
  }
  o->raw("a4: ").raw(a4 ? "on" : "off").raw(", channels ").num(ch).ch('/').num(ch + 1u).raw(" into PRE, ").num(att).raw(" dB down");
}
int Outside::command(const char* line, txt::Out* o) {
  const char* const v = txt::find(line, '=');
  const int n = v ? (int)(v - line) : (int)strlen(line);
  const auto is = [&](const char* name) { return (int)strlen(name) == n && !strncmp(line, name, (size_t)n); };
  if (is("mac")) {
    if (v) {
      const int k = on_off(v + 1);
      if (k < 0) return o->raw("mac=on|off"), -1;
      if (port != kThere) return say("mac", o), -1;
      mac = k, tell = changed = true;
    }
    return say("mac", o), 1;
  }
  const bool sw = is("a4"), pair = is("a4ch");
  if (!sw && !pair && !is("a4att")) return 0;
  if (v) {
    if (locked) return o->raw("a4: a newer Sidecar wrote these settings"), -1;
    if (!read) return o->raw("a4: the settings are not read yet"), -1;
    if (sw) {
      const int k = on_off(v + 1);
      if (k < 0) return o->raw("a4=on|off"), -1;
      a4 = k;
    } else if (pair ? !number(v + 1, kA4Channels - 2, &ch) : !number(v + 1, kMostDown, &att)) {
      return o->raw(pair ? "a4ch=0..6" : "a4att=0..60"), -1;
    }
    dirty = tell = changed = true;
  }
  return say("a4", o), 1;
}
void Outside::json(txt::Out* o) const {
  if (port == kThere) o->raw(",\"gadget\":\"sidecar\"");
  o->raw(",\"mac\":").raw(port != kThere ? "null" : mac ? "true" : "false");
  o->raw(",\"a4\":{\"on\":").raw(a4 ? "true" : "false").raw(",\"ch\":").num(ch).raw(",\"att\":").num(att).ch('}');
}

}  // namespace outside
