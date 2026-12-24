// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/slices.cpp - see slices.h.
#include "slices.h"

#include <string.h>

namespace slices {

using namespace core::chop;
using pools::Entry;
using voices::kNoSlot;

namespace {
constexpr int kScan = 64;                  // INSTRUMENTS rows a step
constexpr uint32_t kFeed = 512;            // TRANSIENT's frames a step
constexpr uint32_t kFrames = 1u << 22;     // a sample's at most, as the pool's
constexpr uint32_t kMaxFrameBytes = 128;
constexpr uint32_t kSaveUs = 1000000, kAgainUs = 10000000, kCheckUs = 1000000, kRetryUs = 2000, kWaitUs = 100000, kDropUs = 500000;
constexpr int kKeyFrames = 96;             // upstream's: a pad's way here
constexpr uint8_t kGaveUp = 3;             // Alt's st
constexpr int kNames = 9;
constexpr uint32_t kTail = 60 * 48, kFxTail = 1500 * 48;   // RESAMPLE: taken after the slice's end, frames, as upstream
constexpr uint32_t kMostTake = 120 * 48000;
constexpr uint32_t kStopLate = 50000, kAnswerUs = 1000000, kTakeUs = 60000000, kLookUs = 2000;
enum : uint8_t { kIdle, kHeadRead, kPoint, kFeedRead, kFeeding, kWriting, kWrite };   // the editor's

inline void w16(uint8_t* d, uint32_t v) { d[0] = (uint8_t)v, d[1] = (uint8_t)(v >> 8); }
inline void w32(uint8_t* d, uint32_t v) { w16(d, v), w16(d + 2, v >> 16); }
inline uint32_t r16(const uint8_t* d) { return d[0] | (uint32_t)d[1] << 8; }
inline uint32_t r32(const uint8_t* d) { return r16(d) | r16(d + 2) << 16; }
// The card's root is upstream's here: 0.5.3's folders are in the shared one (D10). A map has its paths without "/shared"
const char* upstreams(const char* path) { return txt::starts(path, "/shared/") ? path + 7 : path; }
void ours(char out[card::kPath], const char* path) {
  if (strlen(path) + 7 >= (size_t)card::kPath) return (void)(out[0] = 0);
  txt::copy(out, card::kPath, "/shared"), txt::copy(out + 7, card::kPath - 7, path);
}
int rank_of(const Entry& e) {
  if (e.type != pools::kInstrument || !e.path[0] || e.st == card::kMissing) return 0;
  return txt::ends_nocase(e.path, ".chop.sfz") ? 2 : txt::ends_nocase(e.path, "-slices.sfz") ? 1 : 0;
}
uint32_t four(const uint8_t* sha) { return r32(sha); }
void hex8(const uint8_t* sha, char out[9]) {
  for (int k = 0; k < 8; ++k) out[k] = "0123456789abcdef"[sha[k / 2] >> (k & 1 ? 0 : 4) & 15];
  out[8] = 0;
}
bool parse_int(const char** p, int* v) {   // upstream's: spaces, a sign, digits; and the ':' after them
  const char* q = *p;
  while (*q == ' ') ++q;
  const bool neg = *q == '-';
  q += neg;
  if (*q < '0' || *q > '9') return false;
  int64_t x = 0;
  for (; *q >= '0' && *q <= '9'; ++q) x = x < 0x7FFFFFFF ? x * 10 + (*q - '0') : x;
  if (x > 0x7FFFFFFF) x = 0x7FFFFFFF;
  *v = (int)(neg ? -x : x), *p = q + (*q == ':');
  return true;
}
}  // namespace

void Slices::init(pools::Pools* l, card::Index* i, voices::Voices* w, sampler::Sampler* s) {
  memset(static_cast<void*>(this), 0, sizeof *this);
  list = l, idx = i, vs = w, samp = s;
  pool = fs = es = lat = refused = -1;
}

// a map's id, never 0. The first is the clock's, so that a Library started again gives none that a voice still has; init()
// can't ask the clock
uint32_t Slices::new_id() {
  if (!ids) ids = (uint32_t)exb_now();
  return ++ids ? ids : ++ids;
}

// ---- the voices
int Slices::voice(uint16_t who) {
  int fr = -1;
  for (int k = 0; k < kVoices; ++k) {
    if (v[k].on && v[k].inst == who) return k;
    if (!v[k].on && fr < 0) fr = k;
  }
  for (int t = 0; fr >= 0 && t < req::kTracks; ++t)
    for (int p = 0; p < voices::kParts; ++p)
      if (voices::Voices::in_part(t, p, who)) {
        v[fr] = Voice{};
        v[fr].inst = who, v[fr].req = (uint8_t)t, v[fr].part = (uint8_t)p, v[fr].on = true, v[fr].slot = -1;
        return fr;
      }
  return -1;
}
void Slices::voices_check() {
  for (int k = 0; k < kVoices; ++k) {
    if (!v[k].on || voices::Voices::in_part(v[k].req, v[k].part, v[k].inst)) continue;
    v[k] = Voice{};
    v[k].slot = -1;
    for (Slot& x : slot) x.has &= ~(1u << k), x.due &= ~(1u << k);
  }
}
int Slices::track(int t) const {
  for (int k = 0; k < kVoices; ++k)
    if (v[k].on && v[k].req == t) return k;
  return -1;
}
bool Slices::to_voice(int k, const uint8_t* d, int len) { return exb_send(v[k].inst, EXB_EV_MSG, 0, 0, d, len, 0) == 0; }
bool Slices::msg(uint16_t who, const uint8_t* d, uint32_t len) {
  if (who == rows::kFromMod || len < 6 || d[0] != 'C' || (d[1] != 'R' && d[1] != 'T' && d[1] != 'P')) return false;
  const int k = voice(who);
  if (k < 0) return true;
  Voice& x = v[k];
  if (d[1] == 'T') {
    if (x.lazy.on && nops < kOps) op[nops++] = Op{kTap, 0, false, tapped ? kNobody : (uint16_t)0, (int8_t)k, 0, (int)r32(d + 2)};
    tapped = 0;
    return true;
  }
  if (d[1] == 'P') {
    if (len < 16 || rs.st != kRsPlaying || !rs.played || rs.length || rs.inst != who) return true;
    uint64_t at;
    memcpy(&at, d + 8, 8), rs.length = r32(d + 4);
    if (!rs.length) return refused = kResample, resample_failed("the slice cannot be played now"), true;
    const uint64_t all = (uint64_t)rs.length + (rs.fx ? kFxTail : kTail);
    samp->cut(at, all > kMostTake ? kMostTake : (uint32_t)all);
    rs.until = exb_now() + all * 125 / 6 + kStopLate;
    ++resamples;
    char t[80];
    txt::Out o(t, sizeof t);
    o.raw("chop: RESAMPLE slice ").num(rs.k + 1u).raw(" of voice ").num(rs.track).raw(rs.fx ? " with its send FX: " : ": ");
    return exb_log(o.num((uint32_t)(all / 48)).raw(" ms").b), true;
  }
  const int row = (int)r16(d + 2);
  if (len < 8 || row < 1 || row > rows::kRows) return true;
  const int code = voices::code_of(row);
  if (code != x.code && x.lazy.on) {       // its markers are of the sample before
    x.lazy.on = false;
    const uint8_t m[3] = {'C', 'L', 0};
    to_voice(k, m, 3);
  }
  x.code = code, x.slot = -1, x.id = r32(d + 4), x.asked = true;
  return true;
}
void Slices::moved(int l, int code) {
  if (l == pools::kSamples)                // who has a map for the row; RESAMPLE's new row is nothing to the others
    for (int k = 0; k < kVoices; ++k) {
      bool has = v[k].code == code;
      for (const Slot& x : slot) has = has || (x.st != Slot::kFree && x.code == code && x.has >> k & 1);
      v[k].forget = v[k].forget || (v[k].on && has);
    }
  if (l == pools::kInstr) fact[code].st = 0, look = true;
}
void Slices::files_came(const char* path) {
  if (!path || txt::ends_nocase(path, ".sfz")) memset(fact, 0, sizeof fact), look = true;   // (a sample is no map)
  for (Slot& x : slot)
    for (Alt& a : x.alt)
      if (a.st == kGaveUp) a.st = voices::kNone;
}
void Slices::replaced(const char* path) {
  for (int s = 0; s < kMaps; ++s) {
    Slot& x = slot[s];
    if (x.st != Slot::kReady || x.gone || !txt::same_nocase(x.path, path)) continue;
    if (x.dirty || s == es || rs.st != kRsIdle) {
      x.st = Slot::kHead;
      continue;
    }
    for (Voice& y : v) y.forget = y.forget || (y.on && y.slot == s);
    set_free(s);
  }
}
void Slices::lists_in() {
  memset(fact, 0, sizeof fact);
  for (Slot& x : slot) x.gone = x.st != Slot::kFree;
  if (rs.st == kRsPlaying) samp->cancel();
  rs.st = kRsIdle;
  for (Voice& x : v) x.forget = x.on;
}

// ---- the maps held
bool Slices::used(int s) const {
  for (const Voice& x : v)
    if (x.on && x.slot == s) return true;
  return false;
}
void Slices::set_free(int s) {
  Slot& x = slot[s];
  for (Alt& a : x.alt) {
    if (a.pin == kNoSlot || !a.path[0]) continue;
    unpin_later(a.pin);
    for (int k = 0; k < kVoices; ++k) v[k].forget = v[k].forget || (v[k].on && x.has >> k & 1);
  }
  x.st = Slot::kFree;
  for (Voice& y : v)
    if (y.slot == s) y.slot = -1;
}
void Slices::info(Slot* x, int code) {     // upstream's fill_sample_info
  const Entry& e = list->e[pools::kSamples][code];
  x->code = code, txt::copy(x->path, sizeof x->path, e.path);
  if (e.has_sha) x->has_sha = true, memcpy(x->sha, e.sha, 32);
  x->m.has_sha = x->has_sha, memcpy(x->m.sha, x->sha, 32);
  const int h = idx->find(e.path);
  x->m.size = h >= 0 && idx->f[h].size != ~0ull ? idx->f[h].size : e.size;
  txt::copy(x->m.sample, sizeof x->m.sample, upstreams(e.path));
  if (!x->m.name[0]) txt::copy(x->m.name, sizeof x->m.name, e.name);
}
int Slices::slot_for(int code, uint64_t now) {
  const Entry& e = list->e[pools::kSamples][code];
  int fr = -1;
  for (int s = 0; s < kMaps; ++s) {
    Slot& x = slot[s];
    if (x.st == Slot::kFree) {
      fr = s;
      continue;
    }
    if (x.gone || !(x.has_sha && e.has_sha ? !memcmp(x.sha, e.sha, 32) : txt::same_nocase(x.path, e.path))) continue;
    x.used = now;
    if (x.code != code || !txt::same(x.path, e.path) || x.has_sha != e.has_sha) {
      if (x.code != code) x.has = x.due = 0;
      if (x.st >= Slot::kHead) info(&x, code);
    }
    if (x.st == Slot::kReady && !x.wav.frames) x.st = Slot::kHead;   // (its sample was not readable: once more)
    return s;
  }
  if (fr < 0) {
    for (int s = 0; s < kMaps; ++s) {
      const Slot& x = slot[s];
      if (used(s) || x.dirty || x.gone || s == fs || s == es) continue;
      if (fr < 0 || x.used < slot[fr].used) fr = s;
    }
    if (fr < 0) return -1;
    set_free(fr);
  }
  Slot& x = slot[fr];
  memset(static_cast<void*>(&x), 0, sizeof x);
  for (Alt& a : x.alt) a.pin = kNoSlot;
  info(&x, code);
  x.st = Slot::kFind, x.none = true, x.used = now, x.loads = list->loads;
  return fr;
}
void Slices::changed(int s, uint64_t now) {   // upstream's map_touch
  Slot& x = slot[s];
  x.none = false, x.id = new_id(), x.due |= x.has;
  x.dirty = true, x.dirty_at = now + kSaveUs;
  if (!x.folder[0]) {
    struct exb_project p;
    if (exb_project(&p) || !p.name[0]) txt::copy(p.name, sizeof p.name, "default");
    int k = 0;
    for (; p.name[k]; ++k) {
      const char c = p.name[k];
      const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
      x.folder[k] = ok ? c : '_';
    }
    x.folder[k] = 0;
  }
  alts_sync(s);
}

// ---- the finder
bool Slices::match(const Slot& x, int code) const {
  const Fact& f = fact[code];
  return f.st == 1 && (f.has_sha && x.has_sha ? f.sha == four(x.sha) : f.path == card::key_of(x.path));
}
void Slices::take_head(int code, uint32_t len) {
  Fact& f = fact[code];
  const Entry& e = list->e[pools::kInstr][code];
  uint8_t sha[32];
  char p[card::kPath], full[card::kPath] = "";
  const int r = slicefile::head(reinterpret_cast<const char*>(head), len, sha, p, sizeof p);
  f.st = r ? 1 : 2, f.has_sha = r == 2, f.sha = r == 2 ? four(sha) : 0, f.path = 0;
  if (!r) return;
  if (p[0] == '/') {
    ours(full, p);
  } else if (p[0]) {                       // from the file's own folder on
    const size_t dir = (size_t)(txt::last(e.path, '/') + 1 - e.path);
    if (dir + strlen(p) < sizeof full) memcpy(full, e.path, dir), txt::copy(full + dir, sizeof full - dir, p);
  }
  if (!full[0]) return;
  f.path = card::key_of(full);
  const int h = f.has_sha ? -1 : idx->find(full);
  if (h >= 0 && idx->hashed(h)) f.has_sha = true, f.sha = four(idx->f[h].sha);
}
void Slices::found_none(Slot* x) {
  x->st = Slot::kHead, x->none = true, x->due |= x->has;
}
void Slices::take_map(int r) {             // upstream's map_read_done
  Slot& x = slot[fs];
  const Entry& e = list->e[pools::kInstr][found];
  if (!r && x.m.has_sha && x.has_sha && memcmp(x.m.sha, x.sha, 32)) {   // another sample's after all
    fact[found].st = 2, find_at = 0, pass = 1, rank = 0, found = -1;
    map_clear(&x.m), info(&x, x.code), x.st = Slot::kFind;
    return;
  }
  char t[sizeof e.path + 120];
  txt::Out o(t, sizeof t);
  o.raw("chop: ").raw(upstreams(e.path)).raw(": ");
  if (r) {
    ++fails;
    exb_log(o.raw("not a slice map it reads (").raw(load.why).raw("): GRID 16").b);
    map_clear(&x.m), info(&x, x.code), found_none(&x);
  } else {
    ++read_n;
    exb_log(o.num((uint32_t)x.m.n).raw(" slices").b);
    x.m.has_sha = false, info(&x, x.code);
    if (rank == 2) txt::copy(x.file, sizeof x.file, e.path), x.saved = true;
    x.st = Slot::kHead, x.none = false, x.id = new_id(), x.due |= x.has;
    if (load.upgraded) changed(fs, exb_now());
    alts_sync(fs);
  }
  fs = -1;
}
void Slices::find_step(uint64_t now) {
  if (fs < 0) {
    for (int s = 0; s < kMaps && fs < 0; ++s)
      if (slot[s].st == Slot::kFind && !slot[s].gone) fs = s;
    for (int s = 0; s < kMaps && fs < 0; ++s)
      if (slot[s].seek && !slot[s].gone) fs = s, info(&slot[s], slot[s].code);
    if (fs < 0) return;
    find_at = 0, pass = slot[fs].has_sha ? 0 : 1, rank = 0, found = -1;
  }
  if (find_job > 0) return;
  Slot& x = slot[fs];
  if (x.st == Slot::kFree || (x.seek && (x.st < Slot::kHead || !x.none))) return (void)(x.seek = false, fs = -1);   // (edited meanwhile, or dropped)
  if (x.st == Slot::kParse) {
    const int r = load.step();
    if (r <= 0) take_map(r);
    return;
  }
  char end[20] = "-";
  if (!pass) hex8(x.sha, end + 1), txt::copy(end + 9, sizeof end - 9, ".chop.sfz");
  for (int k = 0; k < kScan && find_at < pools::kCodes; ++k, ++find_at) {
    const Entry& e = list->e[pools::kInstr][find_at];
    const int r = rank_of(e);
    if (r <= rank || (!pass && !txt::ends_nocase(e.path, end))) continue;
    if (!fact[find_at].st) {
      find_job = exb_file_read(e.path, 0, head, sizeof head);
      if (find_job <= 0) find_job = 0, retry_at = now + kRetryUs;
      return;
    }
    if (!match(x, find_at)) continue;
    rank = (uint8_t)r, found = find_at;
    if (r == 2) find_at = pools::kCodes - 1;
  }
  if (find_at < pools::kCodes) return;
  if (!pass && found < 0) return (void)(pass = 1, find_at = 0);
  if (found < 0 && x.seek) return (void)(x.seek = false, fs = -1);
  if (found < 0) return found_none(&x), (void)(fs = -1);
  if (x.seek && es == fs) return;            // (an edit of it is under way)
  find_job = exb_file_read(list->e[pools::kInstr][found].path, 0, text, slicefile::kText);
  if (find_job <= 0) return (void)(find_job = 0, retry_at = now + kRetryUs);
  if (x.seek) x.seek = false, map_clear(&x.m), info(&x, x.code);
  x.st = Slot::kText;
}

// ---- the editor: what it reads of a sample
void Slices::convert(uint32_t from, uint32_t frames, int16_t* to) const {   // as the pool's loader does (runtime samples.c)
  const core::wavread::Info& a = slot[es].wav;
  const uint32_t fb = core::wavread::frame_bytes(a), bps = a.bits / 8, ch = a.ch > 1 ? 2 : 1;
  for (uint32_t i = 0; i < frames; ++i)
    for (uint32_t c = 0; c < ch; ++c) {
      const float s = core::wavread::sample(a, raw + (from + i) * fb + c * bps) * 32768.0f;
      to[i * ch + c] = s == s ? (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s) : (int16_t)0;
    }
}
bool Slices::read_frames(uint64_t now) {   // w0 up to w1 into `raw`
  const Slot& x = slot[es];
  const uint32_t fb = core::wavread::frame_bytes(x.wav);
  job = exb_file_read(x.path, (uint64_t)x.wav.data_off + (uint64_t)w0 * fb, raw, (int)((w1 - w0) * fb));
  if (job > 0) return true;
  return job = 0, ed_at = now + kRetryUs, false;
}
void Slices::prepare(uint32_t len) {       // the sample's head is read: upstream's map_fit
  Slot& x = slot[es];
  const int h = idx->find(x.path);
  const uint64_t size = h >= 0 ? idx->f[h].size : ~0ull;
  core::wavread::Info a;
  x.st = Slot::kReady, ed = kIdle;
  const bool ok = core::wavread::parse(raw, len, &a, size && size < 0xFFFFFFFFu ? (uint32_t)size : 0xFFFFFFFFu) &&
                  core::wavread::frame_bytes(a) <= kMaxFrameBytes && a.frames >= 2;
  if (!ok) return (void)(x.wav.frames = 0, es = -1);
  if (a.frames > kFrames) a.frames = kFrames;
  x.wav = a;
  x.m.frames = a.frames, x.m.rate = a.rate, x.m.ch = a.ch > 1 ? 2 : 1;
  bool cut = false;
  for (int k = x.m.n - 1; k >= 0; --k) {   // a map of a longer file: inside it
    Slice& s = x.m.s[k];
    if (s.alt >= 0) continue;
    if (s.start + kMinSlice > a.frames) memmove(x.m.s + k, x.m.s + k + 1, sizeof(Slice) * (size_t)(x.m.n - k - 1)), --x.m.n, cut = true;
    else if (s.end > a.frames) s.end = a.frames, cut = true;
  }
  if (cut) exb_log("chop: the map is longer than its sample: cut to it"), x.id = new_id(), x.due |= x.has;
  if (x.m.n) return (void)(es = -1);
  doing = kFirst, n = kDefaultGrid, reach = slicefile::reach(a.rate);
  slicefile::grid_points(a.frames, &n, point);
  at_point = 1, ed = kPoint;               // (none before the first slice's start)
}
void Slices::points(uint64_t now) {        // the next cut that has to be snapped, else the edit
  const Slot& x = slot[es];
  while (at_point < n && (!point[at_point] || point[at_point] >= x.m.frames)) ++at_point;   // (upstream's snap() keeps these)
  if (at_point >= n) return apply(now);
  const uint32_t at = point[at_point];
  w0 = at > reach + 1 ? at - reach - 1 : 0;
  w1 = at + reach + 1 < x.m.frames ? at + reach + 1 : x.m.frames;
  read_frames(now);
}

// ---- the edits
void Slices::answer(const Op& o, const char* what) const {
  char t[40] = "PA";
  txt::Out s(t + 2, sizeof t - 2);
  s.raw("chop: ").raw(what);
  if (o.what == kTap || o.who == kNobody) return;
  if (o.page) return exb_log(t + 2);
  if (o.who == rows::kFromMod) exb_tell(t, 2 + s.n);
  else exb_send(o.who, EXB_EV_MSG, 0, 0, t, 2 + s.n, 0);
}
void Slices::finish(bool ok, uint64_t now, bool changes) {   // the first edit in line is over
  if (doing != kFirst) {
    if (ok && changes) slot[es].undo = before, slot[es].has_undo = true, changed(es, now);
    fine = ok;
    if (inside) return;
    if (!ok && op[0].who == kNobody) refused = doing;
    if (doing == kReplace) answer(op[0], ok ? "replace yes: done" : "replace yes: nothing offered");
    else if (doing != kTrans) answer(op[0], ok ? "ok" : "refused");   // (TRANSIENT's: when it began)
    memmove(op, op + 1, (size_t)--nops * sizeof op[0]);
  }
  ed = kIdle, es = -1, ended = true;
}
int Slices::latency() const {              // the sound's way out and the key's way back, frames
  if (lat >= 0) return lat;
  struct exb_clock c;
  exb_clock(&c);
  return (int)c.lead + kKeyFrames;
}
bool Slices::edit(const Op& o, Slot* x) {  // the ones that need nothing of the sample
  Map& m = x->m;
  const int k = o.a - 1;
  switch (o.what) {
    case kDel: return m.n > 1 && del(&m, k);
    case kMerge: return merge(&m, k);
    case kStart: return move_start(&m, k, o.b);
    case kEnd: return move_end(&m, k, o.b);
    case kSet:
      if (k >= m.n || k < -1 || o.field >= kFields) return false;
      for (int i = k < 0 ? 0 : k; i < (k < 0 ? m.n : k + 1); ++i) field_set(&m.s[i], o.field, o.b);
      return true;
    default: return false;
  }
}
void Slices::begin(const Op& o, uint64_t now) {
  Slot& x = slot[es];
  Voice& y = v[o.voice];
  doing = o.what, before = x.m;
  if (!x.wav.frames || !x.m.n) return finish(false, now, false);
  uint8_t m[4] = {'C', 'L', 1, 110};
  switch (o.what) {
    case kGrid:
      if (o.b < 2 || o.b > kMaxSlices) return finish(false, now, false);
      n = o.b, reach = slicefile::reach(x.m.rate), at_point = 1;
      slicefile::grid_points(x.m.frames, &n, point);
      return (void)(ed = kPoint);
    case kTrans:
      onsets_begin(&on, o.b);
      answer(o, "ok");
      w0 = w1 = 0, ed = kFeedRead;
      return;
    case kSplit:
      if (o.a < 1 || o.a > x.m.n) return finish(false, now, false);
      // fall through
    case kAdd: {
      const Slice& s = x.m.s[o.what == kSplit ? o.a - 1 : 0];
      point[0] = o.what == kSplit && !o.b ? s.start + (s.end - s.start) / 2 : (uint32_t)o.b;
      n = 1, at_point = 0, reach = kSnapFrames, ed = kPoint;
      return;
    }
    case kTap: {
      if (!y.lazy.on) return finish(false, now, false);
      const uint32_t back = (uint32_t)((float)latency() * ((float)x.m.rate / 48000.0f) + 0.5f), played = (uint32_t)o.b;
      point[0] = played > back ? played - back : 0;
      n = 1, at_point = y.lazy.n >= kMaxSlices, reach = kSnapFrames, ed = kPoint;
      return;
    }
    case kUndo:
      if (!x.has_undo) return finish(false, now, false);
      x.m = x.undo;                        // (UNDO again: the edit back)
      return finish(true, now, true);
    case kPlay:
      if (o.a < 1 || o.a > x.m.n || y.lazy.on) return finish(false, now, false);
      m[1] = 'A', m[2] = (uint8_t)(o.a - 1);
      exb_select(y.inst);                  // (its track may have played another machine last)
      return finish(to_voice(o.voice, m, 4), now, false);
    case kResample: return finish(resample(o, x, now), now, false);
    case kReplace: return finish(replace(&x), now, true);
    case kArm:
      exb_select(y.inst);
      if (!to_voice(o.voice, m, 3)) return finish(false, now, false);
      lazy_begin(&y.lazy);
      return finish(true, now, false);
    case kTapNow:                          // the voice says how far it is ('C' 'T')
      m[2] = 2;
      return finish(y.lazy.on && to_voice(o.voice, m, 3), now, false);
    case kBack: return finish(y.lazy.on && lazy_undo(&y.lazy), now, false);
    case kStop:
    case kCancel: {
      if (!y.lazy.on) return finish(false, now, false);
      m[2] = 0;
      if (!to_voice(o.voice, m, 3)) return (void)(ed_at = now + kRetryUs);
      y.lazy.on = false;
      const bool keep = o.what == kStop && y.lazy.n;
      if (keep) lazy_apply(y.lazy, &x.m);
      return finish(true, now, keep);
    }
    default: {
      const bool ok = edit(o, &x);
      return finish(ok, now, true);
    }
  }
}
void Slices::apply(uint64_t now) {         // its cuts are where the sample crosses zero
  Slot& x = slot[es];
  const Op& o = op[0];
  bool ok = true;
  if (doing == kFirst || doing == kGrid) slicefile::grid(&x.m, n, point);
  else if (doing == kAdd) ok = add_marker(&x.m, point[0]);
  else if (doing == kSplit) ok = split(&x.m, o.a - 1, point[0]);
  else if (doing == kTap) {                // (upstream's lazy_tap() snaps it once more: from the same frames, to the same place)
    const uint32_t played = (uint32_t)o.b, back = (uint32_t)((float)latency() * ((float)x.m.rate / 48000.0f) + 0.5f);
    ok = lazy_tap(&v[o.voice].lazy, played, back, slicefile::whole(pcm, w0, x.m.ch), x.m.ch, x.m.frames) >= 0;
    return finish(ok, now, false);
  }
  finish(ok, now, true);
}
void Slices::feed(uint64_t now) {          // TRANSIENT, upstream's transient_step
  Slot& x = slot[es];
  if (on.pos + 256 > x.m.frames) {
    before = x.m;                          // (the page's edits are not held up meanwhile)
    onsets_apply(on, &x.m, nullptr, 0);
    char t[48];
    txt::Out o(t, sizeof t);
    exb_log(o.raw("chop: TRANSIENT: ").num((uint32_t)x.m.n).raw(" slices").b);
    return finish(true, now, memcmp(&before, &x.m, sizeof before) != 0);
  }
  if (ed == kFeedRead) {
    uint32_t piece = kRaw / core::wavread::frame_bytes(x.wav) & ~255u;
    if (piece > (uint32_t)kPieceFrames) piece = kPieceFrames;
    if (w1) memmove(pcm, pcm + (w1 - w0) * x.m.ch, (size_t)kKeep * x.m.ch * sizeof pcm[0]);
    w0 = on.pos, w1 = w0 + piece < x.m.frames ? w0 + piece : x.m.frames, fed = 0;
    if (!read_frames(now)) w1 = 0, w0 = on.pos;   // (moved once: the kept frames stay)
    return;
  }
  const uint32_t left = w1 - w0 - fed, take = left < kFeed ? left : kFeed;
  convert(fed, take, pcm + (kKeep + fed) * x.m.ch), fed += take;
  onsets_feed(&on, slicefile::whole(pcm + kKeep * x.m.ch, w0, x.m.ch), x.m.ch, x.m.frames, w0 + fed);
  if (w0 + fed >= w1) ed = kFeedRead;
}

// ---- its file
void Slices::save_start(uint64_t now) {
  Slot& x = slot[es];
  const int h = idx->find(x.path);
  if (!x.has_sha && h >= 0) {              // named after the sample's content: hashed first
    if (idx->hashed(h)) x.has_sha = x.m.has_sha = true, memcpy(x.sha, idx->f[h].sha, 32), memcpy(x.m.sha, x.sha, 32);
    else if (!(idx->f[h].flags & card::kUnreadable)) return idx->hash_soon(h), (void)(x.dirty_at = now + kWaitUs, es = -1);
  }
  if (!x.file[0]) {                        // upstream's map_path
    txt::Out o(x.file, sizeof x.file);
    o.raw("/shared/CHOP/").raw(x.folder).ch('/');
    const char* s = x.m.name[0] ? x.m.name : "SAMPLE";
    for (int k = 0; *s && k < 23; ++s, ++k) {
      const char c = *s;
      o.ch((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ? c : '_');
    }
    char sum[9] = "nosha000";
    if (x.has_sha) hex8(x.sha, sum);
    if (x.names) o.ch('-').num(x.names + 1u);
    o.ch('-').raw(sum).raw(".chop.sfz");
  }
  x.dirty = false;
  save.start(x.m), ed = kWriting;
}
void Slices::wrote(int code, uint64_t now, bool) {
  Slot& x = slot[es];
  char t[sizeof x.file + 60];
  txt::Out o(t, sizeof t);
  ed = kIdle, es = -1;
  if (code == EXB_DONE_DENIED && x.names < kNames) {   // not this mod's to change: another beside it
    if (x.saved && !x.old[0]) txt::copy(x.old, sizeof x.old, x.file);
    ++x.names, x.file[0] = 0, x.saved = false, x.dirty = true, x.dirty_at = now;
    return;
  }
  if (code) {
    ++fails, x.dirty = true, x.dirty_at = now + kAgainUs;
    return exb_log(o.raw("chop: cannot write ").raw(upstreams(x.file)).b);
  }
  ++written;
  idx->touched(x.file, true, now);
  if (x.saved) x.accept = true;            // its row takes the new content once it is hashed
  else x.add = true;
  x.saved = true;
}
void Slices::lists_step(uint64_t, bool playing) {
  for (Slot& x : slot) {
    if (x.st == Slot::kFree || !(x.add || x.accept)) continue;
    if (x.loads != list->loads) {          // (another project's list by now)
      x.add = x.accept = false;
      continue;
    }
    if (x.add) {
      int out_ = -1;
      const int was = x.old[0] ? list->find(pools::kInstr, x.old) : -1;
      const int r = was > 0 ? list->set_file(pools::kInstr, was, x.file, &out_, pools::kForced, playing)
                            : list->add_take(pools::kInstr, x.file, &out_, playing);
      if (r == pools::kErrBusy) continue;
      x.add = false, x.old[0] = 0;
      char t[sizeof x.file + 80];
      txt::Out o(t, sizeof t);
      o.raw("chop: ").raw(upstreams(x.file)).raw(" written (").num((uint32_t)x.m.n).raw(" slices), INSTRUMENTS: ");
      exb_log(o.raw(pools::result_text(r)).b);
      continue;
    }
    const int h = idx->find(x.file), c = list->find(pools::kInstr, x.file);
    if (h < 0 || c < 0) continue;
    if (!idx->hashed(h)) {
      idx->hash_soon(h);
      continue;
    }
    if (list->at_row >= 0 || list->gen != idx->gen) continue;   // (the rows are being looked at)
    if (list->e[pools::kInstr][c].st == card::kChanged) list->accept(pools::kInstr, c);
    x.accept = false;
  }
}

// ---- RESAMPLE
void Slices::resample_failed(const char* why) {
  char t[120];
  txt::Out o(t, sizeof t);
  if (rs.st == kRsPlaying && samp->status().seq == rs.seq) samp->cancel();
  rs.st = kRsFailed;
  exb_log(o.raw("chop: RESAMPLE failed: ").raw(why).b);
}
bool Slices::resample(const Op& o, const Slot& x, uint64_t now) {
  if (rs.st == kRsPlaying || rs.st == kRsWriting || rs.st == kRsOffer) return false;
  if (o.a < 1 || o.a > x.m.n || v[o.voice].lazy.on) return false;
  sampler::Config c;                       // (the user's own settings stay as they are)
  c.src = core::samp::kSrcVoice, c.sub = recmsg::kVoiceOfTrack[v[o.voice].req], c.start = core::samp::kManual, c.pre_ms = 0, c.bars = 0;
  c.trim = c.normalise = false, c.slices = core::samp::kNoSlices, c.max_s = 120, c.fx = o.b != 0;
  txt::Out name(c.name, sizeof c.name);
  const char* s = x.m.name[0] ? x.m.name : "CHOP";
  for (int k = 0; *s && k < 20; ++s, ++k) {
    const char q = *s;
    name.ch((q >= 'A' && q <= 'Z') || (q >= 'a' && q <= 'z') || (q >= '0' && q <= '9') || q == '-' ? q : '_');
  }
  name.raw("-S").num((uint32_t)o.a);
  char why[64], t[120];
  if (!samp->arm(c, why, sizeof why)) {
    txt::Out l(t, sizeof t);
    return exb_log(l.raw("chop: RESAMPLE: the sampler said ").raw(why).b), false;
  }
  rs = {};
  rs.st = kRsPlaying, rs.seq = samp->status().seq, rs.fx = o.b != 0;
  rs.voice = o.voice, rs.track = v[o.voice].req, rs.inst = v[o.voice].inst, rs.k = (int8_t)(o.a - 1);
  rs.a = x.m.s[rs.k].start, rs.b = x.m.s[rs.k].end, rs.until = now + kTakeUs;
  txt::copy(rs.path, sizeof rs.path, x.path);
  return true;
}
void Slices::resample_step(uint64_t now) {
  if (rs.st != kRsPlaying && rs.st != kRsWriting) return;
  const sampler::Sampler::Status s = samp->status();
  if (s.seq != rs.seq) return resample_failed("another take began");
  if (s.state == core::samp::kFailed) return rs.st = kRsWriting, resample_failed(s.error);
  if (s.state == core::samp::kIdle) return resample_failed("the take was cancelled");
  if (s.state == core::samp::kDone) {
    if (!s.row[0]) return rs.st = kRsWriting, resample_failed("the take has no row in SAMPLES");
    char t[200];
    txt::Out o(t, sizeof t);
    txt::copy(rs.wav, sizeof rs.wav, s.wav), txt::copy(rs.row, sizeof rs.row, s.row), rs.st = kRsOffer;
    o.raw("chop: RESAMPLE of slice ").num(rs.k + 1u).raw(" -> ").raw(s.row).raw(" (").raw(s.wav).raw("): REPLACE? (chop=replace:yes|no)");
    return exb_log(o.b);
  }
  if (rs.st == kRsPlaying && !rs.played && s.state == core::samp::kRecording) {   // the take runs: now the slice
    const uint8_t m[5] = {'C', 'A', (uint8_t)rs.k, 127, 1};
    exb_select(rs.inst);
    if (exb_send(rs.inst, EXB_EV_MSG, 0, 0, m, sizeof m, 0) == 0) rs.played = true, rs.until = now + kAnswerUs;
  } else if (rs.st == kRsPlaying && now >= rs.until) {
    if (!rs.length) return resample_failed(rs.played ? "the voice did not answer" : "the take did not begin");
    samp->stop(), rs.st = kRsWriting, rs.until = now + kTakeUs;
  } else if (rs.st == kRsWriting && now >= rs.until) {
    resample_failed("the take was not written");
  }
}
bool Slices::replace(Slot* x) {            // YES: the take becomes the slice's own sample, played whole
  if (rs.st != kRsOffer) return false;
  Map& m = x->m;
  rs.st = kRsIdle;
  if (!txt::same(x->path, rs.path) || rs.k >= m.n || m.s[rs.k].start != rs.a || m.s[rs.k].end != rs.b) {
    char t[200];
    txt::Out o(t, sizeof t);
    exb_log(o.raw("chop: RESAMPLE: slice ").num(rs.k + 1u).raw(" changed meanwhile: the take kept as ").raw(rs.wav).raw(", not used").b);
    return false;
  }
  int a = 0;
  while (a < m.nalt && !txt::same(m.alt[a], rs.wav)) ++a;
  if (a == kAlts) return false;
  if (a == m.nalt) ++m.nalt, txt::copy(m.alt[a], sizeof m.alt[a], rs.wav);
  Slice& s = m.s[rs.k];
  s.alt = (int8_t)a;                       // what the take has in it is not done to it again
  s.pitch = s.fine = 0, s.rev = 0, s.stut = 1, s.tape = kTapeOff, s.nudge = 0;
  if (x->alt[a].path[0]) {                 // a take of that name was there: the file is another now
    unpin_later(x->alt[a].pin);
    x->alt[a] = Alt{}, x->alt[a].pin = kNoSlot;
  }
  char t[160];
  txt::Out o(t, sizeof t);
  exb_log(o.raw("chop: slice ").num(rs.k + 1u).raw(" now plays ").raw(rs.wav).b);
  return true;
}

// ---- what is next
void Slices::next(uint64_t now) {
  while (nops) {
    const Voice& y = v[op[0].voice];
    if (y.on && y.slot < 0 && y.asked && !y.forget) return;   // (its map is being placed)
    if (y.on && y.slot >= 0 && slot[y.slot].st < Slot::kHead) return;
    es = y.on ? y.slot : -1;
    if (es >= 0) break;
    if (op[0].what == kReplace) rs.st = kRsIdle;
    answer(op[0], op[0].what == kReplace ? "replace yes: nothing offered" : "refused");
    memmove(op, op + 1, (size_t)--nops * sizeof op[0]);
  }
  if (es < 0)
    for (int s = 0; s < kMaps && es < 0; ++s)
      if (slot[s].st == Slot::kHead && !slot[s].gone) es = s;
  if (es >= 0) {
    if (slot[es].st == Slot::kReady) return begin(op[0], now);
    job = exb_file_read(slot[es].path, 0, raw, kRaw);
    if (job <= 0) return (void)(job = 0, es = -1, ed_at = now + kRetryUs);
    ed = kHeadRead;
    return;
  }
  for (int s = 0; s < kMaps && es < 0; ++s) {
    Slot& x = slot[s];
    if (x.st == Slot::kReady && x.dirty && now >= x.dirty_at && x.m.frames) es = s;
    else if (x.gone && s != fs && (!x.dirty || x.st != Slot::kReady)) set_free(s);
  }
  if (es >= 0) save_start(now);
}
bool Slices::done(const struct exb_event& e) {
  const uint64_t now = exb_now();
  if (find_job > 0 && e.a == (uint32_t)find_job) {
    find_job = 0;
    if (fs < 0) return true;
    Slot& x = slot[fs];
    if (x.st == Slot::kFind || x.seek) {
      if (find_at < pools::kCodes) take_head(find_at, e.b ? 0 : e.n);
    } else if (x.st == Slot::kText) {
      const char* p = upstreams(list->e[pools::kInstr][found].path);
      char dir[card::kPath];
      const char* end = txt::last(p, '/');
      txt::copy(dir, sizeof dir, p, end ? (size_t)(end - p) : 0);
      const bool ok = !e.b && e.n && e.n < (uint32_t)slicefile::kText;
      text[ok ? e.n : 0] = 0;
      load.start(text, ok ? e.n : 0, dir, &x.m, up), x.st = Slot::kParse;
    }
    return true;
  }
  if (job <= 0 || e.a != (uint32_t)job) return false;
  job = 0;
  if (es < 0) return true;
  if (ed == kHeadRead) return prepare(e.b ? 0 : e.n), true;
  if (ed == kWrite) return wrote((int)e.b, now, false), true;
  const uint32_t want = (w1 - w0) * core::wavread::frame_bytes(slot[es].wav);
  if (e.b || e.n < want) {                 // the sample went, or is another now
    slot[es].wav.frames = 0;
    return finish(false, now, false), true;
  }
  if (ed == kPoint) {
    const Map& m = slot[es].m;
    convert(0, w1 - w0, pcm);
    point[at_point] = snap(slicefile::whole(pcm, w0, m.ch), m.ch, m.frames, point[at_point], reach);
    ++at_point;
  } else if (ed == kFeedRead) {
    ed = kFeeding;
  }
  return true;
}
void Slices::step(uint64_t now, bool playing) {
  if (retry_at && now >= retry_at) retry_at = 0;
  if (now - checked >= kCheckUs) checked = now, voices_check();
  if (!list->ready()) return;
  for (Voice& x : v) {
    if (!x.on || !x.asked || x.slot >= 0 || x.forget) continue;
    const Entry& e = list->e[pools::kSamples][x.code];
    const int k = (int)(&x - v);
    if (e.type != pools::kSample || !e.path[0]) {   // a live source, or nothing: no map
      uint8_t m[9] = {'C', 'K'};
      w16(m + 2, (uint32_t)voices::row_of(x.code)), m[8] = x.req;
      if (to_voice(k, m, 9)) x.asked = false;
      continue;
    }
    x.slot = slot_for(x.code, now);
    if (x.slot >= 0) slot[x.slot].due |= 1u << k;
  }
  if (look) {
    look = false;
    for (int s = 0; s < kMaps; ++s)
      if (slot[s].st == Slot::kReady && slot[s].none) slot[s].seek = true;   // (it plays its GRID 16 until one is found)
  }
  resample_step(now);
  if (!retry_at) find_step(now);
  if (job <= 0 && now >= ed_at) switch (ed) {
      case kIdle: next(now); break;
      case kPoint: points(now); break;
      case kFeedRead:
      case kFeeding: feed(now); break;
      case kWriting: {
        const int r = save.step(slot[es].m, out);
        if (r > 0) break;
        if (r < 0) {
          ++fails, ed = kIdle, es = -1;
          exb_log("chop: the map does not fit its file");
          break;
        }
        ed = kWrite;
      }
      // fall through
      case kWrite:
        job = exb_file_write(slot[es].file, out, save.n);
        if (job <= 0) job = 0, ed_at = now + kRetryUs;
        break;
      default: break;
    }
  lists_step(now, playing);
  if (!ended) alts_step(now), tell(now);
  ended = false;
}
uint32_t Slices::due(uint64_t now) const {
  uint64_t at = ~0ull;
  const auto by = [&](uint64_t t) { at = t < at ? t : at; };
  if (retry_at) by(retry_at);
  bool any = false, waits = false;
  for (const Voice& x : v) {
    any = any || x.on;
    if (x.on && x.forget) by(retry_at ? retry_at : now);
    waits = waits || (x.on && x.asked && x.slot < 0 && !x.forget);
  }
  for (const Slot& x : slot) {
    if (x.st == Slot::kFree) continue;
    if (x.due && x.st >= Slot::kHead) by(retry_at ? retry_at : now);
    if (ed == kIdle && (x.st == Slot::kHead || x.gone)) by(now > ed_at ? now : ed_at);
    if (ed == kIdle && x.dirty && x.st == Slot::kReady && x.m.frames) by(x.dirty_at > ed_at ? x.dirty_at : ed_at);
    if (x.add || x.accept) by(now + kWaitUs);
    if ((x.st < Slot::kHead || x.seek) && !x.gone && find_job <= 0) by(retry_at ? retry_at : now);
    if (pool >= 0 && !x.gone)
      for (const Alt& a : x.alt)
        if (a.path[0] && a.st == voices::kNone && a.hashing) by(now + kWaitUs);
        else if (a.path[0] && (a.st == voices::kNone || (a.st == voices::kReady && a.pin != a.slot))) by(retry_at ? retry_at : now);
  }
  if (ndrop) by(drop[0].at);
  if (rs.st == kRsPlaying) by(!rs.played ? now + kLookUs : rs.until);
  if (rs.st == kRsWriting) by(now + kWaitUs);
  if (ed != kIdle && job <= 0) by(now > ed_at ? now : ed_at);
  if (nops && ed == kIdle) by((now > ed_at ? now : ed_at) + 200);
  if (waits) by(now + kRetryUs);           // (no slot is free, or the lists are not in)
  if (any) by(checked + kCheckUs);
  return at == ~0ull ? ~0u : at <= now ? 0 : (uint32_t)(at - now);
}

// ---- to the voices
bool Slices::send_map(int s, int k) {
  const Slot& x = slot[s];
  uint8_t m[6 + kMaxSlices * 30];
  const uint32_t row = (uint32_t)voices::row_of(x.code);
  m[0] = 'C', w16(m + 2, row);
  if (x.none || (v[k].asked && v[k].slot == s && v[k].id == x.id)) {
    m[1] = 'K', w32(m + 4, x.none ? 0 : x.id), m[8] = v[k].req;
    return to_voice(k, m, 9);
  }
  m[1] = 'B', m[4] = (uint8_t)x.m.n, m[5] = (uint8_t)x.m.nalt, w32(m + 6, x.m.frames), m[10] = v[k].req & 7;
  for (int a = 0; a < x.m.nalt; ++a) {
    const bool in = x.alt[a].st == voices::kReady && x.alt[a].pin == x.alt[a].slot;
    w16(m + 11 + 6 * a, in ? x.alt[a].slot : kNoSlot), w32(m + 13 + 6 * a, in ? x.alt[a].frames : 0);
  }
  if (!to_voice(k, m, 11 + 6 * x.m.nalt)) return false;
  m[1] = 'S', m[4] = 0, m[5] = (uint8_t)x.m.n;
  uint8_t* q = m + 6;
  for (int i = 0; i < x.m.n; ++i, q += 30) {
    const Slice& c = x.m.s[i];
    w32(q, c.start), w32(q + 4, c.end), q[8] = (uint8_t)c.pitch, q[9] = (uint8_t)c.fine, q[10] = (uint8_t)c.gain, q[11] = c.rev;
    w16(q + 12, c.atk_ms), w16(q + 14, c.dec_ms), q[16] = c.loop, q[17] = c.choke, w16(q + 18, (uint16_t)c.nudge);
    q[20] = c.stut, q[21] = c.stut_len, q[22] = c.stut_dec, q[23] = c.tape, w16(q + 24, c.tape_ms), q[26] = c.nbr;
    q[27] = (uint8_t)c.alt, q[28] = c.poly, q[29] = c.gate;
  }
  if (!to_voice(k, m, (int)(q - m))) return false;
  m[1] = 'E', w32(m + 4, x.id);
  return to_voice(k, m, 8);
}
void Slices::tell(uint64_t now) {          // one voice a step
  if (retry_at) return;
  for (int k = 0; k < kVoices; ++k) {
    if (!v[k].on || !v[k].forget) continue;
    const uint8_t m[4] = {'C', 'X', 0, 0};
    if (!to_voice(k, m, 4)) return (void)(retry_at = now + kRetryUs);
    v[k].forget = false, v[k].slot = -1, v[k].asked = false;   // (it asks anew)
    for (Slot& x : slot) x.has &= ~(1u << k), x.due &= ~(1u << k);
    return;
  }
  for (int s = 0; s < kMaps; ++s) {
    Slot& x = slot[s];
    if (x.st < Slot::kHead || !x.due || x.gone) continue;
    const int k = __builtin_ctz(x.due);
    if (!send_map(s, k)) return (void)(retry_at = now + kRetryUs);
    if (v[k].slot == s) v[k].asked = false;
    x.due &= ~(1u << k), x.has |= 1u << k;
    return;
  }
}

// ---- the slices that have a sample of their own (RESAMPLE's): loaded and held in BOX POOL
void Slices::unpin_later(uint16_t s) {
  if (s == kNoSlot || ndrop == kDrops) return;   // (more than that at a time: they stay until the pool goes)
  drop[ndrop].slot = s, drop[ndrop++].at = exb_now() + kDropUs;
}
void Slices::alts_sync(int s) {            // an edit may drop some, and number them anew
  Slot& x = slot[s];
  bool any = x.m.nalt;
  for (const Alt& a : x.alt) any = any || a.path[0];
  if (!any) return;
  Alt was[kAlts];
  memcpy(was, x.alt, sizeof was);
  for (int a = 0; a < kAlts; ++a) {
    Alt& y = x.alt[a];
    y = Alt{};
    y.pin = kNoSlot;
    if (a >= x.m.nalt) continue;
    ours(y.path, x.m.alt[a]);
    for (Alt& o : was)
      if (o.path[0] && txt::same(o.path, y.path)) {
        y = o, o.path[0] = 0;
        break;
      }
  }
  for (const Alt& o : was)
    if (o.path[0]) unpin_later(o.pin);
}
void Slices::alts_step(uint64_t now) {
  if (pool < 0 || retry_at) return;
  uint8_t m[voices::Voices::kWantBytes];
  while (ndrop && now >= drop[0].at) {
    m[0] = voices::UNPIN, rows::put14(m + 1, drop[0].slot);
    if (exb_send(pool, EXB_EV_MSG, 0, 0, m, 3, 0) < 0) return (void)(retry_at = now + kRetryUs);
    memmove(drop, drop + 1, (size_t)--ndrop * sizeof drop[0]);
  }
  for (Slot& x : slot)
    for (int a = 0; x.st >= Slot::kHead && !x.gone && a < x.m.nalt; ++a) {
      Alt& y = x.alt[a];
      int len = 0;
      if (y.path[0] && y.st == voices::kNone) {
        const int h = idx->find(y.path);
        if (h >= 0 && !idx->hashed(h) && !(idx->f[h].flags & card::kUnreadable)) {   // by its content: a take may have the
          idx->hash_soon(h), y.hashing = true;                                       // name and size of one before it
          continue;
        }
        y.hashing = false;
        y.tag = (uint16_t)(kTag + next_tag++ % kTags);
        len = voices::Voices::want_msg(m, y.tag, y.path, h >= 0 && idx->f[h].size != ~0ull ? idx->f[h].size : 0,
                                       h >= 0 && idx->hashed(h) ? idx->f[h].sha : nullptr);
      } else if (y.st == voices::kReady && y.pin == kNoSlot) {
        m[0] = voices::PIN, rows::put14(m + 1, y.slot), len = 3;
      }
      if (!len) continue;
      if (exb_send(pool, EXB_EV_MSG, 0, 0, m, len, 0) < 0) return (void)(retry_at = now + kRetryUs);
      if (y.st == voices::kNone) y.st = voices::kLoading, y.entry = voices::kNoEntry;
      else y.pin = y.slot, x.due |= x.has, x.id = new_id();   // the voices hear of it once it is held
      return;
    }
}
void Slices::from_pool(const uint8_t* d, uint32_t len) {
  if (len < 26 || d[0] != voices::STATE) return;
  const uint32_t tag = rows::get14(d + 1), entry = rows::get14(d + 3), s = rows::get14(d + 5), frames = rows::get5(d + 9);
  if (tag != voices::kNews && tag < (uint32_t)kTag) return;
  const bool ready = d[7] == 2 && d[8] & 1, loading = d[7] == 1 || (d[7] == 2 && !ready);
  for (Slot& x : slot)
    for (Alt& y : x.alt) {
      if (x.st == Slot::kFree || !y.path[0] || y.st == voices::kNone || y.st == kGaveUp) continue;
      if (tag == voices::kNews ? entry == voices::kNoEntry || y.entry != entry : y.tag != tag) continue;
      y.entry = (uint16_t)entry;
      if (ready ? y.st == voices::kReady && y.slot == s && y.frames == frames : loading && y.st == voices::kLoading) continue;
      const bool was = y.st == voices::kReady;
      if (y.pin != kNoSlot) unpin_later(y.pin), y.pin = kNoSlot;
      y.st = ready ? voices::kReady : loading ? voices::kLoading : was ? voices::kNone : kGaveUp;
      y.slot = (uint16_t)s, y.frames = frames;
      if (was) x.due |= x.has, x.id = new_id();
    }
}
void Slices::pool_check() {
  if (vs->pool == pool) return;
  pool = vs->pool, ndrop = 0;              // what it held, and its pins, went with it
  for (Slot& x : slot) {
    if (x.st == Slot::kFree || !x.m.nalt) continue;
    for (Alt& a : x.alt) a.st = voices::kNone, a.pin = kNoSlot;
    x.due |= x.has, x.id = new_id();
  }
}

// ---- the editor on the box's screen
const Voice* Slices::voice_of(int t) const {
  const int k = track(t);
  if (k < 0) return nullptr;
  for (const voices::Voice& x : vs->v)     // (a voice whose SRC went to none does not say so here)
    if (x.on && x.inst == v[k].inst) return x.sel && voices::code_of(x.sel) == v[k].code ? &v[k] : nullptr;
  return nullptr;
}
const Slot* Slices::slot_of(int t) const {
  const Voice* y = voice_of(t);
  return y && y->slot >= 0 && slot[y->slot].st == Slot::kReady && slot[y->slot].wav.frames ? &slot[y->slot] : nullptr;
}
bool Slices::transient_on(int t) const {
  const Slot* x = slot_of(t);
  if (!x) return false;
  if (es == x - slot && (ed == kFeedRead || ed == kFeeding)) return true;
  for (int k = 0; k < nops; ++k)
    if (op[k].what == kTrans && v[op[k].voice].slot == x - slot) return true;
  return false;
}
bool Slices::edit_now(int t, Word what, int a, int b, int field) {
  const Slot* const x = slot_of(t);
  if (!x || !x->m.n || nops == kOps) return false;
  const int s = (int)(x - slot);
  const Op o = {what, (uint8_t)field, false, kNobody, (int8_t)track(t), a, b};
  // A cut that is being placed, or anything in line, goes first. TRANSIENT does not: it has the last word, as upstream's
  const bool feeds = ed == kFeedRead || ed == kFeeding;
  const bool looks = what == kGrid || what == kTrans || what == kAdd || what == kSplit;
  if (looks || nops > (feeds ? 1 : 0) || ed == kPoint) return op[nops++] = o, true;
  const uint64_t now = exb_now();
  const bool was_written = ed == kWriting && es == s, was_ended = ended;
  const uint8_t ed_was = was_written ? (uint8_t)kIdle : ed, doing_was = doing;
  const int es_was = was_written ? -1 : es;
  if (was_written) slot[s].dirty = true, slot[s].dirty_at = now + kSaveUs;   // (its text is made from the map: once more, whole)
  inside = true, fine = false, es = s;
  begin(o, now);
  inside = false, ed = ed_was, es = es_was, doing = doing_was, ended = was_ended;
  return fine;
}
bool Slices::keep_slice() {
  if (rs.st != kRsOffer && rs.st != kRsFailed) return false;
  return rs.st = kRsIdle, true;
}

// ---- upstream's console words
int Slices::command(const char* p, uint16_t who, bool page, txt::Out* o) {
  if (!txt::starts(p, "chop") || (p[4] && p[4] != '=')) return 0;
  if (!p[4]) {
    o->raw("chop: maps read ").num(read_n).raw(" written ").num(written).raw(" fails ").num(fails).raw(" lat ").num((uint32_t)latency()).raw(" resamples ").num(resamples);
    for (const Voice& y : v) {
      if (!y.on || y.slot < 0 || slot[y.slot].st < Slot::kHead) continue;
      const Slot& x = slot[y.slot];
      o->raw("; V").num(y.req + 1u).ch(' ').raw(x.m.name).ch(' ').num((uint32_t)x.m.n).raw(" slices");
      o->raw(x.dirty ? " (unsaved)" : "").raw(y.lazy.on ? " LAZY" : "");
    }
    return 1;
  }
  const char* a = p + 5;
  const auto word = [&](const char* w) {
    const size_t len = strlen(w);
    if (!txt::starts(a, w) || (a[len] && a[len] != ':')) return false;
    return a += len + (a[len] == ':'), true;
  };
  if (word("lat")) {
    int x;
    if (txt::same(a, "auto")) lat = -1;
    else if (parse_int(&a, &x)) lat = x < 0 ? -1 : x > 9600 ? 9600 : x;
    o->raw("chop: LAZY latency ").num((uint32_t)latency()).raw(" frames").raw(lat < 0 ? " (estimate)" : "");
    return 1;
  }
  static const struct { const char* w; uint8_t what, args; } kWords[] = {   // args: 1 a slice, 2 a number, 4 the number may be left out
      {"grid", kGrid, 2}, {"trans", kTrans, 2}, {"add", kAdd, 2}, {"del", kDel, 1}, {"merge", kMerge, 1}, {"split", kSplit, 7},
      {"start", kStart, 3}, {"end", kEnd, 3}, {"undo", kUndo, 0}, {"play", kPlay, 1}, {"set", kSet, 1}, {"lazy", kArm, 0}, {"resample", kResample, 1}, {"map", kFirst, 0}};
  for (const auto& w : kWords) {
    if (!word(w.w)) continue;
    int t = -1;
    Op x = {w.what, 0, page, who, 0, 0, 0};
    bool ok = parse_int(&a, &t) && t >= 0 && t < req::kTracks;
    const int k = ok ? track(t) : -1;
    if (w.what == kFirst) {
      const int s = k >= 0 ? v[k].slot : -1;
      if (!ok) return o->raw("chop=map:V"), 1;
      if (s < 0 || slot[s].st < Slot::kHead || !slot[s].m.n) return o->raw("chop: voice ").num((uint32_t)t).raw(" has no map yet"), 1;
      const Map& m = slot[s].m;
      o->raw("chop: V").num(t + 1u).ch(' ').raw(m.name).ch(' ').num(m.frames).raw(" frames ").num(m.rate).raw(" Hz ").num(m.ch).raw(" ch, ");
      o->num((uint32_t)m.n).raw(" slices").raw(slot[s].file[0] ? " in " : "").raw(upstreams(slot[s].file)).ch(':');
      for (int i = 0; i < m.n; ++i) o->ch(' ').num(i + 1u).ch(':').num(m.s[i].start).ch('-').num(m.s[i].end);
      return 1;
    }
    if (w.args & 1) ok = ok && parse_int(&a, &x.a);
    if (w.args & 2) ok = ok && (parse_int(&a, &x.b) || w.args & 4);
    if (w.what == kSet) {
      char f[12] = "";
      for (int i = 0; i < 11 && *a && *a != ':'; ++i) f[i] = *a++, f[i + 1] = 0;
      a += *a == ':';
      const int n_ = field_of(f);
      ok = ok && n_ >= 0 && parse_int(&a, &x.b), x.field = (uint8_t)n_;
    } else if (w.what == kArm) {
      static const char* const kHow[] = {"arm", "tap", "undo", "stop", "cancel"};
      static const uint8_t kWhat[] = {kArm, kTapNow, kBack, kStop, kCancel};
      int h = 0;
      while (h < 5 && !txt::same(a, kHow[h])) ++h;
      ok = ok && h < 5, x.what = h < 5 ? kWhat[h] : x.what;
    }
    if (w.what == kResample) x.b = txt::same(a, "fx");
    x.voice = (int8_t)k;
    if (!ok || k < 0 || nops == kOps) return o->raw("chop: refused"), 1;
    op[nops++] = x;
    return 2;
  }
  if (word("replace")) {
    const bool yes = txt::same(a, "yes"), offered = rs.st == kRsOffer;
    if (yes && offered && nops == kOps) return o->raw("chop: refused"), 1;
    if (yes && offered) {   // to the map of the voice it was taken from, after the edits before it
      const int k = track(rs.track);
      op[nops++] = Op{kReplace, 0, page, who, (int8_t)(k < 0 ? rs.voice : k), 0, 0};
      return 2;
    }
    const bool ok = !yes && (offered || rs.st == kRsFailed);
    if (offered || rs.st == kRsFailed) rs.st = kRsIdle;
    return o->raw("chop: replace ").raw(yes ? "yes" : "no").raw(ok ? ": done" : ": nothing offered"), 1;
  }
  if (word("voice")) return o->raw("chop: not in this version"), 1;
  o->raw("chop: chop=grid:V:N trans:V:SENS add:V:FRAME del|merge:V:K split:V:K[:FRAME] start|end:V:K:FRAME set:V:K:FIELD:VALUE undo:V "
         "play:V:K lazy:V:arm|tap|undo|stop|cancel lat:N|auto map:V resample:V:K[:fx] replace:yes|no");
  return 1;
}

}  // namespace slices
