// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/fxin.cpp - see fxin.h.
#include "fxin.h"

#include "exb.h"
#include "voices.h"

namespace fxin {
namespace {
constexpr int kBox = 1, kKey = 0x32;            // the record: of the box, not of a project
constexpr uint8_t kVersion = 1;                 // version, on
constexpr uint8_t kAsk = 0x26, kIs = 0x27, kWhich = 2;
}  // namespace

void FxIn::heard(int on) {
  if (on != rytm) rytm = (int8_t)on, changed = true;
}
bool FxIn::msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (who != rows::kFromMod) return false;
  if (n >= 5 && d[0] == 'R' && d[1] == 'V') {   // (after a start of either side it is off: the choice is said again)
    heard(d[4] != 0);
    if (!read || rytm != (int)want) tell = true;
    return false;
  }
  if (n != 2 || d[0] != kIs) return false;
  return heard(d[1] != 0), true;
}
void FxIn::step() {
  if (!read) {
    uint8_t r[2];
    const int n = exb_rec_get(kBox, kKey, r, sizeof r);
    if (n == -2) return;                        // (not yet: nor may the mod be told)
    read = changed = true;
    if (n > 0 && r[0] > kVersion) locked = true;
    else if (n == (int)sizeof r) want = r[1] == 1;
  }
  if (dirty) {
    const uint8_t r[2] = {kVersion, want};
    dirty = exb_rec_put(kBox, kKey, r, sizeof r) != 0;
  }
  if (tell || ask) {
    const uint8_t m[2] = {kAsk, tell ? (uint8_t)want : kWhich};
    if (exb_tell(m, sizeof m) == 0) tell = ask = false;   // (each is answered with what is on)
  }
}
int FxIn::command(const char* line, txt::Out* o) {
  if (strncmp(line, "fxin", 4) || (line[4] && line[4] != '=')) return 0;
  if (line[4]) {
    const char* const v = line + 5;
    if (txt::same(v, "?")) {
      ask = true;
    } else if (!txt::same(v, "0") && !txt::same(v, "1")) {
      return o->raw("fxin=1|0|? (IN L/R: FX return | inputs | ask)"), -1;
    } else if (locked || !read) {
      return o->raw(locked ? "fxin: a newer Sidecar wrote this setting" : "fxin: the setting is not read yet"), -1;
    } else {
      want = *v == '1';
      dirty = tell = changed = true;
    }
  }
  return o->raw("fxin: IN L/R source ").raw(want ? "FX return" : "inputs").raw(", the Rytm ").raw(state()), 1;
}
void FxIn::json(txt::Out* o) const {
  o->raw(",\"fxin\":{\"want\":").raw(want ? "1" : "0").raw(",\"state\":\"").raw(state()).raw("\",\"rytm\":");
  o->raw(rytm < 0 ? "-1" : rytm ? "1" : "0").ch('}');
}

}  // namespace fxin
