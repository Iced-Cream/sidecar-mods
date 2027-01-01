// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/kit_texts.cpp - see kit_texts.h.
#include "kit_texts.h"

#include "../modulation/kit_records.h"
#include "../modulation/chains.h"
#include "../modulation/learn.h"
#include "../play/settings_rec.h"
#include "ins_text.h"
#include "text.h"

namespace kit_texts {
namespace {
using namespace modsvc;
namespace sr = settings_rec;
static_assert(kSceneBytes <= kRecord && kLfoBytes <= kRecord && sr::kBytes <= kRecord && chains::kFxMost <= kRecord);

constexpr int kLine = 96;
Scenes scenes;                                        // of one call (3 KB: not on the stack)
LfoSet lfos[kLfos];

bool digit(char c) { return c >= '0' && c <= '9'; }
void put(txt::Out* o, int v) {
  if (v < 0) o->ch('-');
  o->num((uint32_t)(v < 0 ? -v : v));
}
void put(txt::Out* o, Tid t, bool whole) {            // "V3:P5", or "V3" alone
  char b[24];
  modsvc::Text x(b, sizeof b);
  if (whole) modsvc::name(t, x);
  else modsvc::prefix_name(t, x);
  o->raw(b);
}

// ---- reading: a line as upstream's fmt::next_line gives it (without its \r, and cut at 95), and the words of it
struct Lines {
  const char* t;
  uint32_t n, at;
  char b[kLine];
  bool next() {                                       // the next that says something
    while (at < n) {
      int k = 0;
      for (char c; at < n && (c = t[at++]) != '\n';)
        if (c != '\r' && k < kLine - 1) b[k++] = c;
      b[k] = 0;
      if (k && b[0] != '#') return true;
    }
    return false;
  }
};
// "#sidecar scene 2" as the first line: its version, 0 for a text that does not begin so
int version_of(const char* t, uint32_t n, const char* name) {
  Lines l = {t, n, 0, {}};
  const uint32_t tag = 9, k = tag + (uint32_t)strlen(name) + 1;
  while (l.at < n && t[l.at] != '\n') ++l.at;
  if (l.at < k + 1 || memcmp(t, "#sidecar ", tag) || memcmp(t + tag, name, k - tag - 1) || t[k - 1] != ' ') return 0;
  uint32_t end = l.at, i = k, v = 0, least = 0;
  if (t[end - 1] == '\r') --end;
  auto num = [&](uint32_t* x) {
    const uint32_t from = i;
    for (; i < end && digit(t[i]); ++i) *x = *x * 10 + (uint32_t)(t[i] - '0');
    return i > from && i - from <= 5 && *x <= 65535;
  };
  if (!num(&v)) return 0;
  if (i < end && (end - i < 6 || memcmp(t + i, " min=", 5) || (i += 5, !num(&least)) || i != end)) return 0;
  return (int)v;
}
const char* skip(const char* p) {
  while (*p == ' ' || *p == '\t') ++p;
  return p;
}
bool over(const char* p) { return p = skip(p), !*p || *p == '#'; }
bool word(const char** p, char* w, int cap) {         // false: longer than w
  const char* s = skip(*p);
  int i = 0;
  bool fits = true;
  for (; *s && *s != ' ' && *s != '\t'; ++s)
    if (i < cap - 1) w[i++] = *s;
    else fits = false;
  w[i] = 0, *p = s;
  return fits;
}
// A whole number, a sign before it: false when there is none
bool number(const char** p, int* v, bool sign = true) {
  const char* s = skip(*p);
  const bool neg = *s == '-';
  if (sign && (*s == '-' || *s == '+')) ++s;
  if (!digit(*s)) return false;
  int x = 0;
  for (; digit(*s); ++s) x = x < 100000 ? x * 10 + (*s - '0') : x;
  return *v = neg ? -x : x, *p = s, true;
}

// ---- the LFOs: NAME TARGET PARAM WAVE RATE SYNC RETRIG DEPTH BASE DESIGN
int lfo_text(const uint8_t* rec, int n, txt::Out* o) {
  if (!take_lfos(rec, n, lfos)) return 0;
  o->raw("# Sidecar LFOs: NAME TARGET PARAM WAVE RATE SYNC RETRIG DEPTH BASE DESIGN\n");
  for (int i = 0; i < kLfos; ++i) {
    const LfoSet& s = lfos[i];
    if (i / 2 == 12) o->raw("FX");
    else o->ch('T').num((uint32_t)i / 2 + 1);
    o->ch(i & 1 ? 'B' : 'A').ch(' ');
    if (s.t) put(o, s.t, false);
    else o->raw("OFF");
    const int f[7] = {param_of(s.t), s.wave, s.rate, s.sync, s.retrig, s.depth, 64};   // (the last is not used since 0.2.0)
    for (int v : f) put(&o->ch(' '), v);
    o->ch(' ');
    for (int k = 0; k < kSteps; ++k)
      o->ch("0123456789abcdef"[(s.step[k] + 64) >> 4]).ch("0123456789abcdef"[(s.step[k] + 64) & 15]).ch((char)('0' + s.shape[k]));
    o->ch('\n');
  }
  return o->n;
}
int lfo_of(const char* p) {                           // "T3A", "FXB"; "3", of a file with eight LFOs: track 3's A
  int v;
  const char* s = p;
  if (digit(*s)) return number(&s, &v) && v >= 1 && v <= 13 ? 2 * (v - 1) : -1;
  if (txt::lower(*s) == 't' && digit(s[1])) ++s, v = number(&s, &v) ? v : 0;
  else if (txt::starts_nocase(s, "fx")) s += 2, v = 13;
  else return -1;
  const int slot = txt::lower(*s) - 'a';
  return v < 1 || v > 13 || (v == 13 && txt::lower(*p) == 't') || slot < 0 || slot > 1 || (s[1] && s[1] != ' ') ? -1 : 2 * (v - 1) + slot;
}
// "V3", "MFX", as an LFO's line names them: 1 a target, 0 one of the Rytm's own, which no LFO may have, -1 none
int target_of(const char* s, Tid* t) {
  int letters = 0, idx = 0;
  while (txt::lower(s[letters]) >= 'a' && txt::lower(s[letters]) <= 'z') ++letters;
  const char* p = s + letters;
  const bool any = digit(*p);
  if (any) number(&p, &idx);
  if (*p) return -1;
  if (!any && same(s, letters, "RFX")) return 0;
  if (any && same(s, letters, "RT")) return idx >= 1 && idx <= 12 ? 0 : -1;
  for (int k = kV; k <= kOut; ++k) {
    const Row& r = row((Kind)k);
    int index = -1;
    if (k == kIns) {
      for (int c = 0; c < 3; ++c)
        if (any && letters == 1 && upper(*s) == chain(c).prefix && idx >= 1 && idx <= chain(c).n) index = chain(c).first + idx - 1;
    } else if (same(s, letters, r.prefix)) {
      index = r.indices == 1 ? (any ? -1 : 0) : any && idx >= 1 && idx <= r.indices ? idx - 1 : -1;
    }
    if (index >= 0) return *t = tid((Kind)k, index, 0), 1;
  }
  return -1;
}
const char* blanks(const char* p) {                   // (upstream's LFO lines have spaces between the words, and no tabs)
  while (*p == ' ') ++p;
  return p;
}
bool lfo_line(const char* b) {
  const int i = lfo_of(b);
  if (i < 0) return false;
  const char* p = b;
  char w[8];
  int k = 0;
  long long f[7];
  Tid t = 0;
  while (*p && *p != ' ') ++p;
  p = blanks(p);
  while (*p && *p != ' ' && k < 7) w[k++] = *p++;     // (a longer one is cut there, and does not read on)
  w[k] = 0;
  if (!txt::same_nocase(w, "OFF")) {
    const int got = target_of(w, &t);
    if (got < 0) return false;
    if (!got) return Lfos::defaults(&lfos[i]), true;  // (it loads OFF)
  }
  for (long long& v : f) {
    p = blanks(p);
    const bool neg = *p == '-';
    if (*p == '-' || *p == '+') ++p;
    if (!digit(*p)) return false;
    for (v = 0; digit(*p); ++p) v = (long long)((unsigned long long)v * 10 + (unsigned)(*p - '0'));
    if (neg) v = -v;
  }
  Lfos::defaults(&lfos[i]);
  LfoSet& s = lfos[i];
  const int most = t ? Lfos::params(kind_of(t)) : 0, par = (uint8_t)f[0];
  s.t = t ? (Tid)(t + (par < most ? par : most - 1)) : (Tid)0;
  s.wave = (uint8_t)f[1], s.rate = (uint8_t)f[2], s.sync = (uint8_t)f[3], s.retrig = (uint8_t)f[4];
  s.depth = (int8_t)(f[5] < -64 ? -64 : f[5] > 63 ? 63 : f[5]);
  p = blanks(p);
  int h[3 * kSteps];
  k = 0;
  for (; k < 3 * kSteps; ++k) {
    const int c = txt::lower(p[k]);
    if (!digit((char)c) && (c < 'a' || c > 'f')) break;
    h[k] = digit((char)c) ? c - '0' : c - 'a' + 10;
  }
  for (int j = 0; k == 3 * kSteps && j < kSteps; ++j) {   // (a design that is not whole: the triangle stays)
    const int v = h[3 * j] * 16 + h[3 * j + 1] - 64;
    s.step[j] = (int8_t)(v > 63 ? 63 : v), s.shape[j] = (uint8_t)(h[3 * j + 2] % kShapes);
  }
  Lfos::sanitize(&s);
  return true;
}

// ---- the scenes: AB a b, F fader, S selected, L scene target value
int scene_text(const uint8_t* rec, int n, txt::Out* o) {
  int fader = 0;
  scenes.init();
  if (!take_scenes(rec, n, &scenes, &fader)) return 0;
  o->raw("#sidecar scene 2\nAB ").num((uint32_t)(scenes.a + 1)).ch(' ').num((uint32_t)(scenes.b + 1)).raw("\nF ").num((uint32_t)fader);
  o->raw("\nS ").num((uint32_t)(scenes.sel + 1)).ch('\n');
  for (int s = 0; s < kScenes; ++s)
    for (int i = 0; i < scenes.s[s].n; ++i) {
      o->raw("L ").num((uint32_t)s + 1).ch(' ');
      put(o, scenes.s[s].l[i].t, true);
      o->ch(' ').num(scenes.s[s].l[i].v).ch('\n');
    }
  return o->n;
}
bool scene_line(const char* p) {
  char k[8], name[24];
  int a, c;
  word(&p, k, sizeof k);
  if (txt::same(k, "AB")) {
    if (!number(&p, &a, false) || !number(&p, &c, false) || a > kScenes || c > kScenes) return false;
    scenes.set_ab(a - 1, c - 1);
  } else if (txt::same(k, "F")) {
    if (!number(&p, &a, false) || a > kFaderMax) return false;
    scenes.fader = a;
  } else if (txt::same(k, "S")) {
    if (!number(&p, &a, false) || a < 1 || a > kScenes) return false;
    scenes.select(a - 1);
  } else if (txt::same(k, "L")) {
    Tid t;
    if (!number(&p, &a, false) || a < 1 || a > kScenes) return false;
    word(&p, name, sizeof name);
    if (!modsvc::parse(name, (int)strlen(name), &t) || !number(&p, &c, false) || !scenes.lock(a - 1, t, c)) return false;
  } else {
    return false;
  }
  return over(p);
}

// ---- the XY pad: H hold, X or Y slot target depth
int xy_text(const uint8_t* rec, int n, txt::Out* o) {
  Slot s[kAxes][kSlots];
  bool hold;
  if (!take_pad(rec, n, s, &hold)) return 0;
  o->raw("#sidecar xy 1\nH ").ch(hold ? '1' : '0').ch('\n');
  for (int a = 0; a < kAxes; ++a)
    for (int i = 0; i < kSlots; ++i) {
      if (!s[a][i].t) continue;
      o->ch(a ? 'Y' : 'X').ch(' ').num((uint32_t)i + 1).ch(' ');
      if (s[a][i].t == kMorphT) o->raw("MORPH");
      else put(o, s[a][i].t, true);
      put(&o->ch(' '), s[a][i].depth), o->ch('\n');
    }
  return o->n;
}
bool whole(const char* w, int lo, int hi, int* v) { return number(&w, v) && !*w && *v >= lo && *v <= hi; }
bool xy_line(const char* p, Slot s[kAxes][kSlots], bool* hold) {
  char k[4], a[8], name[24], d[8];
  int n, depth;
  Tid t = kMorphT;
  if (!word(&p, k, sizeof k) || !word(&p, a, sizeof a)) return false;
  if (txt::same(k, "H")) {
    if (!whole(a, 0, 1, &n)) return false;
    *hold = n == 1;
  } else if (txt::same(k, "X") || txt::same(k, "Y")) {
    if (!word(&p, name, sizeof name) || !word(&p, d, sizeof d) || !whole(a, 1, kSlots, &n) || !whole(d, -100, 100, &depth)) return false;
    if (!txt::same_nocase(name, "MORPH") && !modsvc::parse(name, (int)strlen(name), &t)) return false;
    s[*k == 'Y'][n - 1] = Slot{t, (int8_t)depth, 0};
  } else {
    return false;
  }
  return over(p);
}

// ---- the sequencer's settings
int tracks_text(const uint8_t* rec, int n, txt::Out* o) {
  if (n != sr::kBytes || rec[0] != sr::kVersion) return 0;
  const uint32_t pins = (uint32_t)(rec[3] | rec[4] << 8) & 0xFFF;
  o->raw("quant=").num(rec[1] & 1u).raw("\npin=0x");  // (the latency is Sidecar's own there, and no setting here)
  for (int k = 8; k >= 0; k -= 4) o->ch("0123456789abcdef"[pins >> k & 15]);
  o->raw("\npinseq=").ch(rec[2] ? '1' : '0').ch('\n');
  for (int r = 0; r < sr::kTracks; ++r) {
    const uint8_t* q = rec + 5 + sr::kEach * r;
    bool any = false;
    for (int k = 0; k < sr::kEach; ++k) any |= q[k] != 0;
    if (!any) continue;
    o->raw("poly=").num((uint32_t)r + 1);
    for (int k = 0; k < sr::kEach; ++k) put(&o->ch(k ? ',' : ':'), k == 6 ? (int8_t)q[k] : q[k]);
    o->ch('\n');
  }
  return o->n;
}
void tracks_line(const char* b, uint8_t* rec) {       // (upstream passes over what it does not know)
  int v = 0;
  if (txt::starts(b, "quant=")) return b += 6, number(&b, &v), rec[1] = v != 0, void();
  if (txt::starts(b, "pinseq=")) return b += 7, number(&b, &v), rec[2] = v != 0, void();
  if (txt::starts(b, "pin=")) {
    b += 4;
    if (b[0] == '0' && txt::lower(b[1]) == 'x') b += 2;
    for (;; ++b) {
      const int c = txt::lower(*b);
      if (!digit((char)c) && (c < 'a' || c > 'f')) break;
      v = (v << 4 | (digit((char)c) ? c - '0' : c - 'a' + 10)) & 0xFFFF;
    }
    return rec[3] = (uint8_t)v, rec[4] = (uint8_t)(v >> 8 & 15), void();
  }
  if (!txt::starts(b, "poly=")) return;
  b += 5;
  int a[1 + sr::kEach] = {}, k = 0;
  while (k <= sr::kEach && number(&b, &a[k])) {
    ++k;
    if (*b != ':' && *b != ',') break;
    ++b;
  }
  if (k < 7 || a[0] < 1 || a[0] > sr::kTracks) return;
  uint8_t* q = rec + 5 + sr::kEach * (a[0] - 1);
  for (int i = 0; i < sr::kEach; ++i) {
    const int most = sr::kMost[i], least = i == 6 ? -most : 0, x = a[1 + i];
    q[i] = (uint8_t)(i == 7 ? x != 0 : i == 1 ? (x <= most && x >= 0 ? x : 0) : x < least ? least : x > most ? most : x);
  }
}
}  // namespace

int key(What w) { return w == kLfo ? KEY_LFO : w == kScene ? KEY_SCENE : w == kXy ? KEY_XY : w == kInserts ? chains::KEY_FX : sr::kKey; }

int text(What w, const uint8_t* rec, int n, char* out, int cap) {
  txt::Out o(out, cap);
  const int k = w == kLfo ? lfo_text(rec, n, &o) : w == kScene ? scene_text(rec, n, &o) : w == kXy ? xy_text(rec, n, &o) : w == kInserts ? ins_text::text(rec, n, &o) : tracks_text(rec, n, &o);
  return o.full ? 0 : k;
}
int record(What w, const char* text, uint32_t n, uint8_t rec[kRecord]) {
  Lines l = {text, n, 0, {}};
  Slot s[kAxes][kSlots] = {};
  bool hold = false;
  if (w == kScene && version_of(text, n, kName[w]) != 2) return 0;   // (0.5.3 locks one of before 0.5.0 too)
  if (w == kXy && version_of(text, n, kName[w]) > 1) return 0;
  if (w == kLfo)
    for (LfoSet& x : lfos) Lfos::defaults(&x);
  if (w == kScene) scenes.init();
  if (w == kInserts) ins_text::begin();
  if (w == kTracks) memset(rec, 0, sr::kBytes), rec[0] = sr::kVersion, rec[2] = 1;
  while (l.next()) {
    if (w == kLfo ? !lfo_line(l.b) : w == kScene ? !scene_line(l.b) : w == kXy && *skip(l.b) && *skip(l.b) != '#' && !xy_line(l.b, s, &hold)) return 0;
    if (w == kInserts && !ins_text::line(l.b)) return 0;
    if (w == kTracks) tracks_line(l.b, rec);
  }
  return w == kLfo ? put_lfos(lfos, rec) : w == kScene ? put_scenes(scenes, rec) : w == kXy ? put_pad(s, hold, rec) : w == kInserts ? ins_text::end(rec) : sr::kBytes;
}

// ---- the learned controllers: QP muted|off|always, R port channel controller fader|a|b|TARGET [depth]
int learned(const char* text, uint32_t n, uint8_t rec[kLearnBytes], int* qp, int* bad) {
  static_assert(kLearnBytes == 4 + kRoutes * (int)sizeof(Route));
  static const char* const kModes[] = {"muted", "off", "always"};   // (learn_msg::QpMode)
  Lines l = {text, n, 0, {}};
  int routes = 0;
  *qp = -1, *bad = 0;
  if (version_of(text, n, "learn") > 1) return 0;
  memset(rec, 0, kLearnBytes);
  auto take = [&] {
    const char* p = l.b;
    char w[32];
    if (txt::starts(p, "QP ")) {
      for (int m = 0; m < 3; ++m)
        if (txt::same(p + 3, kModes[m])) return *qp = m, true;
      return false;
    }
    if (!txt::starts(p, "R ")) return false;
    int n[3], i = 0;                                  // (spaces alone part the words here, as in upstream's take_line)
    ++p;
    for (int& v : n) {
      p = blanks(p);
      if (!digit(*p) || !number(&p, &v, false)) return false;
    }
    if (n[0] > 4 || n[1] < 1 || n[1] > 16 || n[2] > 127) return false;
    for (p = blanks(p); *p && *p != ' ' && i < (int)sizeof w - 1;) w[i++] = *p++;
    w[i] = 0, p = blanks(p);
    const char* deep = *p ? p : nullptr;
    Route r = {(uint8_t)n[0], (uint8_t)(n[1] - 1), (uint8_t)n[2], kTarget, 0, 0, 0};
    for (int k = kFader; k < kTarget; ++k)
      if (txt::same(w, k == kFader ? "fader" : k == kA ? "a" : "b")) r.what = (uint8_t)k;
    if (r.what != kTarget) {
      if (deep) return false;
    } else {
      const char* c = txt::find(w, ':');
      if (const char* d = c ? txt::find(c + 1, ':') : nullptr) {   // NAME:DEPTH, as its console has it
        if (deep) return false;
        i = (int)(d - w), deep = d + 1;
      }
      if (!modsvc::parse(w, i, &r.t)) return false;
      int depth = 32;
      if (deep && (*deep == '+' || !number(&deep, &depth) || *deep || depth < -64 || depth > 63)) return false;
      r.depth = (int8_t)depth;
    }
    for (int k = 0; k < routes; ++k)
      if (!memcmp(rec + 4 + k * (int)sizeof r, &r, 3)) return true;   // (0.5.3 plays the first)
    if (routes == kRoutes) return false;
    return memcpy(rec + 4 + routes++ * (int)sizeof r, &r, sizeof r), true;
  };
  while (l.next()) *bad += !take();
  rec[0] = 1, rec[1] = (uint8_t)routes;               // (modulation_svc.cpp's kLearnVersion)
  return 4 + routes * (int)sizeof(Route);
}

}  // namespace kit_texts
