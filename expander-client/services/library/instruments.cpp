// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/instruments.cpp - see instruments.h. The kept members' file: 'M', version, u16 samples, then each
// one's sha256 (zeros: not known) and u64 size, little endian, in the order the .sfz names them.
#include "instruments.h"

#include <string.h>

#include "msamp/msamp.h"

namespace inst {
namespace {
using namespace rows;
using voices::code_of;
using voices::row_of;

constexpr int kChars = 512;                // of the text a step
constexpr int kMarkChars = 4096;               // characters looked through for an .elmulti's mark a step
constexpr int kTakeRegions = 32, kTakeSamples = 16, kResolves = 8, kKeeps = 16;   // a step
constexpr int kWants = 8;                  // samples asked of the pool at a time: its queue has 64 places, for everybody
constexpr int kSends = 8;                  // pins a step
constexpr int kChunks = 64;                // of a file, while its loop is looked for (upstream)
constexpr int kPartSamples = 128, kPartRegions = 40;   // a message's
constexpr uint32_t kGapUs = 1000;          // between two messages to voices: the box's messages share 64 KB
constexpr uint32_t kRetryUs = 2000, kAgainUs = 100000, kCheckUs = 1000000;
constexpr uint64_t kHoldUs = 10000000;     // an instrument no voice has selected stays pinned: its notes may still sound
constexpr uint64_t kSilentUs = 5000000;    // the pool said nothing for so long: asked again
constexpr uint32_t kUnset = core::msamp::kUnset;
constexpr int kNobody = -2;

inline void w16(uint8_t* d, uint32_t v) { d[0] = (uint8_t)v, d[1] = (uint8_t)(v >> 8); }
inline void w32(uint8_t* d, uint32_t v) { w16(d, v), w16(d + 2, v >> 16); }
inline uint32_t r16(const uint8_t* d) { return d[0] | (uint32_t)d[1] << 8; }
inline uint32_t r32(const uint8_t* d) { return r16(d) | r16(d + 2) << 16; }
inline bool zeros(const uint8_t* d) {
  for (int k = 0; k < 32; ++k)
    if (d[k]) return false;
  return true;
}
// 'M' 'R' of ../msamp/msamp_svc.cpp
void encode(const core::msamp::Region& r, uint8_t* d) {
  w16(d, (uint16_t)r.sample);
  d[2] = r.lokey, d[3] = r.hikey, d[4] = r.keycenter, d[5] = r.lovel, d[6] = r.hivel, d[7] = r.trigger, d[8] = r.loop_mode;
  d[9] = 0;
  w16(d + 10, (uint16_t)r.transpose), w16(d + 12, (uint16_t)r.pitch_keytrack);
  w16(d + 14, r.seq_length), w16(d + 16, r.seq_position), w16(d + 18, 0);
  w32(d + 20, r.offset), w32(d + 24, r.end), w32(d + 28, r.loop_start), w32(d + 32, r.loop_end);
  const float f[14] = {r.tune, r.volume, r.amplitude, r.pan, r.width, r.position, r.amp_veltrack,
                       r.lorand, r.hirand, r.attack, r.hold, r.decay, r.sustain, r.release};
  memcpy(d + 36, f, sizeof f);
}
}  // namespace
void sfz_name(const uint8_t* key, char out[32]) {
  memcpy(out, "library/sfz/", 12);
  for (int k = 0; k < 16; ++k) out[12 + k] = "0123456789abcdef"[key[k / 2] >> (k & 1 ? 0 : 4) & 15];
  out[28] = 0;
}

// ---- the text
void Reader::start(const char* p) {
  txt::copy(path, sizeof path, p);
  st = kCard, job = 0, tries = 0, retry_at = 0;
}
bool Reader::done(const struct exb_event& e) {
  if (st != kCard || job <= 0 || e.a != (uint32_t)job) return false;
  job = 0;
  len = (int)e.n, at = 0, d.err[0] = 0;
  if (!e.b && len > 0 && len <= kText) return st = kLook, true;
  txt::copy(d.err, sizeof d.err, len > kText ? "it is over 256 KB" : "it cannot be read");
  return st = kBad, true;
}
void Reader::step(uint64_t now) {
  if (st == kCard && !job && now >= retry_at) {
    job = exb_file_read(path, 0, text, sizeof text);
    if (job > 0) return;
    job = 0, retry_at = now + kAgainUs;   // (too many jobs)
    if (++tries < 20) return;
    txt::copy(d.err, sizeof d.err, "it cannot be read"), st = kBad;
  } else if (st == kLook) {   // upstream's is_elmulti(), and where the text ends
    static const char kMark[] = "[[key-zones";
    bool is = false, none = false;
    for (int k = 0; k < kMarkChars && at < len && !is && !none; ++k, ++at) {
      none = !text[at];
      is = text[at] == '[' && (!at || text[at - 1] == '\n' || text[at - 1] == '\r') && len - at >= (int)sizeof kMark - 1 &&
           !memcmp(text + at, kMark, sizeof kMark - 1);
    }
    if (!is && !none && at < len) return;
    text[len] = 0;
    // The card's root is upstream's here: 0.5.3's folders are in the shared one (D10)
    const char* end = txt::last(path, '/');
    txt::copy(dir, sizeof dir, path + 7, (size_t)(end - (path + 7)));   // (past "/shared")
    d.regions = region, d.max_regions = kRegions, d.samples = sample, d.max_samples = kSamples;
    core::msamp::read_open(mem, text, len, dir, &d, is);
    st = kParse;
  } else if (st == kParse) {
    const int r = core::msamp::read_more(mem, kChars);
    if (r <= 0) st = r ? kBad : kGood;
  }
}
bool Reader::path_of(int i, char out[card::kPath]) const {
  const size_t n = strlen(sample[i]);
  if (n + 7 >= (size_t)card::kPath) return out[0] = 0, false;
  memcpy(out, "/shared", 7), memcpy(out + 7, sample[i], n + 1);
  return true;
}

// ---- the voices
void Instruments::init(pools::Pools* l, card::Index* i, voices::Voices* w) {
  memset(static_cast<void*>(this), 0, sizeof *this);
  list = l, idx = i, vs = w;
  pool = reads_for = loading = -1;
  for (Voice& x : v) x.sending = -1;
}
int Instruments::set_of(int code) const {
  for (int s = 0; code && s < kSets; ++s)
    if (set[s].st != Set::kFree && set[s].st != Set::kLeaving && set[s].code == code) return s;
  return -1;
}
int Instruments::users(int code) const {
  int n = 0;
  for (const Voice& x : v) n += x.on && code && x.code == code;
  return n;
}
int Instruments::voice(uint16_t who) {
  int fr = -1;
  for (int k = 0; k < kVoices; ++k) {
    if (v[k].on && v[k].inst == who) return k;
    if (!v[k].on && fr < 0) fr = k;
  }
  for (int t = 0; fr >= 0 && t < req::kTracks; ++t)
    for (int p = 0; p < voices::kParts; ++p) {
      if (!voices::Voices::in_part(t, p, who)) continue;
      v[fr] = Voice{who, (uint8_t)t, (uint8_t)p, true, 0, -1, 0};
      for (Set& x : set) x.given &= ~(1ull << fr), x.recall &= ~(1ull << fr);
      return fr;
    }
  return -1;
}
void Instruments::voices_check() {
  for (int k = 0; k < kVoices; ++k) {
    if (!v[k].on || voices::Voices::in_part(v[k].req, v[k].part, v[k].inst)) continue;
    v[k].on = false, v[k].code = 0, v[k].sending = -1;
    for (Set& x : set) x.given &= ~(1ull << k), x.recall &= ~(1ull << k);
  }
}
bool Instruments::msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (who == kFromMod || n != 5 || d[0] != 'M' || d[1] != 'W') return false;
  const int row = (int)r16(d + 2), k = voice(who);
  if (k < 0 || row > kRows) return true;
  const uint64_t bit = 1ull << k;
  if (pool >= 0) exb_pool_from(who, pool);   // (each time: a voice made again has the same handle)
  v[k].code = row ? code_of(row) : 0;
  if (row) list->seen(pools::kInstr, v[k].code, exb_now());
  const int s = set_of(v[k].code);
  if (s >= 0 && !d[4]) set[s].given &= ~bit;   // it had to let it go, or it did not come whole
  if (v[k].sending >= 0 && v[k].sending != s) v[k].sending = -1;
  if (d[4] && row && (s < 0 || !(set[s].given & bit))) {   // one an earlier LIBRARY gave it, or taken back just now
    uint8_t m[4] = {'M', 'X'};
    w16(m + 2, (uint32_t)row);
    if (exb_send(who, EXB_EV_MSG, 0, 0, m, 4, 0) < 0) return true;   // (not answered: it asks again)
  }
  const bool is = row && list->e[pools::kInstr][v[k].code].type == pools::kInstrument;
  uint8_t m[5] = {'M', 'A'};
  w16(m + 2, (uint32_t)row);
  m[4] = s >= 0 && set[s].given & bit ? 2 : is && (s < 0 || set[s].st != Set::kFailed) ? 1 : 0;
  exb_send(who, EXB_EV_MSG, 0, 0, m, 5, 0);
  return true;
}

// ---- which instruments are here
void Instruments::leave(int s) {
  Set& x = set[s];
  x.recall |= x.given, x.given = 0;
  x.st = Set::kLeaving, x.hold = false;
  for (Voice& y : v)
    if (y.sending == s) y.sending = -1;
  if (reads_for == s) reads_for = kNobody;
}
void Instruments::lost(int s) {
  Set& x = set[s];
  if (x.st == Set::kReady && !users(x.code)) return leave(s);
  x.recall |= x.given, x.given = 0;
  for (Voice& y : v)
    if (y.sending == s) y.sending = -1;
  for (int i = 0; i < x.nsamples; ++i) {
    Smp& y = x.smp[i];
    wanted -= y.st == Smp::kLoading;
    if (y.st == Smp::kLoading || y.st == Smp::kReady) y.st = Smp::kWant;
  }
  if (x.st == Set::kReady) x.st = Set::kLoad;
}
void Instruments::moved(int code) {
  const int s = set_of(code);
  if (s >= 0) leave(s);
}
void Instruments::refound(int code) {
  const int s = set_of(code);
  if (s >= 0 && set[s].st == Set::kFailed) leave(s);
}
void Instruments::files_came() {
  for (int s = 0; s < kSets; ++s) {
    Set& x = set[s];
    if (x.st == Set::kFailed) leave(s);
    if (x.st != Set::kReady) continue;
    x.look = 0;
    for (int i = 0; i < x.nsamples; ++i) x.smp[i].absent |= x.smp[i].st == Smp::kMissing;   // (a file it could not read may be another now)
  }
}
void Instruments::replaced(const char* path) {
  for (int s = 0; s < kSets; ++s) {
    const Set& x = set[s];
    if (x.st == Set::kFree || x.st == Set::kLeaving) continue;
    bool is = txt::same_nocase(list->e[pools::kInstr][x.code].path, path);
    for (int i = 0; i < x.nsamples && !is; ++i) is = txt::same_nocase(x.path[i], path);
    if (is) leave(s);                      // (read again as a voice has it)
  }
}
void Instruments::pool_check() {
  if (vs->pool != pool) {   // what it held, and its pins, went with it
    pool = vs->pool;
    for (int s = 0; s < kSets; ++s) {
      for (Smp& y : set[s].smp) y.pin = kNoSlot;
      if (set[s].st == Set::kLoad || set[s].st == Set::kReady) lost(s);
    }
  } else if (pool >= 0) {   // the same place, perhaps another one: a sample asked for anew says so
    const uint64_t now = exb_now();
    for (int s = 0; s < kSets; ++s)
      for (int i = 0; set[s].st == Set::kReady && i < set[s].nsamples; ++i) {
        if (set[s].smp[i].st != Smp::kReady) continue;
        uint8_t m[voices::Voices::kWantBytes];
        ask(m, voices::Voices::want_msg(m, (uint32_t)(kTag + s * kSamples + i), set[s].path[i], 0, nullptr, set[s].smp[i].start), now);
        break;
      }
  }
  for (const Voice& x : v)
    if (x.on && pool >= 0) exb_pool_from(x.inst, pool);
}
void Instruments::place_sets(uint64_t now) {
  for (const Voice& x : v) {
    if (!x.on || !x.code) continue;
    const int s = set_of(x.code);
    if (s >= 0) {
      set[s].had = now, set[s].hold = true;
      continue;
    }
    if (!list->ready() || list->e[pools::kInstr][x.code].type != pools::kInstrument) continue;
    int fr = -1, old = -1;
    bool leaving = false;
    for (int k = 0; k < kSets; ++k) {
      if (set[k].st == Set::kFree) fr = k;
      else if (set[k].st == Set::kLeaving) leaving = true;
      else if (!users(set[k].code) && (old < 0 || set[k].had < set[old].had)) old = k;
    }
    if (fr < 0) {   // the one no voice has had for the longest makes room (all in use: it waits, as upstream)
      if (!leaving && old >= 0) leave(old), more = true;
      return;
    }
    Set& y = set[fr];
    y.st = Set::kText, y.code = x.code, y.nregions = y.nsamples = y.at = 0, y.given = y.recall = 0;
    y.had = now, y.hold = true, y.keep = y.learned = false, y.refused = 0, more = true;
  }
  for (int s = 0; s < kSets; ++s) {
    Set& x = set[s];
    if (x.st == Set::kFree || x.st == Set::kLeaving || users(x.code) || now - x.had < kHoldUs) continue;
    if (x.st == Set::kReady) x.hold = false;
    else leave(s);
  }
}

// ---- the .sfz, for a voice or for an edit of the list
bool Instruments::read(int code, int bank, const char* path, int confirm, bool take_) {
  if (nedit == kEdits) return false;
  Edit& e = edit[nedit++];
  e.code = code, e.bank = bank, e.confirm = confirm, e.take = take_;
  txt::copy(e.path, sizeof e.path, path);
  return true;
}
void Instruments::read_next(uint64_t now, bool playing) {
  if (loads != list->loads) {   // another project's list: the edits were for the one before
    loads = list->loads, nedit = 0;
    if (reads_for == kSets) reads_for = kNobody;
  }
  if (reads_for == -1) {
    for (int s = 0; s < kSets && reads_for < 0 && loading < 0; ++s)
      if (set[s].st == Set::kText) reads_for = loading = s, rd.start(list->e[pools::kInstr][set[s].code].path);
    if (reads_for < 0 && nedit && list->ready()) reads_for = kSets, rd.start(edit[0].path);
  }
  if (reads_for == -1) return;
  if (!rd.ended()) return rd.step(now), (void)(more = more || rd.st > Reader::kCard);
  if (reads_for >= 0 && reads_for < kSets) {
    Set& x = set[reads_for];
    if (rd.st == Reader::kGood) {
      if (x.st == Set::kText) x.st = Set::kTake, x.at = 0, x.nregions = rd.d.nregions, x.nsamples = rd.d.nsamples;
      return;   // (take() lets the reader go)
    }
    char t[160];
    txt::Out o(t, sizeof t);
    exb_log(o.raw("msamp: ").raw(list->e[pools::kInstr][x.code].name).raw(": ").raw(rd.d.err).b);
    x.st = Set::kFailed;
  } else if (reads_for == kSets) {
    list->read_done(edit[0].code, edit[0].bank, edit[0].path, edit[0].confirm, edit[0].take, playing, rd.st == Reader::kGood,
                    rd.d.nregions, rd.d.nsamples, rd.d.err);
    memmove(edit, edit + 1, (size_t)--nedit * sizeof edit[0]);
  }
  rd.st = Reader::kIdle, reads_for = -1, more = true;
}
void Instruments::take(int s) {   // the reader's regions as the voices get them, its samples' paths
  Set& x = set[s];
  if (!x.at) list->members(pools::kInstr, x.code, x.nsamples), x.load = rd.d.load, x.planned = false;
  if (x.at < x.nsamples) {   // the samples first: a region's loop goes to its sample
    for (int k = 0; k < kTakeSamples && x.at < x.nsamples; ++k, ++x.at) {
      Smp& y = x.smp[x.at];
      y = Smp{};
      y.entry = y.slot = y.pin = kNoSlot, y.reg_e = kUnset;
      if (!rd.path_of(x.at, x.path[x.at])) y.st = Smp::kMissing;
      memset(x.member[x.at], 0, kMember);
    }
    return;
  }
  const int from = x.at - x.nsamples;
  for (int r = from; r < from + kTakeRegions && r < x.nregions; ++r, ++x.at) {
    const core::msamp::Region& g = rd.region[r];
    encode(g, x.region[r]);
    Smp& y = x.smp[g.sample];
    if (g.loop_end != kUnset && y.reg_e == kUnset) y.reg_s = g.loop_start == kUnset ? g.offset : g.loop_start, y.reg_e = g.loop_end;
  }
  if (x.at < x.nsamples + x.nregions) return;
  rd.st = Reader::kIdle, reads_for = -1;
  x.st = Set::kMembers, x.at = 0;
}

// ---- its samples: where they are, their loops, the pool
void Instruments::members(int s) {   // what the card has of them from an earlier time
  Set& x = set[s];
  if (member_job > 0) return;
  const pools::Entry& e = list->e[pools::kInstr][x.code];
  const int h = idx->find(e.path);
  x.has_key = h >= 0 && idx->hashed(h);
  if (x.has_key) memcpy(x.key, idx->f[h].sha, 32);
  char name[32];
  if (x.has_key) sfz_name(x.key, name), member_job = exb_file_read(name, 0, text_buf, sizeof text_buf);
  if (x.has_key && member_job > 0) return;
  member_job = 0, x.st = Set::kResolve, x.at = 0;
}
void Instruments::resolve(int s) {
  Set& x = set[s];
  if (!x.at) x.gen = idx->gen, x.planned = false;   // (what changes from here on is another look)
  for (int k = 0; k < kResolves && x.at < x.nsamples; ++k, ++x.at) {
    Smp& y = x.smp[x.at];
    if (y.st != Smp::kTodo) continue;
    const uint8_t* m = x.member[x.at];
    const bool known = !zeros(m);
    uint64_t size;
    memcpy(&size, m + 32, 8);
    x.keep = x.keep || !known;
    int h;
    const int st = idx->resolve(known ? m : nullptr, size, x.path[x.at], &h);
    if (h >= 0) txt::copy(x.path[x.at], card::kPath, idx->f[h].path);
    else if (st == card::kMissing) y.st = Smp::kMissing, y.absent = true;
  }
  if (x.at < x.nsamples) return;
  x.st = Set::kLoad, x.at = 0;
}
void Instruments::look_again(int s) {   // are its missing samples on the card now?
  Set& x = set[s];
  if (x.look < 0) x.look = 0, x.gen = idx->gen;
  for (int k = 0; k < kResolves && x.look < x.nsamples; ++x.look) {
    Smp& y = x.smp[x.look];
    if (y.st != Smp::kMissing || !y.absent || !x.path[x.look][0]) continue;
    const uint8_t* m = x.member[x.look];
    uint64_t size;
    memcpy(&size, m + 32, 8);
    int h;
    idx->resolve(zeros(m) ? nullptr : m, size, x.path[x.look], &h), ++k;
    if (h < 0) continue;
    for (int i = x.look; i < x.nsamples; ++i)   // loaded, then the voices get it anew
      if (x.smp[i].st == Smp::kMissing && x.smp[i].absent && x.path[i][0]) x.smp[i].st = Smp::kTodo, x.smp[i].absent = false;
    x.st = Set::kResolve, x.at = 0, x.look = -1, loading = s, more = true;
    return;
  }
  if (x.look < x.nsamples) return (void)(more = true);
  x.look = -1;
}
// A WAV's format, length and first loop (its smpl chunk), as upstream's audio_parse finds them. `n` bytes of the file from
// its byte head_pos on are in `head`. False: more of it is needed, from the new head_pos on
bool Instruments::header_in(int n) {
  Smp& y = set[loading].smp[head_smp];
  int at = 0;
  if (!head_chunks) {
    if (n < 12 || memcmp(head, "RIFF", 4) || memcmp(head + 8, "WAVE", 4)) return true;
    at = 12;
  }
  for (; head_chunks < kChunks; ++head_chunks) {
    const bool all = n < kHead;   // the file ends here
    const bool is = n - at >= 8 && !memcmp(head + at, "smpl", 4) && r32(head + at + 4) >= 60;
    if (n - at < 8 || (is && n - at < 8 + 60)) {
      if (all || !at) return true;
      return head_pos += (uint64_t)at, head_chunks = head_chunks ? head_chunks : 1, false;
    }
    const uint8_t* c = head + at;
    if (!memcmp(c, "fmt ", 4) && n - at >= 8 + 16) y.ch = c[10] < 2 ? 1 : 2, y.rate = r32(c + 12), y.start = r16(c + 20);
    if (!memcmp(c, "data", 4) && y.start) y.frames = r32(c + 4) / y.start;   // (start: a frame's bytes until plan())
    if (is) {
      if (r32(c + 8 + 28)) y.loop_s = r32(c + 8 + 44), y.loop_e = r32(c + 8 + 48), y.file_loop = y.loop_e > y.loop_s;
      return true;
    }
    const uint64_t next = (uint64_t)at + 8 + r32(c + 4) + (r32(c + 4) & 1);
    if (next + 8 > (uint64_t)n) {
      if (all) return true;
      return head_pos += next, ++head_chunks, false;
    }
    at = (int)next;
  }
  return true;
}
void Instruments::heads(int s) {
  Set& x = set[s];
  if (head_job > 0 || retry_at || x.planned) return;
  for (int k = 0; k < kMarkChars / 32 && x.at < x.nsamples; ++k, ++x.at) {
    Smp& y = x.smp[x.at];
    if (y.st != Smp::kTodo) continue;
    if (txt::ends_nocase(x.path[x.at], ".wav")) {
      head_pos = 0, head_chunks = 0, head_smp = x.at;
      head_job = exb_file_read(x.path[x.at], 0, head, kHead);
      if (head_job > 0) return;
      head_job = 0, retry_at = exb_now() + kRetryUs;   // too many jobs
      return;
    }
    sized(x, x.at);
  }
  if (x.at == x.nsamples) plan(s);
}
void Instruments::sized(Set& x, int i) {   // a sample's header is read: what the whole of it takes
  Smp& y = x.smp[i];
  y.st = Smp::kWant, y.start = 0;
  if (y.frames && y.rate >= 1000) return (void)(y.bytes = y.frames * 2 * y.ch);
  y.frames = 0, y.rate = 48000;            // (an .aif: its size will do)
  const int h = idx->find(x.path[i]);
  y.bytes = h >= 0 && idx->f[h].size < ~0u ? (uint32_t)idx->f[h].size : 0;
}
// Which samples are held whole (upstream plan, plan_sample), once every header is read
void Instruments::plan(int s) {
  Set& x = set[s];
  uint64_t need = 0;
  for (int i = 0; i < x.nsamples; ++i) need += x.smp[i].st == Smp::kMissing ? 0 : x.smp[i].bytes;
  const uint64_t budget = (uint64_t)vs->ram.budget_kb << 10;
  const bool ram = (x.load == 1 || (!x.load && need <= core::msamp::kAutoRam)) && (!budget || need <= budget / 2);
  x.ram = ram;
  for (int i = 0; i < x.nsamples; ++i) {
    Smp& y = x.smp[i];
    const uint32_t n = (uint32_t)((uint64_t)y.rate * kStartMs / 1000);
    const uint32_t ls = y.file_loop ? y.loop_s : y.reg_s, le = y.file_loop ? y.loop_e : y.reg_e;
    const bool loops = (y.file_loop || y.reg_e != kUnset) && le >= n && le - (ls > n ? ls : n) < kLoopMax;
    y.start = ram || loops || (y.frames && n + n / 4 >= y.frames) ? 0 : n;
    if (y.short_of) y.start = n;
  }
  x.planned = true;
}
bool Instruments::done(const struct exb_event& e) {
  if (rd.done(e)) return more = true;
  if (member_job > 0 && e.a == (uint32_t)member_job) {
    member_job = 0;
    if (loading < 0 || set[loading].st != Set::kMembers) return true;   // (written, or no longer wanted)
    Set& x = set[loading];
    if (!e.b && e.n == (uint32_t)(4 + x.nsamples * kMember) && text_buf[0] == 'M' && text_buf[1] == kKeepVersion &&
        r16(text_buf + 2) == (uint32_t)x.nsamples)
      memcpy(x.member, text_buf + 4, (size_t)x.nsamples * kMember);
    x.st = Set::kResolve, x.at = 0;
    return more = true;
  }
  if (head_job <= 0 || e.a != (uint32_t)head_job) return false;
  head_job = 0, more = true;
  if (loading < 0 || set[loading].st != Set::kLoad) return true;
  Set& x = set[loading];
  if (!e.b && !header_in((int)e.n)) {
    head_job = exb_file_read(x.path[head_smp], head_pos, head, kHead);
    if (head_job > 0) return true;
    head_job = 0;   // (it plays without its loop)
  }
  if (x.smp[head_smp].st == Smp::kTodo) sized(x, head_smp);
  return true;
}
bool Instruments::ask(const uint8_t* m, int n, uint64_t now) {
  if (pool >= 0 && exb_send(pool, EXB_EV_MSG, 0, 0, m, n, 0) == 0) return true;
  return retry_at = now + kRetryUs, false;
}
void Instruments::wants(int s, uint64_t now) {
  Set& x = set[s];
  if (wanted && now - heard >= kSilentUs) {   // an answer was lost: the pool says again what it has
    heard = now;
    for (int i = 0; i < x.nsamples; ++i)
      if (x.smp[i].st == Smp::kLoading) x.smp[i].st = Smp::kWant, --wanted;
  }
  if (pool < 0 || now < retry_at || !x.planned) return;
  for (int i = 0, k = 0; i < x.nsamples && wanted < kWants && k < 2; ++i) {
    Smp& y = x.smp[i];
    if (y.st != Smp::kWant || y.pin != kNoSlot) continue;
    const int h = idx->find(x.path[i]);
    const card::File* f = h >= 0 ? &idx->f[h] : nullptr;
    uint8_t m[voices::Voices::kWantBytes];
    const int n = voices::Voices::want_msg(m, (uint32_t)(kTag + s * kSamples + i), x.path[i], f && f->size != ~0ull ? f->size : 0,
                                           f && idx->hashed(h) ? f->sha : nullptr, y.start);
    if (!ask(m, n, now)) return;
    if (!wanted) heard = now;
    y.st = Smp::kLoading, y.entry = kNoSlot, ++wanted, ++k, more = true;
  }
}
void Instruments::state(int s, int i, const uint8_t* d) {
  Set& x = set[s];
  Smp& y = x.smp[i];
  const uint32_t entry = get14(d + 3), slot = get14(d + 5), frames = get5(d + 14);
  const bool ready = d[7] == 2 && (d[8] & 1 || (y.start && get5(d + 9) >= y.start)), loads_ = d[7] == 1 || (d[7] == 2 && !ready);
  if (y.st == Smp::kReady) {
    if (d[7] == 2 && y.pin == y.slot) y.entry = (uint16_t)entry;   // (loaded whole for somebody else, in another slot: this one stays)
    else if (!ready || y.slot != slot || y.frames != frames) lost(s);
    else y.entry = (uint16_t)entry;
    return;
  }
  if (y.st != Smp::kLoading) return;
  if (x.st == Set::kLeaving) return (void)(y.st = Smp::kMissing, --wanted, more = true);
  if (loads_) return (void)(y.entry = (uint16_t)entry);
  --wanted;
  if (ready) y.st = Smp::kReady, y.entry = (uint16_t)entry, y.slot = (uint16_t)slot, y.frames = frames;
  else if (entry == voices::kNoEntry && ++x.refused < 100) y.st = Smp::kWant, retry_at = exb_now() + kAgainUs;   // its queue is full
  else if (!d[7]) y.st = Smp::kWant;   // it went before it was here
  else if (d[8] & 4 && !y.start) y.start = (uint32_t)((uint64_t)y.rate * kStartMs / 1000), y.short_of = true, y.st = Smp::kWant;
  else y.st = Smp::kMissing, y.no_room = d[8] & 4, y.absent = idx->find(x.path[i]) < 0;
}
void Instruments::from_pool(const uint8_t* d, uint32_t n) {
  if (n < 26 || d[0] != voices::STATE) return;
  const uint32_t tag = get14(d + 1), entry = get14(d + 3);
  heard = exb_now();
  if (tag != voices::kNews) {
    const int s = ((int)tag - kTag) / kSamples, i = ((int)tag - kTag) % kSamples;
    if (tag >= kTag && s < kSets && i < set[s].nsamples && set[s].st >= Set::kLoad) state(s, i, d);
    return;
  }
  if (entry == voices::kNoEntry) return;
  for (int s = 0; s < kSets; ++s)
    for (int i = 0; (set[s].st == Set::kLoad || set[s].st == Set::kReady) && i < set[s].nsamples; ++i)
      if (set[s].smp[i].entry == entry) state(s, i, d);
}
void Instruments::settle(int s) {   // every sample is in the pool, or will not be
  Set& x = set[s];
  int out = 0, no_room = 0, starts = 0;
  for (int i = 0; i < x.nsamples; ++i) {
    const Smp& y = x.smp[i];
    if (y.st != Smp::kReady && y.st != Smp::kMissing) return;
    if (y.st == Smp::kReady && y.pin != y.slot) return;   // (pinned before a voice hears of it)
    out += y.st == Smp::kMissing, no_room += y.st == Smp::kMissing && y.no_room, starts += y.st == Smp::kReady && y.start;
  }
  x.st = Set::kReady, x.given = 0, x.at = 0, x.look = -1, x.keep_gen = idx->gen - 1, more = true;
  char t[160];
  txt::Out o(t, sizeof t);
  o.raw("msamp: ").raw(list->e[pools::kInstr][x.code].name).raw(": ").num((uint32_t)x.nregions).raw(" regions, ");
  o.num((uint32_t)x.nsamples).raw(" samples");
  if (out) o.raw(", ").num((uint32_t)out).raw(" left out");
  if (no_room) o.raw(" (").num((uint32_t)no_room).raw(" for want of room in the pool)");
  if (starts) o.raw(", ").num((uint32_t)starts).raw(" from the card");
  exb_log(t);
}
void Instruments::recalls(int s, uint64_t now) {
  Set& x = set[s];
  uint8_t m[4] = {'M', 'X'};
  w16(m + 2, (uint32_t)row_of(x.code));
  for (int k = 0; x.recall && k < kVoices; ++k) {
    if (!(x.recall >> k & 1)) continue;
    if (exb_send(v[k].inst, EXB_EV_MSG, 0, 0, m, 4, 0) < 0) return (void)(retry_at = now + kRetryUs);
    x.recall &= ~(1ull << k);
  }
}
void Instruments::pins(int s, uint64_t now) {
  Set& x = set[s];
  if (x.recall || now < retry_at || pool < 0) return;   // (no voice may read what is let go)
  for (int i = 0, k = 0; i < x.nsamples; ++i) {
    Smp& y = x.smp[i];
    const uint16_t to = x.hold && y.st == Smp::kReady ? y.slot : kNoSlot;
    if (y.pin == to) continue;
    if (k == kSends) return (void)(more = true);
    uint8_t m[3] = {(uint8_t)(y.pin != kNoSlot ? voices::UNPIN : voices::PIN)};
    put14(m + 1, y.pin != kNoSlot ? y.pin : to);
    if (!ask(m, 3, now)) return;
    y.pin = y.pin != kNoSlot ? kNoSlot : to, ++k, more = true;
  }
}

// ---- to the voices
int Instruments::part_of(const Set& x, int at, uint8_t* m) const {
  m[0] = 'M', w16(m + 2, (uint32_t)row_of(x.code));
  if (!at) return m[1] = 'B', w16(m + 4, (uint32_t)x.nregions), w16(m + 6, (uint32_t)x.nsamples), 8;
  int first = (at - 1) * kPartSamples, n = 8;
  if (first < x.nsamples) {
    const int count = x.nsamples - first < kPartSamples ? x.nsamples - first : kPartSamples;
    m[1] = 'S', w16(m + 4, (uint32_t)first), w16(m + 6, (uint32_t)count);
    for (int i = first; i < first + count; ++i, n += kSampleBytes) {
      const Smp& y = x.smp[i];
      const bool in = y.st == Smp::kReady, file = y.file_loop && y.loop_e < y.frames, reg = !file && y.reg_e != kUnset;
      w16(m + n, in ? y.slot : kNoSlot), w32(m + n + 2, in ? y.frames : 0);
      w32(m + n + 6, file ? y.loop_s : reg ? y.reg_s : kUnset), w32(m + n + 10, file ? y.loop_e : reg ? y.reg_e : kUnset);
    }
    return n;
  }
  first = (at - 1 - (x.nsamples + kPartSamples - 1) / kPartSamples) * kPartRegions;
  if (first < x.nregions) {
    const int count = x.nregions - first < kPartRegions ? x.nregions - first : kPartRegions;
    m[1] = 'R', w16(m + 4, (uint32_t)first), w16(m + 6, (uint32_t)count);
    memcpy(m + 8, x.region[first], (size_t)count * kRegionBytes);
    return 8 + count * kRegionBytes;
  }
  return m[1] = 'E', 4;
}
void Instruments::give(uint64_t now) {
  if (now < send_at || now < retry_at) return;
  for (int k = 0; k < kVoices; ++k) {
    Voice& x = v[k];
    const int s = x.on ? set_of(x.code) : -1;
    if (s < 0 || set[s].st != Set::kReady || (set[s].given | set[s].recall) >> k & 1 || !set[s].hold) continue;
    if (x.sending != s) x.sending = s, x.at = 0;
    uint8_t m[8 + kPartRegions * kRegionBytes];
    const int n = part_of(set[s], x.at, m);
    if (exb_send(x.inst, EXB_EV_MSG, 0, 0, m, n, 0) < 0) return (void)(retry_at = now + kRetryUs);
    ++x.at, send_at = now + kGapUs;
    if (m[1] == 'E') x.sending = -1, set[s].given |= 1ull << k;
    return;
  }
}

// ---- the members' contents, kept for the next time
void Instruments::keep(int s) {
  Set& x = set[s];
  if (x.at < x.nsamples) {
    for (int k = 0; k < kKeeps && x.at < x.nsamples; ++k, ++x.at) {
      uint8_t* m = x.member[x.at];
      const int h = zeros(m) ? idx->find(x.path[x.at]) : -1;
      if (h < 0 || idx->f[h].flags & card::kUnreadable) continue;
      if (!idx->hashed(h) || idx->f[h].size == ~0ull) return (void)(x.at = 0, x.keep_gen = idx->gen);   // looked for again when the index knows more
      memcpy(m, idx->f[h].sha, 32), memcpy(m + 32, &idx->f[h].size, 8), x.learned = true;
    }
    return (void)(more = true);
  }
  if (member_job > 0 || loading >= 0) return;
  x.keep = false;
  if (!x.learned || !x.has_key) return;
  text_buf[0] = 'M', text_buf[1] = kKeepVersion, w16(text_buf + 2, (uint32_t)x.nsamples);
  memcpy(text_buf + 4, x.member, (size_t)x.nsamples * kMember);
  char name[32];
  sfz_name(x.key, name);
  member_job = exb_file_write(name, text_buf, 4 + x.nsamples * kMember);
  if (member_job <= 0) member_job = 0;   // (the next load learns them again)
  x.learned = false;
}

void Instruments::step(uint64_t now, bool playing) {
  more = false;
  if (retry_at && now >= retry_at) retry_at = 0;
  if (now - checked >= kCheckUs) checked = now, voices_check();
  place_sets(now);
  read_next(now, playing);
  if (loading >= 0) {
    const int s = loading;
    const uint8_t was = set[s].st;
    const int at = set[s].at;
    switch (was) {
      case Set::kText: break;
      case Set::kTake: take(s); break;
      case Set::kMembers: members(s); break;
      case Set::kResolve: resolve(s); break;
      case Set::kLoad: heads(s), wants(s, now), settle(s); break;
      default:
        if (head_job <= 0 && member_job <= 0) loading = -1, more = true;
    }
    if (loading >= 0 && (set[s].st != was || set[s].at != at)) more = true;
  } else {
    for (int s = 0; s < kSets && loading < 0; ++s) {
      Set& x = set[s];
      if (x.st == Set::kLoad || x.st == Set::kResolve) loading = s, more = true;   // (a sample was lost)
      else if (x.st == Set::kReady && users(x.code) && (x.look >= 0 || x.gen != idx->gen)) look_again(s);
    }
  }
  for (int s = 0; s < kSets; ++s) {
    Set& x = set[s];
    if (x.st == Set::kFree) continue;
    if (x.recall && now >= retry_at) recalls(s, now);
    pins(s, now);
    if (x.st == Set::kReady && x.keep && !playing && (x.at || x.keep_gen != idx->gen)) keep(s);
    if (x.st != Set::kLeaving || x.recall || loading == s) continue;
    bool held = false;
    for (int i = 0; i < x.nsamples; ++i) {
      Smp& y = x.smp[i];
      if (y.st == Smp::kLoading) {   // its first answer comes under this place's tag: waited for
        if (y.entry == kNoSlot && now - heard < kSilentUs) held = true;
        else y.st = Smp::kMissing, --wanted;
      }
      held = held || y.pin != kNoSlot;
    }
    if (!held) x.st = Set::kFree, x.nsamples = 0, more = true;
  }
  give(now);
}
uint32_t Instruments::due(uint64_t now) const {
  if (more) return 0;
  uint64_t at = ~0ull;
  const auto by = [&](uint64_t t) { at = t < at ? t : at; };
  if (retry_at) by(retry_at);
  if (rd.st == Reader::kCard && !rd.job) by(rd.retry_at);
  if (wanted) by(heard + kSilentUs);
  for (int k = 0; k < kVoices; ++k) {
    if (!v[k].on) continue;
    by(checked + kCheckUs);
    const int s = set_of(v[k].code);
    if (s >= 0 && set[s].st == Set::kReady && set[s].hold && !((set[s].given | set[s].recall) >> k & 1)) by(send_at);
  }
  for (const Set& x : set)
    if (x.st != Set::kFree && x.hold) by(checked + kCheckUs);
  return at == ~0ull ? ~0u : at <= now ? 0 : (uint32_t)(at - now);
}

}  // namespace inst
