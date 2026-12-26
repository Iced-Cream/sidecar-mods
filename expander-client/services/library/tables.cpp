// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/tables.cpp - see tables.h.
#include "tables.h"

#include <string.h>

#include <initializer_list>

namespace tables {

using namespace core::wt;
using pools::Entry;

namespace {
constexpr int kPiece = 65536;              // of the file, a card read
constexpr int kWork = 4096;                // a step's, in the FFT's smallest operations
constexpr int kScales = 2;                 // frames a step
constexpr uint32_t kAgainUs = 20000, kCheckUs = 1000000, kNewsUs = 2000;
constexpr int kTries = 100;

inline uint32_t le16(const uint8_t* d) { return d[0] | (uint32_t)d[1] << 8; }
inline void w16(uint8_t* d, uint32_t v) { d[0] = (uint8_t)v, d[1] = (uint8_t)(v >> 8); }
}  // namespace

void Tables::init(pools::Pools* l) {
  memset(static_cast<void*>(this), 0, sizeof *this);
  list = l, to = -1;
}

// ---- the voices
int Tables::voice(uint16_t who) {
  int fr = -1;
  for (int k = 0; k < kVoices; ++k) {
    if (v[k].on && v[k].inst == who) return k;
    if (!v[k].on && fr < 0) fr = k;
  }
  for (int t = 0; fr >= 0 && t < req::kTracks; ++t)
    for (int p = 0; p < voices::kParts; ++p)
      if (voices::Voices::in_part(t, p, who)) {
        v[fr] = Voice{};
        v[fr].inst = who, v[fr].req = (uint8_t)t, v[fr].part = (uint8_t)p, v[fr].on = true;
        return fr;
      }
  return -1;
}
void Tables::voices_check() {
  for (Voice& x : v)
    if (x.on && !voices::Voices::in_part(x.req, x.part, x.inst)) x = Voice{};
}
int Tables::users(int code) const {
  int n = 0;
  for (const Voice& x : v) n += x.on && code && x.a == code;
  return n;
}
bool Tables::msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (who == rows::kFromMod || n < 7 || d[0] != 'W' || d[1] != 'W') return false;
  const int k = voice(who);
  if (k < 0) return true;
  Voice& x = v[k];
  const uint16_t was[2] = {x.a, x.b};
  const uint64_t now = exb_now();
  x.a = (uint16_t)(le16(d + 2) & (pools::kCodes - 1)), x.b = (uint16_t)(le16(d + 4) & (pools::kCodes - 1)), x.uses = d[6];
  if (!x.from) {                           // it reads this instance's block
    int me, count;
    x.from = exb_part(req::kLibrary, -1, &me, &count) == 0 && exb_pool_from(who, me) == 0;
  }
  if (!list->ready()) return true;         // (it asks again)
  const uint16_t c[2] = {x.a, x.b};
  for (int i = 0; i < 2; ++i) {
    if (!pools::row_of(c[i])) continue;
    if (c[i] != was[i]) {                  // picked: a table that failed is tried again
      bad[c[i] / 32] &= ~(1u << (c[i] % 32));
      const uint8_t t = list->e[pools::kTables][c[i]].type;
      if (!i || t > pools::kOff) list->seen(pools::kTables, c[i], now);
    }
    const int s = resident(c[i]);
    if (s >= 0) slot[s].used = now;
  }
  tell(k, x.a);                            // (always: it knows from this that it was heard)
  if (x.b && x.b != x.a) tell(k, x.b);
  return true;
}
void Tables::tell(int k, int code) {
  uint8_t m[6] = {'W', 'T', 0, 0, kSilent, 0};
  const Entry& e = list->e[pools::kTables][code];
  w16(m + 2, (uint32_t)code);
  if (e.type == pools::kBuiltin && e.id < kBuiltins) {
    m[4] = kBuiltin, m[5] = e.id;
  } else if (file(code)) {
    const int s = resident(code);
    m[4] = s >= 0 ? kTable : is_bad(code) ? kFailed : kLoading, m[5] = s >= 0 ? (uint8_t)s : 0;
  }
  exb_send(v[k].inst, EXB_EV_MSG, 0, 0, m, sizeof m, 0);   // (lost: it asks again)
}
void Tables::news(uint8_t gone) {
  for (Voice& x : v)
    if (x.on) x.news = true, x.gone |= gone;
}
void Tables::moved(int code) {
  bad[code / 32] &= ~(1u << (code % 32));
  news(0);
}
void Tables::files_came() {
  memset(bad, 0, sizeof bad);
  news(0);
}
void Tables::replaced(const char* path) {
  if (st != kIdle && txt::same_nocase(slot[to].path, path)) again = true;   // (once it is made)
  for (int s = 0; s < kSlots; ++s) {
    if (!slot[s].ready || !txt::same_nocase(slot[s].path, path)) continue;
    slot[s].ready = false;
    exb_pool_set(s, nullptr, 0, 0, 0);
    news((uint8_t)(1u << s));
  }
}
void Tables::lists_in() {
  memset(bad, 0, sizeof bad);
  news(0);
  for (const Voice& x : v)
    for (const int c : {(int)x.a, (int)x.b})
      if (x.on && pools::row_of(c)) list->seen(pools::kTables, c, exb_now());
}

// ---- the slots
const Entry* Tables::file(int code) const {
  if (!pools::row_of(code)) return nullptr;
  const Entry& e = list->e[pools::kTables][code];
  return e.type == pools::kSample && e.st != card::kMissing && e.path[0] ? &e : nullptr;
}
int Tables::resident(int code) const {
  const Entry* e = file(code);
  for (int s = 0; e && s < kSlots; ++s) {
    const Slot& x = slot[s];
    if (!x.ready) continue;
    const bool known = x.has_sha && e->has_sha && e->st != card::kChanged;
    if (known ? !memcmp(x.sha, e->sha, 32) : txt::same_nocase(x.path, e->path)) return s;
  }
  return -1;
}
bool Tables::busy(int s, bool plays) const {
  for (const Voice& x : v)
    if (x.on && ((plays && x.uses >> s & 1) || resident(x.a) == s || resident(x.b) == s)) return true;
  return false;
}
void Tables::choose() {                    // upstream's start_load and free_slot
  int c = 0;
  for (int pass = 0; pass < 2 && !c; ++pass)
    for (int k = 0; k < kVoices && !c; ++k) {
      const int w = pass ? v[k].b : v[k].a;
      if (v[k].on && file(w) && !is_bad(w) && resident(w) < 0) c = w;
    }
  if (!c) return;
  int s = -1;
  for (int plays = 1; plays >= 0 && s < 0; --plays)
    for (int i = 0; i < kSlots; ++i) {
      if (!slot[i].ready) { s = i; break; }
      if (!busy(i, plays) && (s < 0 || slot[i].used < slot[s].used)) s = i;
    }
  if (s < 0) return;                       // every slot plays: later
  if (slot[s].ready) {
    slot[s].ready = false;
    exb_pool_set(s, nullptr, 0, 0, 0);
    news((uint8_t)(1u << s));
  }
  const Entry& e = *file(c);
  Slot& x = slot[s];
  x.has_sha = e.has_sha && e.st != card::kChanged;
  memcpy(x.sha, e.sha, 32), txt::copy(x.path, sizeof x.path, e.path);
  to = s, code = c, st = kRoom, tries = 0, retry_at = 0, got = 0, job = 0, again = false;
}

// ---- the job
void Tables::fail(const char* why) {
  char t[sizeof slot[0].path + 80];
  txt::Out o(t, sizeof t);
  exb_log(o.raw("wt: ").raw(slot[to].path).raw(": ").raw(why).b);
  const Entry* e = file(code);
  if (e && txt::same_nocase(e->path, slot[to].path)) bad[code / 32] |= 1u << (code % 32);   // (else the row has another by now)
  exb_pool_set(to, nullptr, 0, 0, 0);
  st = kIdle;
  for (int k = 0; k < kVoices; ++k)
    if (v[k].on && (v[k].a == code || v[k].b == code)) tell(k, code);
}
bool Tables::done(const struct exb_event& e) {
  if (st != kRead || job <= 0 || e.a != (uint32_t)job) return false;
  job = 0;
  if (e.b) return fail(got ? "read failed" : "cannot open"), true;
  got += e.n;
  if (got > kFileMax) return fail("larger than 8 MB (a table file at most)"), true;
  if (e.n == kPiece) return true;
  if (got < 44) return fail("too short"), true;
  return take(), true;
}
void Tables::take() {
  if (!core::wavread::parse(raw, got, &info)) return fail("not a WAV / AIFF this reads (PCM 8/16/24/32, float 32/64)");
  size = detect_frame_size(info.frames, info.clm_frame);
  frames = frame_count(info.frames, size);
  if (frames < 1) return fail("no frame in it");
  st = kBuild, at = 0, peak = 0, in_frame = false;
}
void Tables::step(uint64_t now) {
  if (now - checked >= kCheckUs) checked = now, voices_check();
  bool told = true;
  for (Voice& x : v) {
    if (!x.on || !x.news) continue;
    const uint8_t m[3] = {'W', 'N', x.gone};
    if (exb_send(x.inst, EXB_EV_MSG, 0, 0, m, sizeof m, 0) == 0) x.news = false, x.gone = 0;
    else told = false;
  }
  if (st == kIdle && list->ready()) choose();
  else if (st == kRoom && told && now >= retry_at) {   // (no voice still thinks that the slot is what it was)
    void *f, *t;
    const int a = exb_pool_fill(kFileSlot, 0, kFileBytes, &f);
    const int b = exb_pool_fill(to, kFileBytes + (uint32_t)to * kStride, kStride, &t);
    if (a < 0 || b < 0) return fail("no memory for it");
    if (a || b) return;                    // a block has to pass
    raw = static_cast<uint8_t*>(f), data = static_cast<float*>(t), st = kRead;
  } else if (st == kRead && !job && now >= retry_at) {
    const uint32_t left = kFileMax + 1 - got;
    job = exb_file_read(slot[to].path, got, raw + got, left < kPiece ? (int)left : kPiece);
    if (job > 0) return;
    job = 0, retry_at = now + kAgainUs;    // (too many jobs)
    if (++tries >= kTries) fail("cannot open");
  } else if (st == kBuild) {               // upstream's step_build
    int left = kWork;
    float* fr = data + (size_t)at * kFrameFloats;
    if (!in_frame) {
      const size_t from = (size_t)source_frame(info.frames, size, at) * (size_t)size * core::wavread::frame_bytes(info);
      frame.start(&info, raw + info.data_off + from, size, fr), in_frame = true;
    }
    if (!frame.run(&left)) return;
    const float pk = frame_peak(fr);
    if (pk > peak) peak = pk;
    in_frame = false;
    if (++at >= frames) at = 0, st = kScale, gain = peak > 1e-6f ? 0.95f / peak : 1.0f;
  } else if (st == kScale) {               // and step_norm
    for (int k = 0; k < kScales && at < frames; ++k, ++at) {
      float* fr = data + (size_t)at * kFrameFloats;
      for (int i = 0; i < kFrameFloats; ++i) fr[i] *= gain;
    }
    if (at < frames) return;
    st = kIdle;
    if (exb_pool_filled(to, (uint32_t)frames * kFrameFloats, 2, 48000.0f)) return fail("no memory for it");
    slot[to].mem = data, slot[to].made = now;
    slot[to].ready = true, slot[to].frames = (uint16_t)frames, slot[to].used = now;
    if (again) return replaced(slot[to].path);
    char t[sizeof slot[0].path + 80];
    txt::Out o(t, sizeof t);
    o.raw("wt: ").raw(slot[to].path).raw(": ").num((uint32_t)frames).raw(" frames of ").num((uint32_t)size);
    exb_log(o.raw(" samples").raw(info.clm_frame ? " (clm)" : "").b);
    for (int k = 0; k < kVoices; ++k) {    // the voices that wait for it
      if (!v[k].on) continue;
      if (resident(v[k].a) == to) tell(k, v[k].a);
      if (v[k].b != v[k].a && resident(v[k].b) == to) tell(k, v[k].b);
    }
  }
}
uint32_t Tables::due(uint64_t now) const {
  bool any = false, wants = false;
  for (const Voice& x : v) {
    if (!x.on) continue;
    any = true;
    if (x.news) return kNewsUs;
    for (const int c : {(int)x.a, (int)x.b}) wants = wants || (file(c) && !is_bad(c) && resident(c) < 0);
  }
  if (st == kRoom || st == kBuild || st == kScale) return 0;
  if (st == kRead) return job ? ~0u : retry_at > now ? (uint32_t)(retry_at - now) : 0;
  return wants && list->ready() ? kAgainUs : any ? kCheckUs : ~0u;
}

}  // namespace tables
