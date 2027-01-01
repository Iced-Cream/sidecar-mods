// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/old_lists.cpp - see old_lists.h.
#include "old_lists.h"

#include "instruments.h"

namespace old {

using pools::Entry;

namespace {
constexpr uint64_t kAgainUs = 50000;
constexpr int kTries = 40;
const char* const kFormats[] = {"samplepool", "wtpool", "instpool"};
const char* const kFiles[] = {"samples.pool.txt", "wavetables.pool.txt", "instruments.pool.txt"};
const char* const kNames[] = {"SAMPLES", "WAVETABLES", "INSTRUMENTS"};
const char* const kNewer = "0.5.3's list was made by a newer Sidecar. Not loaded, not changed.";
const char* const kDamaged = "0.5.3's list cannot be read. Not loaded, not changed.";
static_assert(kMembers == inst::kSamples && kMember == inst::kMember, "a member is kept as instruments.h does");
void trim(char* s) {
  size_t n = strlen(s);
  while (n && s[n - 1] == ' ') s[--n] = 0;
}
}  // namespace

void Lists::init(pools::Pools* lists, const int* adopt_job) {
  memset(static_cast<void*>(this), 0, sizeof *this);
  l = lists, adopt = adopt_job;
}
void Lists::stop() {
  if (job > 0) exb_job_cancel(job);            // (the memory is this instance's again)
  if (keep_job > 0) exb_job_cancel(keep_job);
  st = kIdle, job = keep_job = 0;
}
bool Lists::start() {
  struct exb_project p;
  stop();
  if (!(wants(0) || wants(1) || wants(2)) || exb_project(&p)) return false;
  txt::copy(name, sizeof name, p.name), trim(name);
  key[0] = several[0] = 0, found = taken = left_out = 0, asked = false;
  return st = kWait, true;
}
bool Lists::start(const char* k) {
  if (busy() || !is_key(k) || !(wants(0) || wants(1) || wants(2))) return false;
  taken = left_out = 0, asked = true;
  txt::copy(key, sizeof key, k);
  l->old_wait();
  return st = kWait, true;
}
void Lists::open(int s, int i) {
  st = (uint8_t)s, list = i, job = 0, tries = 0, retry_at = 0;
  prev = eof = parsing = false, first = true, pos = 0, at = len = 0;
  inst = -1, members = 0;
  text.start(i);
}
void Lists::read(uint64_t now) {
  if (now < retry_at) return;
  char p[80] = "shared/rytm/projects.txt";
  if (st != kIndex) {
    txt::Out o(p, sizeof p);
    o.raw("shared/rytm/projects/").raw(key);
    if (st != kFolder) o.ch('/').raw(st == kUsed ? "pool-used.txt" : kFiles[list]);
    if (prev) o.raw(".prev");                  // (0.5.3 was cut between its two renames)
  }
  job = st == kFolder ? exb_file_list(p, 0, &entry, 1) : exb_file_read(p, pos, buf, kPiece);
  if (job > 0) return;
  job = 0, retry_at = now + kAgainUs;          // (too many jobs)
  if (++tries >= kTries) refuse(kDamaged);
}
bool Lists::done(const struct exb_event& e) {
  if (keep_job > 0 && e.a == (uint32_t)keep_job) return keep_job = 0, true;   // (not kept: they are learned again)
  if (job <= 0 || e.a != (uint32_t)job) return false;
  job = 0;
  if (st == kFolder) {
    if (e.b != EXB_DONE_ABSENT) return open(kFile, 0), true;
    if (asked) {
      char t[80];
      txt::Out o(t, sizeof t);
      exb_log(o.raw("pools: no lists of 0.5.3 are under ").raw(key).b);
    }
    end();
  } else if (e.b == EXB_DONE_ABSENT && !pos) {
    if (st != kIndex && !prev) prev = true;
    else next();
  } else if (e.b) {
    refuse(kDamaged);
  } else {
    len = (int)e.n, at = 0, eof = len < kPiece, parsing = true;
    if (first && st == kFile) {                // there is one: what it does not name is empty
      Entry none;
      memset(&none, 0, sizeof none);
      for (int c = 0; c < pools::kCodes; ++c)
        if (pools::row_of(c)) l->old_row(list, c, none);
    }
  }
  return true;
}
// This file is over, or not there
void Lists::next() {
  if (st == kIndex) {
    if (found > 1) {
      char t[159];
      txt::Out o(t, sizeof t);
      exb_log(o.raw("pools: several 0.5.3 projects are named ").raw(name).raw(" (").raw(several).raw("): pool=import:<key> takes one").b);
      return end();
    }
    if (!found) key_of_name(name, key);
    return open(kFolder, 0);
  }
  if (st == kFile && list + 1 < pools::kLists) return open(kFile, list + 1);
  if (st == kFile && taken) return open(kUsed, 0);
  end();
}
void Lists::refuse(const char* why) {
  if (st == kFile) l->old_refused(list, why);
  char t[159];
  txt::Out o(t, sizeof t);
  if (st == kFile) exb_log(o.raw("pools: ").raw(kNames[list]).raw(" (").raw(key).raw("): ").raw(why).b);
  parsing = false, inst = -1;
  next();
}
void Lists::end() {
  st = kIdle;
  if (taken) {
    char t[159];
    txt::Out o(t, sizeof t);
    o.raw("pools: taken over from 0.5.3 (").raw(key).ch(')');
    for (int i = 0; i < pools::kLists; ++i)
      if (taken >> i & 1) o.raw(i && taken & ((1 << i) - 1) ? ", " : ": ").raw(kNames[i]).ch(' ').num((uint32_t)l->count(i));
    if (left_out) o.raw("; left out: ").num((uint32_t)left_out).raw(" rows with too long a path");
    exb_log(t);
  }
  l->old_done();
}
void Lists::keep() {   // an instrument's samples have all come
  const int c = inst;
  inst = -1;
  if (c < 0) return;
  l->old_members(c, members);
  if (!has_key || !members || members > kMembers) return;
  member[0] = 'M', member[1] = inst::kKeepVersion, member[2] = (uint8_t)members, member[3] = (uint8_t)(members >> 8);
  char p[32];
  inst::sfz_name(sfz, p);
  keep_job = exb_file_write(p, member, 4 + members * kMember);
  if (keep_job < 0) keep_job = 0;
}
void Lists::row(const Line& o) {
  if (o.member) {
    if (inst >= 0 && members < kMembers) {
      uint8_t* m = member + 4 + members * kMember;
      memset(m, 0, kMember);
      if (o.has_sha) memcpy(m, o.sha, 32), memcpy(m + 32, &o.size, 8);
    }
    ++members;
    return;
  }
  Entry e;
  memset(&e, 0, sizeof e);
  e.type = o.type, e.id = o.id, e.ch = o.ch, e.frames = o.frames, e.rate = o.rate, e.size = o.size, e.has_sha = o.has_sha;
  if (o.has_sha) memcpy(e.sha, o.sha, 32);
  if (pools::has_file(e)) {
    const size_t n = strlen(o.hint);
    if (n + 7 >= sizeof e.path) return (void)++left_out;
    memcpy(e.path, "/shared", 7), memcpy(e.path + 7, o.hint, n + 1);   // 0.5.3's folders are in the shared one (D10)
  }
  txt::copy(e.name, sizeof e.name, o.name);
  if (!l->old_row(list, o.code, e)) return (void)++left_out;
  if (o.type != pools::kInstrument) return;
  inst = o.code, members = 0, has_key = o.has_sha;
  if (has_key) memcpy(sfz, o.sha, 32);
}
void Lists::line(const char* s) {
  if (st == kIndex) {
    char k[kKey], n[kKey];
    if (!project(s, k, n) || txt::same(k, "@000")) return;
    trim(n);
    if (!txt::same(n, name)) return;
    txt::copy(key, sizeof key, k);
    txt::Out o(several + strlen(several), (int)(sizeof several - strlen(several)));
    if (found++) o.raw(", ");
    o.raw(k);
    return;
  }
  if (first) {
    first = false;
    const char* why = header(s, st == kUsed ? "poolused" : kFormats[list]);
    if (why) refuse(txt::starts(why, "made") ? kNewer : kDamaged);
    return;
  }
  if (st == kUsed) {
    int i, c;
    uint32_t n;
    const int r = used(s, &i, &c, &n);
    if (r < 0) return refuse(kDamaged);
    if (r == 1 && taken >> i & 1) l->old_used(i, c, n);
    if (r > 1 && taken >> i & 1) l->set_ram(i, r == 3 ? -1 : c, true);
    return;
  }
  Line o;
  const int r = text.read(s, &o);
  if (r < 0) return refuse(kDamaged);
  if (!r) return;
  row(o);
}
void Lists::step(uint64_t now) {
  if (st == kIdle || job > 0 || keep_job > 0) return;
  if (st == kWait) {
    if (*adopt > 0) return;
    if (key[0]) open(kFolder, 0);
    else open(kIndex, 0);
  }
  if (st == kFile && !wants(list)) return next();
  if (!parsing) return read(now);
  for (int k = 0; k < kLines && parsing && at < len; ++k) {
    char* s = buf + at;
    if (inst >= 0 && *s != ' ' && *s != '#' && *s != '\r' && *s != '\n') return keep();   // its samples are over; this line later
    int n = 0;
    bool odd = false;                          // a character no list has
    for (; at + n < len && s[n] != '\n'; ++n) {
      const bool last = at + n + 1 == len || s[n + 1] == '\n';
      odd |= (uint8_t)s[n] < 0x20 && s[n] != '\t' && !(s[n] == '\r' && last);
    }
    const bool whole = at + n < len;
    if (!whole && !eof) {
      if (!at) return refuse(kDamaged);        // (a line of 32 KB)
      return pos += (uint32_t)at, parsing = false, void();
    }
    at += n + whole;
    if (n && s[n - 1] == '\r') --n;
    s[n] = 0;
    if (odd || n >= (st == kUsed ? kUsedLine : kLine)) {
      if (st != kIndex) return refuse(kDamaged);
    } else line(s);
  }
  if (!parsing || at < len) return;
  if (!eof) return pos += (uint32_t)at, parsing = false, void();
  if (inst >= 0) return keep();
  if (first && st != kIndex) return refuse(kDamaged);
  if (st == kFile) taken |= 1 << list, l->old_taken(list);
  next();
}
uint32_t Lists::due(uint64_t now) const {
  if (st == kIdle || job > 0 || keep_job > 0 || (st == kWait && *adopt > 0)) return ~0u;
  return now < retry_at ? (uint32_t)(retry_at - now) : 0;
}
}  // namespace old
