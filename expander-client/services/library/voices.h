// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/voices.h - the library's side of the sample machines (port plan WP5.1; D6, Q37, D13): a voice says
// which row of the SAMPLES list it has and which pool slot it plays, this asks expander-core's BOX POOL to load, pin and
// unpin, and tells the voice the row's slot. The messages are at the top of library_svc.cpp. One instance serves the
// voices of every track, which are in the tracks' requests.
//
// What it replaces of sidecar-firmware ace19d7: DSP SAMPLE's side of the pool RAM (core/pool/sample_ram_pool.cpp want,
// pin, unpin; core/voices.cpp prepare_stream's want and trigger_stream's pin). Upstream's rules kept: a sample is loaded
// when a voice first has it (nothing up front), and the one a voice plays is pinned until that voice plays another or
// leaves the machine. One more: the row a voice has selected is pinned too, so its next trig finds it.
#pragma once
#include <string.h>

#include "exb.h"
#include "pools.h"
#include "requests.h"
#include "sample_rows.h"

namespace voices {

using namespace rows;
constexpr int kVoices = 64;           // four sample machines on each of the twelve tracks, and room
constexpr int kParts = 32;            // a track's machines, at most
constexpr uint16_t kNoEntry = 0x3FFF, kNews = 0x3FFF;
constexpr int kChanged = 8;            // files whose news the pool has not taken yet
constexpr uint32_t kRetryUs = 2000;   // a full queue: tried again
constexpr uint32_t kCheckUs = 1000000;   // whether the voices are still there: another request's grant brings no event
constexpr uint32_t kStart = 65536;       // frames loaded first of a longer sample: a voice plays from it, and on from the card
enum : uint8_t { kNone, kLoading, kPart, kReady };   // kPart: its start is in, the whole asked for
enum { WANT = 1, PIN = 2, UNPIN = 3, FORGET = 4, TOUCH = 5, STATS = 6, CHANGED = 7, STATE = 0x41, STATS_IS = 0x46 };   // BOX POOL's

// A row as the machines count them (sample_rows.h) and as the lists do
inline int code_of(int row) { return pools::code((row - 1) / 127, (row - 1) % 127 + 1); }
inline int row_of(int code) { return pools::row_of(code) ? pools::bank_of(code) * 127 + pools::row_of(code) : 0; }

struct Row {
  uint32_t frames, length;            // held, and the file's
  uint16_t entry, slot;               // the pool's
  uint64_t asked;                     // the voices told of it, a bit each
  uint8_t st;
  bool due;                           // a WANT the pool has not taken yet
  bool odd;                           // GRANULAR's voices were told what it is (they know the template themselves)
};
struct Voice {
  uint16_t inst;
  uint16_t sel;                       // the row it has
  uint16_t play;                      // the slot it plays
  uint16_t pin_sel, pin_play;         // the slots the pool holds for it
  uint8_t req;                        // its track
  bool on, from;                      // from: it reads the box pool (exb_pool_from)
};
struct Ram {   // BOX POOL's figures, budget 0 until it has told them
  uint32_t budget_kb, used_kb, ready;
};
struct Voices {
  pools::Pools* list;
  Row row[kRows + 1];
  Voice v[kVoices];
  int pool;                           // BOX POOL's control instance, -1 not there
  Ram ram;                 // what it said of its room
  bool retry, old;                    // old: the voices have heard that it is new
  uint64_t checked;                   // when the voices were last looked for
  char other[kChanged][pools::kPath]; // the paths of those
  int others;
  uint64_t silent;                    // frames the voices were silent because the card was late, since this instance started

  void send(const uint8_t* d, int n, bool* ok) {
    if (pool < 0 || exb_send(pool, EXB_EV_MSG, 0, 0, d, n, 0) < 0) *ok = false, retry = retry || pool >= 0;
  }
  bool ask14(int op, uint32_t x) {
    uint8_t m[3] = {(uint8_t)op};
    bool ok = true;
    put14(m + 1, x);
    send(m, 3, &ok);
    return ok;
  }
  const char* file(int r) const {   // the row's file, null for none
    if (r < 1 || r > kRows) return nullptr;
    const pools::Entry& e = list->e[pools::kSamples][code_of(r)];
    return e.type == pools::kSample ? e.path : nullptr;
  }
  // what a row is, for GRANULAR: 0 a file, 1..10 a live source, 11 PAD, 12 BELLS, 13 nothing
  uint8_t kind(int r) const {
    const pools::Entry& e = list->e[pools::kSamples][code_of(r)];
    return e.type == pools::kSample ? 0 : e.type == pools::kInput ? 1 + e.id : e.type == pools::kBuiltin ? 11 + e.id : 13;
  }
  void tell_kind(int k, int r) {
    const uint8_t what = kind(r), known = r > 7 * 127 && r <= 7 * 127 + 12 ? (uint8_t)(r - 7 * 127) : 0;
    if (what == known && !row[r].odd) return;
    row[r].odd = true;
    uint8_t m[5] = {'G', 'K'};
    put14(m + 2, (uint32_t)r), m[4] = what;
    exb_send(v[k].inst, EXB_EV_MSG, 0, 0, m, sizeof m, 0);
  }
  // the voices whose machine has the row
  int users(int code) const {
    int n = 0;
    const int r = row_of(code);
    for (int k = 0; r && k < kVoices; ++k) n += v[k].on && v[k].sel == r;
    return n;
  }
  // a WANT for a whole sample, or for its first `frames`: its length. The file's hash (null not known) goes with it, so that one content is loaded once
  static constexpr int kWantBytes = 14 + 37 + pools::kPath;
  static int want_msg(uint8_t m[kWantBytes], uint32_t tag, const char* path, uint64_t size, const uint8_t* sha,
                      uint32_t frames = 0) {
    int n = 14;
    memset(m, 0, 14 + 37);
    m[0] = WANT, put14(m + 1, tag);
    m[3] = sha ? 2 : 0, put5(m + 4, (uint32_t)size), put5(m + 9, frames);
    if (sha) {
      for (int k = 0; k < 256; ++k) m[n + k / 7] |= (uint8_t)((sha[k / 8] >> (k % 8) & 1) << (k % 7));
      n += 37;
    }
    memcpy(m + n, path, strlen(path));
    return n + (int)strlen(path);
  }
  void want(int r) {
    Row& w = row[r];
    const char* path = file(r);
    if (!path) return;
    const int h = list->idx->find(path);   // (what the card has there: the row may still name what it was)
    const uint64_t size = h < 0 || list->idx->f[h].size == ~0ull ? 0 : list->idx->f[h].size;
    uint8_t m[kWantBytes];
    bool ok = true;
    send(m, want_msg(m, (uint32_t)r, path, size, h >= 0 && list->idx->hashed(h) ? list->idx->f[h].sha : nullptr, w.st < kPart ? kStart : 0), &ok);   // the tag: the row
    w.due = !ok;
    if (w.st == kNone) w.st = kLoading;
  }
  void tell(int k, int r) {
    uint8_t m[17] = {'S', 'S'};
    const Row& w = row[r];
    const bool in = w.st >= kPart;
    put14(m + 2, (uint32_t)r);
    put14(m + 4, in ? w.slot : kNoSlot);
    put5(m + 6, in ? w.frames : 0), put5(m + 11, in ? w.length : 0), m[16] = w.st == kReady;
    exb_send(v[k].inst, EXB_EV_MSG, 0, 0, m, sizeof m, 0);
  }
  void tell_all(int r) {
    for (int k = 0; k < kVoices; ++k)
      if (v[k].on && row[r].asked >> k & 1) tell(k, r);
  }
  // one of a voice's two pins moved to `to`: the pool counts them, so two voices may hold one slot
  void move_pin(uint16_t* pin, uint16_t to) {
    if (*pin == to) return;
    if (*pin != kNoSlot && pool >= 0) {
      if (!ask14(UNPIN, *pin)) return;
    }
    *pin = kNoSlot;
    if (to != kNoSlot && ask14(PIN, to)) *pin = to;
  }
  void pins(int k) {
    Voice& x = v[k];
    const Row& w = row[x.sel];
    move_pin(&x.pin_play, x.on && x.play < EXB_POOL_SLOTS ? x.play : kNoSlot);   // (past them: the sample editor's, sedit_live.h)
    move_pin(&x.pin_sel, x.on && x.sel && w.st >= kPart ? w.slot : kNoSlot);
  }
  void all_pins() {
    for (int k = 0; k < kVoices; ++k) pins(k);
  }

  // Whether a track's request has the instance. Its place there says nothing: the box asks with the machine picked last in
  // front, and the others keep their instances in other places.
  static bool on_track(int track, int inst) {
    for (int p = 0, first, count; p < kParts; ++p)
      if (exb_part(track, p, &first, &count) == 0 && inst >= first && inst < first + count) return true;
    return false;
  }
  static int track_of(int inst) {     // -1: on none
    for (int t = 0; t < req::kTracks; ++t)
      if (on_track(t, inst)) return t;
    return -1;
  }
  int voice(uint16_t inst) {
    int fr = -1;
    for (int k = 0; k < kVoices; ++k) {
      if (v[k].on && v[k].inst == inst) return k;
      if (!v[k].on && v[k].pin_sel == kNoSlot && v[k].pin_play == kNoSlot && fr < 0) fr = k;
    }
    const int t = fr < 0 ? -1 : track_of(inst);
    if (t < 0) return -1;
    v[fr] = Voice{inst, 0, kNoSlot, kNoSlot, kNoSlot, (uint8_t)t, true, false};
    for (Row& w : row) w.asked &= ~(1ull << fr);
    return fr;
  }
  // a voice no longer in its track's request is gone, and its pins with it
  void voices_check() {
    for (int k = 0; k < kVoices; ++k)
      if (v[k].on && !on_track(v[k].req, v[k].inst)) v[k].on = false, v[k].play = kNoSlot, pins(k);
  }
  void hello() {
    static const uint8_t m[2] = {'S', 'N'};
    for (int t = 0; t < req::kTracks; ++t)
      for (int p = 0, first, count; p < kParts; ++p)
        if (exb_part(t, p, &first, &count) == 0)
          for (int i = 0; i < count; ++i) exb_send(first + i, EXB_EV_MSG, 0, 0, m, sizeof m, 0);
  }
  // BOX POOL there, gone, or made again (its handle may be the same): the rows in use asked for once more, and its
  // answers set right whatever changed
  void pool_check() {
    struct exb_open o;
    int now = -1;
    for (int i = 0; now < 0 && exb_open(i, &o) == 0; ++i)
      if (o.part == EXB_OPEN_CONTROL && !memcmp(o.name, "BOX POOL", 9) &&
          (o.kinds & (EXB_OPEN_READ | EXB_OPEN_BYTES)) == (EXB_OPEN_READ | EXB_OPEN_BYTES)) now = o.first;
    if (now != pool) {
      pool = now;
      for (Voice& x : v) {
        x.pin_sel = x.pin_play = kNoSlot;
        if (x.play < EXB_POOL_SLOTS) x.play = kNoSlot;   // (the sample editor's slots are not BOX POOL's)
      }
      for (int r = 1; r <= kRows; ++r)
        if (row[r].st != kNone) drop(r);
    }
    for (int k = 0; k < kVoices; ++k) v[k].from = false;
    if (pool < 0) return;
    if (!ram.budget_kb) pool_stats();
    for (int k = 0; k < kVoices; ++k)
      if (v[k].on) reads(k), want(v[k].sel);
  }
  void reads(int k) {
    if (!v[k].from && pool >= 0) v[k].from = exb_pool_from(v[k].inst, pool) == 0;
  }
  // the row's sample is no longer where it was
  void drop(int r) {
    Row& w = row[r];
    const bool was = w.st >= kPart;
    w.st = kNone, w.entry = kNoEntry, w.slot = kNoSlot, w.frames = w.length = 0, w.due = false;
    if (was) tell_all(r);
    for (int k = 0; k < kVoices; ++k)
      if (v[k].on && v[k].sel == r) pins(k);
  }

  void pool_stats() {
    const uint8_t m = STATS;
    if (pool >= 0) exb_send(pool, EXB_EV_MSG, 0, 0, &m, 1, 0);
  }
  void from_pool(const uint8_t* d, uint32_t n) {
    if (n >= 46 && d[0] == STATS_IS) ram = {get5(d + 1), get5(d + 6), get5(d + 16)};
    if (n < 26 || d[0] != STATE) return;
    const uint32_t tag = get14(d + 1), entry = get14(d + 3), slot = get14(d + 5), frames = get5(d + 9), length = get5(d + 14);
    const int st = d[7] == 2 ? (d[8] & 1 ? kReady : kPart) : d[7] == 1 ? kLoading : kNone;
    if (tag != kNews) {   // a WANT's answer
      if (tag < 1 || tag > (uint32_t)kRows || !file((int)tag)) return;
      told((int)tag, d);
      state((int)tag, entry, st, slot, frames, length);
      return;
    }
    if (entry == kNoEntry) return;
    if (d[7] == 3 && !(d[8] & 4)) ask14(FORGET, entry);   // a file it could not read, which it would not try again: it may come
    bool went = false;
    for (int r = 1; r <= kRows; ++r)   // (two rows may name one content: one entry)
      if (row[r].st != kNone && row[r].entry == entry) told(r, d), state(r, entry, st, slot, frames, length), went = went || !d[7];
    for (int r = 1; went && r <= kRows; ++r)   // its file is another now: what a voice has selected is loaded again
      if (row[r].st == kNone && selected(r)) want(r);
  }
  void told(int r, const uint8_t* d) {   // what the pool found in the row's file
    if (d[7] == 2) list->info(pools::kSamples, code_of(r), get5(d + 14), get5(d + 19), d[25]);
  }
  void state(int r, uint32_t entry, int st, uint32_t slot, uint32_t frames, uint32_t length) {
    Row& w = row[r];
    if (st >= kPart && w.st == st && w.slot == slot && w.frames == frames) {   // (kPart: the whole is on its way, or has no room)
      w.entry = (uint16_t)entry;
      return;
    }
    if (w.st == kReady) drop(r);
    if (st < kPart) {
      if (st == kNone) drop(r);   // failed or gone: the next W asks again
      else if (w.st < kPart) w.st = kLoading, w.entry = (uint16_t)entry;
      return;
    }
    w.st = (uint8_t)st, w.entry = (uint16_t)entry, w.slot = (uint16_t)slot, w.frames = frames, w.length = length;
    for (int k = 0; k < kVoices; ++k)   // pinned before a voice hears of it
      if (v[k].on && v[k].sel == r) pins(k);
    tell_all(r);
    if (st == kPart) want(r);
  }

  bool selected(int r) const {
    for (const Voice& x : v)
      if (x.on && x.sel == r) return true;
    return false;
  }
  void moved(int code) {   // the list has another entry in this row
    const int r = row_of(code);
    if (!r) return;
    drop(r);
    for (int k = 0; k < kVoices; ++k)
      if (v[k].on && row[r].asked >> k & 1) tell_kind(k, r);
    if (selected(r)) want(r);
  }
  void refound(int code) {   // its file is there again, or under another name: loaded unless its samples are here
    const int r = row_of(code);
    if (r && row[r].st == kNone && selected(r)) want(r);
  }
  // Another file is at the path: the pool lets go of what it loaded from it and says so, to every user of it
  void replaced(const char* path) {
    if (pool < 0) return;
    if (others == kChanged) memmove(other[0], other[1], sizeof other - sizeof other[0]), --others;
    txt::copy(other[others++], sizeof other[0], path);
    tell_replaced();
  }
  void tell_replaced() {
    while (others) {
      uint8_t m[1 + pools::kPath] = {CHANGED};
      const size_t n = strlen(other[0]);
      bool ok = true;
      memcpy(m + 1, other[0], n);
      send(m, 1 + (int)n, &ok);
      if (!ok) return;
      memmove(other[0], other[1], sizeof other - sizeof other[0]), --others;
    }
  }
  void files_came() {   // the rows in use whose file was not there: asked for again
    for (int r = 1; r <= kRows; ++r)
      if (row[r].st == kNone && file(r) && selected(r)) want(r);
  }
  void selected(int k, int r) {
    if (r > kRows) return;
    v[k].sel = (uint16_t)r;
    pins(k);
    Row& w = row[r];
    if (r) w.asked |= 1ull << k, tell_kind(k, r), list->seen(pools::kSamples, code_of(r), exb_now());
    if (w.st >= kPart) ask14(TOUCH, w.entry);
    tell(k, r);
    if (w.st == kNone || w.st == kPart) want(r);   // (kPart: there was no room for the whole, perhaps there is now)
  }
  txt::Out& late_card(txt::Out* o) const {
    return o->num((uint32_t)(silent / 48)).raw(" ms of silence from a late card");
  }
  // a voice's or the pool's; false: neither
  bool msg(uint16_t who, const uint8_t* d, uint32_t n) {
    if (who == pool) return from_pool(d, n), true;
    if (who == kFromMod) return false;
    if (n == 8 && d[0] == 'J' && d[1] == 'K') {
      uint8_t m[10] = {'J', 'K'};
      put14(m + 2, who);
      memcpy(m + 4, d + 2, 6);
      if (exb_tell(m, sizeof m) == 0) exb_send(who, EXB_EV_MSG, 0, 0, d, 8, 0);
      return true;
    }
    if (n == 7 && d[0] == 'S' && d[1] == 'G') {
      char line[80];
      txt::Out o(line, sizeof line);
      silent += get5(d + 2);
      exb_log(late_card(&o.raw("samples: ")).b);
      return true;
    }
    if (n < 4 || d[0] != 'S' || (d[1] != 'W' && d[1] != 'P')) return false;
    const int x = (int)get14(d + 2), k = voice(who);
    if (k < 0) return true;
    reads(k);
    if (d[1] == 'W') selected(k, x);
    else v[k].play = (uint16_t)x, pins(k), plays(k);
    return true;
  }
  void plays(int k) {   // the used set: a row counts when a voice has it (selected()) and when it plays it
    const int r = v[k].sel;
    if (r && v[k].play != kNoSlot && row[r].slot == v[k].play) list->seen(pools::kSamples, code_of(r), exb_now());
  }
  void lists_in() {   // the project's lists are read: what the voices have meanwhile counts too
    for (const Voice& x : v)
      if (x.on && x.sel) list->seen(pools::kSamples, code_of(x.sel), exb_now());
  }
  void start() {   // the instance's first step, before what its voices are told
    if (!old) old = true, hello();
  }
  void wake() {
    retry = false;
    tell_replaced();
    for (int r = 1; r <= kRows; ++r)
      if (row[r].due) want(r);
    all_pins();
  }
  uint32_t end() {   // of a step: microseconds until the next, with a wake() if `retry`, ~0u none
    if (exb_now() - checked >= kCheckUs) checked = exb_now(), voices_check();
    if (retry) return kRetryUs;
    for (const Voice& x : v)
      if (x.on) return kCheckUs;
    return ~0u;
  }
  void init(pools::Pools* lists) {
    memset(this, 0, sizeof *this);
    list = lists;
    for (Row& w : row) w.entry = kNoEntry, w.slot = kNoSlot;
    for (Voice& k : v) k.play = k.pin_sel = k.pin_play = kNoSlot;
    pool = -1;
  }
};

}  // namespace voices
