// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/store.cpp - a pattern as records of the mod. The runtime moves a pattern's and a track's records with the
// box's own copies, saves and reloads (exb.h, item records), so a track's steps are the track's item's (pattern item x 16
// + track, scope 5) and the pattern's seed, key and scale the pattern's (scope 4).
//
// A record is upstream's own pattern file (core/seq/pattern.cpp pack, unchanged): the pattern's with no steps, and one a
// page of 16 steps a track, so that reading or writing one is a small, bounded piece of a step and an edit writes one page.
// Page 0's says how the track is set (length, speed, poly config ...); the others repeat it and are not asked.
// A record this build cannot read, or that holds a block it does not know (a newer Sidecar's), locks the pattern: it plays
// without it and nothing of it is ever written over (upstream's rule 1042).
#include "exb.h"
#include "play.h"

extern "C" {
void* memcpy(void*, const void*, size_t);
void* memset(void*, int, size_t);
}

namespace core {
namespace store {
using namespace seq;
Stats st;

namespace {
enum { kPatternScope = 4, kTrackScope = 5 };
constexpr int kKey = 0x200;            // the pattern's record; a track's pages kKey + 0..7
constexpr int kBytes = 4096;           // the most a page packs to is 2.7 KB: 16 full steps, every block
uint8_t buf[kBytes];
Pattern tmp;                           // one record's pattern; empty between calls but for `tmp_ready`
bool tmp_ready = false;

uint32_t sum_of(const uint8_t* b) {    // the file's own checksum
  uint32_t c = (uint32_t)b[8] | (uint32_t)b[9] << 8 | (uint32_t)b[10] << 16 | (uint32_t)b[11] << 24;
  return c ? c : 1;
}
void head_copy(Track& d, const Track& s) {   // every setting of a track, none of its steps
  memcpy(&d, &s, offsetof(Track, step));
}
bool page_used(const Track& t, int pg) {
  for (int i = 0; i < kStepsPerPage; ++i)
    if (step_used(t.step[pg * kStepsPerPage + i])) return true;
  return false;
}
// The record into tmp: its length, 0 none (or locked: said in m), -2 not read from the card yet
int get(Meta& m, int scope, int item, int key) {
  int n = exb_rec_item_get(scope, item, key, buf, kBytes);
  if (n == -2) return -2;
  if (n <= 0) return 0;
  tmp_ready = false;
  if (n > kBytes || !unpack(tmp, 0, buf, n) || tmp.nkeep || unpack_unkept()) {
    if (!m.locked) {
      ++st.locked;
      log("play: a record of pattern item %d %s: not editable", m.item, n <= kBytes && unpack_error() == kUnpackDamaged ? "is damaged" : "is a newer Sidecar's");
    }
    m.locked = true;
    return 0;
  }
  return n;
}
void tmp_empty() {
  if (!tmp_ready) clear(tmp, 0), track_init(tmp.t[0], -1), tmp_ready = true;   // (a zeroed track's settings are not its defaults: a key saved with them read as a newer Sidecar's)
}
// what: the record's bytes in buf, n long (0: it goes)
bool put(int scope, int item, int key, int n, uint32_t* sum) {
  if (exb_rec_item_put(scope, item, key, buf, n)) return ++st.fails, false;
  *sum = n ? sum_of(buf) : 0;
  ++st.saves;
  return true;
}
}  // namespace

void begin(Pattern& p, Meta& m, Pos& at, int index, int item) {
  clear(p, index);
  memset(&m, 0, sizeof m);
  m.item = item;
  at = {-1, 0};
}

bool load(Pattern& p, Meta& m, Pos& at) {
  if (m.item < 0) return m.ready = true;                     // no name, no records: empty
  if (at.track < 0) {
    int n = get(m, kPatternScope, m.item, kKey);
    if (n == -2) return false;
    if (n) {
      p.seed = tmp.seed, p.seed_fixed = tmp.seed_fixed, p.key = tmp.key, p.scale = tmp.scale, p.qnt = tmp.qnt;
      m.head = sum_of(buf);
    }
    ++st.loads;
    at = {0, 0};
    return false;
  }
  int r = at.track, pg = at.page, n = get(m, kTrackScope, m.item * 16 + r, kKey + pg);
  if (n == -2) return false;
  Track* s = n ? track_of(tmp, r, false) : nullptr;
  if (s) {
    Track* t = track_of(p, r, pg == 0);
    if (!t && pg == 0) {                                     // a fifth track: its records stay as they are
      ++st.dropped;
      log("play: pattern item %d: track %d not read, the pattern's %d slots are taken", m.item, r + 1, kTracks);
    }
    if (t) {
      if (pg == 0) head_copy(*t, *s);
      memcpy(&t->step[pg * kStepsPerPage], &s->step[pg * kStepsPerPage], kStepsPerPage * sizeof(Step));
      m.page[r][pg] = sum_of(buf);
    } else {
      s = nullptr;
    }
  }
  if (pg == 0 && !s) at.page = kMaxPages;                    // no page 0: the track holds nothing
  else ++at.page;
  if (at.page >= kMaxPages) at = {r + 1, 0};
  if (at.track < kRytmTracks) return false;
  return m.ready = true;
}

// What page pg of a track packs to, in buf: its length, 0 none
int pack_page(const Track& t, int pg) {
  tmp_empty();
  Track& d = tmp.t[0];
  head_copy(d, t);
  memcpy(&d.step[pg * kStepsPerPage], &t.step[pg * kStepsPerPage], kStepsPerPage * sizeof(Step));
  int n = pack(tmp, buf, kBytes);
  memset(&d.step[pg * kStepsPerPage], 0, kStepsPerPage * sizeof(Step));
  track_init(d, -1);
  if (!n) ++st.fails;
  return n;
}

bool get_track(Track& t, int item, int r) {
  Meta m;
  memset(&m, 0, sizeof m);
  m.item = item;
  track_init(t, r);
  for (int pg = 0; pg < kMaxPages; ++pg) {
    int n = get(m, kTrackScope, item * 16 + r, kKey + pg);
    if (n == -2 || m.locked) return false;
    const Track* s = n ? track_of(tmp, r, false) : nullptr;
    if (!s && pg == 0) return true;                          // no page 0: the track holds nothing
    if (!s) continue;
    if (pg == 0) head_copy(t, *s);
    memcpy(&t.step[pg * kStepsPerPage], &s->step[pg * kStepsPerPage], kStepsPerPage * sizeof(Step));
  }
  return true;
}

bool put_track(const Track* t, int item, int r) {
  Meta m;
  bool there[kMaxPages];
  memset(&m, 0, sizeof m);
  m.item = item;
  for (int pg = 0; pg < kMaxPages; ++pg) {
    int n = get(m, kTrackScope, item * 16 + r, kKey + pg);
    if (n == -2 || m.locked) return false;
    there[pg] = n > 0;
  }
  for (int pg = 0; pg < kMaxPages; ++pg) {
    bool want = t && (pg == 0 ? t->on || used_steps(*t) || there[0] : page_used(*t, pg));
    uint32_t sum;
    if (!want && !there[pg]) continue;
    int n = want ? pack_page(*t, pg) : 0;
    if ((want && !n) || !put(kTrackScope, item * 16 + r, kKey + pg, n, &sum)) return false;
  }
  return true;
}

bool save(const Pattern& p, Meta& m, Pos& at) {
  if (m.item < 0) return true;
  if (m.locked) return ++st.locked, true;
  if (at.track < 0) {
    tmp_empty();
    tmp.seed = p.seed, tmp.seed_fixed = p.seed_fixed, tmp.key = p.key, tmp.scale = p.scale, tmp.qnt = p.qnt;
    // (pack writes a key alone only for a track whose random notes weigh it: one such track says so)
    if (p.key) tmp.t[0].rytm = 0, tmp.t[0].rnd_mode = kRndTrack, tmp.t[0].rnd_wght = kWRoot;
    bool any = p.seed || p.seed_fixed || p.key || p.scale || p.qnt;
    int n = any ? pack(tmp, buf, kBytes) : 0;
    tmp.seed = 0, tmp.seed_fixed = 0, tmp.key = tmp.scale = tmp.qnt = 0;
    track_init(tmp.t[0], -1);
    if (n ? sum_of(buf) != m.head : m.head != 0)
      if (!put(kPatternScope, m.item, kKey, n, &m.head)) return false;
    at = {0, 0};
    return false;
  }
  int r = at.track;
  const Track* t = track_of(p, r);
  for (; at.page < kMaxPages; ++at.page) {                   // to the next page to write
    int pg = at.page;
    uint32_t& sum = m.page[r][pg];
    bool want = t && (pg == 0 ? t->on || used_steps(*t) || sum : page_used(*t, pg));
    if (!want && !sum) continue;
    int n = 0;
    if (want) {
      n = pack_page(*t, pg);
      if (!n || sum_of(buf) == sum) continue;
    }
    if (!put(kTrackScope, m.item * 16 + r, kKey + pg, n, &sum)) return false;
    ++at.page;
    break;                                                   // one a call
  }
  if (at.page >= kMaxPages) at = {r + 1, 0};
  return at.track >= kRytmTracks;
}

}  // namespace store
}  // namespace core
