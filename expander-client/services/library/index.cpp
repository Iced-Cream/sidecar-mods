// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/index.cpp - see index.h. A shard's file: 'L' 'I', version, files, then a file's sha256, size u64, time u32,
// flags, its path's length and the path, little endian; only files with a hash are in it.
#include "index.h"

#include <string.h>

namespace card {
namespace {
constexpr uint8_t kVersion = 1;
constexpr int kBite = 8;               // entries or files a step takes in
constexpr int kLook = 128;             // files a step looks at
constexpr uint64_t kSettle = 1000000;  // after the last file that came
constexpr uint64_t kBroken = 10000000; // after a walk the card failed
constexpr uint64_t kWriteAfter = 5000000, kAgain = 100000;
constexpr uint32_t kSave = 0x100;      // card_job's kind is in `shard`: a save has this added

uint32_t head_of(uint32_t k) { return k & (kFiles - 1); }
uint32_t sha_key(const uint8_t* s) { return (uint32_t)(s[0] | s[1] << 8 | s[2] << 16) & (kFiles - 1); }
bool wanted_type(const char* name) {
  return txt::ends_nocase(name, ".wav") || txt::ends_nocase(name, ".aif") || txt::ends_nocase(name, ".aiff") ||
         txt::ends_nocase(name, ".sfz") || txt::ends_nocase(name, ".elmulti");
}
bool join(char out[kPath], const char* a, const char* b) {
  const size_t n = strlen(a), k = strlen(b);
  if (n + 1 + k >= (size_t)kPath) return false;
  memcpy(out, a, n), out[n] = '/', memcpy(out + n + 1, b, k + 1);
  return true;
}
void shard_name(int k, char out[12]) {
  memcpy(out, "library/000", 12);
  out[8] = (char)('0' + k / 100), out[9] = (char)('0' + k / 10 % 10), out[10] = (char)('0' + k % 10);
}
int shared(const char* a, const char* b) {   // the leading folders two paths share (upstream's)
  int n = 0;
  for (; *a && *b && (*a | 32) == (*b | 32); ++a, ++b) n += *a == '/';
  return n;
}
bool same_folder(const char* a, const char* b) {
  const char *x = txt::last(a, '/'), *y = txt::last(b, '/');
  if (!x || !y || x - a != y - b) return false;
  for (; a < x; ++a, ++b)
    if (txt::lower((uint8_t)*a) != txt::lower((uint8_t)*b)) return false;
  return true;
}
}  // namespace

uint32_t key_of(const char* p) {   // FNV-1a
  uint32_t h = 2166136261u;
  for (; *p; ++p) h = (h ^ (uint32_t)txt::lower((uint8_t)*p)) * 16777619u;
  return h ? h : 1;
}
int cmp_nocase(const char* a, const char* b) {
  while (*a && txt::lower((uint8_t)*a) == txt::lower((uint8_t)*b)) ++a, ++b;
  return txt::lower((uint8_t)*a) - txt::lower((uint8_t)*b);
}
const char* state_text(int s) {
  static const char* const kText[] = {"PENDING", "EXACT", "MOVED", "UNVERIFIED", "CHANGED", "MISSING"};
  return s >= 0 && s <= kMissing ? kText[s] : "?";
}

// ---- the files and their two chains
void Index::init() {
  memset(by_path, 0xFF, sizeof by_path);
  memset(by_sha, 0xFF, sizeof by_sha);
  memset(&files, 0, (size_t)(reinterpret_cast<char*>(this + 1) - reinterpret_cast<char*>(&files)));
  hashing = kNone;
}
int Index::find(const char* path) const {
  for (int i = by_path[head_of(key_of(path))]; i != kNone; i = f[i].next_path)
    if (txt::same_nocase(f[i].path, path)) return f[i].flags & kLive ? i : -1;
  return -1;
}
int Index::find_sha(const uint8_t* sha, const char* near) const {
  int best = -1, score = -1;
  for (int i = by_sha[sha_key(sha)]; i != kNone; i = f[i].next_sha) {
    if (!(f[i].flags & kLive) || memcmp(f[i].sha, sha, 32)) continue;
    const int s = same_folder(f[i].path, near) ? 1000 : shared(f[i].path, near);
    if (s > score || (s == score && cmp_nocase(f[i].path, f[best].path) < 0)) score = s, best = i;
  }
  return best;
}
void Index::unlink_path(int i) {
  uint16_t* p = &by_path[head_of(key_of(f[i].path))];
  while (*p != i) p = &f[*p].next_path;
  *p = f[i].next_path;
}
void Index::drop_sha(int i) {
  if (!hashed(i)) return;
  uint16_t* p = &by_sha[sha_key(f[i].sha)];
  while (*p != i) p = &f[*p].next_sha;
  *p = f[i].next_sha;
  f[i].flags &= (uint8_t)~kHashed;
}
void Index::set_sha(int i, const uint8_t* sha) {
  drop_sha(i);
  memcpy(f[i].sha, sha, 32);
  uint16_t& h = by_sha[sha_key(sha)];
  f[i].next_sha = h, h = (uint16_t)i;
  f[i].flags = (uint8_t)((f[i].flags | kHashed) & ~kUnreadable);
}
int Index::slot() {   // a new one, else that of a file that went
  if (files < kFiles) return files++;
  for (int k = 0; live < kFiles && k < kFiles; ++k)   // (rare: the card has had 16384 files)
    if (!(f[k].flags & kLive)) return drop_sha(k), unlink_path(k), k;
  return -1;
}
int Index::add(const char* path) {   // the file of this path, live or not; -1 no room
  uint16_t& h = by_path[head_of(key_of(path))];
  for (int i = h; i != kNone; i = f[i].next_path)
    if (txt::same_nocase(f[i].path, path)) return i;
  const int i = slot();
  if (i < 0) return -1;
  File& x = f[i];
  x.size = 0, x.time = 0, x.flags = kUsed, x.seen = 0;
  txt::copy(x.path, kPath, path);
  x.next_path = h, h = (uint16_t)i;
  return i;
}
void Index::gone(int i) {
  File& x = f[i];
  if (!(x.flags & kLive)) return;
  if (!hashed(i)) x.flags & kUnreadable ? (void)--unreadable : to_hash(i, -1);
  x.flags &= (uint8_t)~(kLive | kUnreadable);
  --live, ++gen;
}
void Index::seen_file(const char* path, uint64_t size, uint32_t time) {
  const int i = add(path);
  if (i < 0) return (void)++skipped;
  File& x = f[i];
  x.seen = walk;
  const bool was = x.flags & kLive, same = x.size == size && x.time == time;
  if (was && same) return;
  if (was && x.size == ~0ull) {   // it came just now (touched): this is its size, and its hash is right or on its way
    x.size = size, x.time = time, ++gen;
    if (hashed(i)) mark(i, exb_now());
    return;
  }
  if (was) gone(i);
  if (i == hashing) stale = true;
  if (!same) drop_sha(i);   // (another content; a hash kept for a file that is back as it was counts)
  x.size = size, x.time = time;
  x.flags = (uint8_t)((x.flags | kLive) & ~kUnreadable);
  ++live, ++gen;
  if (!hashed(i)) {
    to_hash(i, 1);
    if (i < next_hash) next_hash = i;
  }
}
void Index::touched(const char* path, bool there, uint64_t now) {
  if (!wanted_type(path) || strlen(path) >= (size_t)kPath) return;
  const int i = find(path);
  if (i >= 0) {   // whatever it was before
    if (i == hashing) stale = true;
    if (hashed(i)) mark(i, now), drop_sha(i), to_hash(i, 1);
    gone(i);
    f[i].size = 0;
  }
  if (there) seen_file(path, ~0ull, 0), rescan(now);   // (the walk brings its size)
}
void Index::renamed(const char* from, const char* to, uint64_t now) {
  const int i = find(from);
  if (i < 0 || !hashed(i) || !wanted_type(to) || strlen(to) >= (size_t)kPath) return rescan(now);   // (a folder too: the walk finds its files)
  const File was = f[i];
  touched(from, false, now), touched(to, false, now);
  seen_file(to, was.size, was.time);
  const int k = find(to);
  if (k < 0 || hashed(k)) return;
  set_sha(k, was.sha), to_hash(k, -1), mark(k, now);
}
void Index::rescan(uint64_t now) { again = true, again_at = now + kSettle; }

// ---- the walk
void Index::walk_start() {
  phase = kWalking, again = false, skipped = 0;
  if (++walk == 0) walk = 1;
  folders = 1, at_folder = 0, page_from = 0, page_n = page_at = 0, page_end = broken = false;
  memcpy(folder[0], "/shared", 8);
}
void Index::take_page() {
  for (int k = 0; k < kBite && page_at < page_n; ++k) {
    const struct exb_file& x = page[page_at++];
    char path[kPath];
    if (x.name[0] == '.') continue;
    const bool cut = strlen(x.name) == sizeof x.name - 1;   // (or just as long: its end is not known)
    if (!x.dir && !cut && !wanted_type(x.name)) continue;
    if (cut || !join(path, folder[at_folder], x.name)) ++skipped;
    else if (!x.dir) seen_file(path, x.size, x.time);
    else if (folders < kFolders) memcpy(folder[folders++], path, kPath);
    else ++skipped;
  }
}
void Index::walk_step() {
  if (sweeping) {   // what this walk has not found is not there any more
    for (int k = 0; k < kLook && sweep_at < files; ++k, ++sweep_at)
      if (f[sweep_at].seen != walk) gone(sweep_at);
    if (sweep_at < files) return;
    sweeping = false, whole = true, phase = kHashing, ++gen;
    return;
  }
  if (list_job > 0) return;
  if (page_at < page_n) return take_page();
  if (page_end) ++at_folder, page_from = 0, page_end = false;
  if (at_folder == folders) {
    if (!broken) return (void)(sweeping = true, sweep_at = 0);
    phase = kHashing, again = true, again_at = exb_now() + kBroken;
    return;
  }
  list_job = exb_file_list(folder[at_folder], page_from, page, kPage);
  page_n = page_at = 0;
  if (list_job <= 0) list_job = 0, page_end = broken = true;
}

// ---- the hashes
bool Index::hash_wanted(int i) const {
  bool is = i == hashing;
  for (int k = 0; k < asked_n && !is; ++k) is = asked[k] == i;
  return is;
}
void Index::hash_soon(int i) {
  if (hashed(i) || f[i].flags & kUnreadable || asked_n == kAsked || hash_wanted(i)) return;
  asked[asked_n++] = (uint16_t)i;
}
void Index::hash_next(uint64_t now, bool playing) {
  if (hash_job > 0 || now < hash_at) return;
  const auto open = [this](int i) { return (f[i].flags & (kLive | kHashed | kUnreadable)) == kLive; };
  int i = -1;
  while (asked_n && i < 0) {
    if (open(asked[0])) i = asked[0];
    memmove(asked, asked + 1, (size_t)--asked_n * sizeof asked[0]);
  }
  if (i < 0 && !playing) {
    for (int k = 0; k < kLook && next_hash < files && (!open(next_hash) || take(next_hash)); ++k) ++next_hash;
    if (next_hash < files && open(next_hash) && !take(next_hash)) i = next_hash;
  }
  if (i < 0) return;
  hash_job = exb_file_hash(f[i].path, sum);
  if (hash_job <= 0) {   // too many jobs, or a name it does not take: tried again, but not for ever
    hash_job = 0, hash_at = now + kAgain;
    if (++refused < 5) return hash_soon(i);
    refused = 0, f[i].flags |= kUnreadable, to_hash(i, -1), ++unreadable, ++gen;
    return;
  }
  refused = 0;
  hashing = i, stale = false;
}

// ---- the shards
void Index::mark(int i, uint64_t now) {
  dirty[i / kShard / 32] |= 1u << (i / kShard % 32);
  if (!dirty_at) dirty_at = now;
}
bool Index::any_dirty() const {
  for (const uint32_t d : dirty)
    if (d) return true;
  return false;
}
void Index::save(uint64_t now) {
  int k = 0;
  while (k < kShards && !(dirty[k / 32] >> (k % 32) & 1)) ++k;
  if (k == kShards) return (void)(dirty_at = 0);
  uint8_t* p = buf + 4;
  int n = 0;
  for (int i = k * kShard; i < files && i < (k + 1) * kShard; ++i) {
    const File& x = f[i];
    if (!hashed(i)) continue;
    const int len = (int)strlen(x.path);
    memcpy(p, x.sha, 32), memcpy(p + 32, &x.size, 8), memcpy(p + 40, &x.time, 4), p[44] = 0, p[45] = (uint8_t)len;
    memcpy(p + 46, x.path, (size_t)len), p += 46 + len, ++n;
  }
  buf[0] = 'L', buf[1] = 'I', buf[2] = kVersion, buf[3] = (uint8_t)n;
  char name[12];
  shard_name(k, name);
  card_job = exb_file_write(name, buf, (int)(p - buf));
  if (card_job <= 0) return (void)(card_job = 0, dirty_at = now);   // refused: again later
  shard = (int)kSave + k, dirty[k / 32] &= ~(1u << (k % 32));
}
bool Index::parse(const uint8_t** at, const uint8_t* end) {
  const uint8_t* p = *at;
  if (end - p < 46 || !p[45] || p[45] >= kPath || end - p < 46 + p[45]) return false;
  char path[kPath];
  txt::copy(path, kPath, (const char*)p + 46, p[45]);
  if (!txt::starts(path, "/shared/")) return false;
  const int i = add(path);
  if (i >= 0 && !(f[i].flags & kLive)) {
    memcpy(&f[i].size, p + 32, 8), memcpy(&f[i].time, p + 40, 4);
    set_sha(i, p);                        // not live until the walk finds it
  }
  *at = p + 46 + p[45];
  return true;
}
void Index::load_step() {
  if (card_job > 0) return;
  if (shard_at < shard_n) {
    const uint8_t *p = buf + shard_at, *end = buf + shard_n;
    for (int k = 0; k < kBite && p < end; ++k)
      if (!parse(&p, end)) p = end;       // (a damaged one: its files are hashed again)
    shard_at = (int)(p - buf);
    return;
  }
  if (shard == kShards) return walk_start();
  char name[12];
  shard_name(shard++, name);
  shard_n = shard_at = 0;
  card_job = exb_file_read(name, 0, buf, sizeof buf);
  if (card_job <= 0) card_job = 0;
}

// ---- the steps
void Index::start() {
  if (phase == kOff) phase = kLoading;
}
bool Index::done(const struct exb_event& e) {
  if (list_job > 0 && e.a == (uint32_t)list_job) {
    list_job = 0;
    page_n = e.b ? 0 : (int)e.n, page_end = page_n < kPage;
    if (e.b && e.b != EXB_DONE_ABSENT) broken = true;
    if (page_n) page_from = page[page_n - 1].at + 1;
  } else if (hash_job > 0 && e.a == (uint32_t)hash_job) {
    hash_job = 0;
    const int i = hashing;
    hashing = kNone;
    File& x = f[i];
    if ((x.flags & (kLive | kHashed)) != kLive || stale) return true;
    to_hash(i, -1);
    if (e.b) x.flags |= kUnreadable, ++unreadable;
    else set_sha(i, sum), mark(i, exb_now());
    ++gen;
  } else if (card_job > 0 && e.a == (uint32_t)card_job) {
    card_job = 0;
    if (shard >= (int)kSave) {
      if (e.b) mark((shard - (int)kSave) * kShard, exb_now());
      dirty_at = any_dirty() ? exb_now() : 0;
    } else if (!e.b && e.n >= 4 && buf[0] == 'L' && buf[1] == 'I' && buf[2] == kVersion) {
      shard_at = 4, shard_n = (int)e.n;
    }
  } else {
    return false;
  }
  return true;
}
void Index::step(uint64_t now, bool playing) {
  if (phase == kOff) return;
  if (phase == kLoading) return load_step();
  if (phase == kWalking) walk_step();
  else if (again && now >= again_at) walk_start();
  hash_next(now, playing);
  if (phase == kHashing && !unhashed && hash_job <= 0) phase = kReady;
  if (phase == kReady && unhashed) phase = kHashing;
  if (dirty_at && card_job <= 0 && !playing && (phase == kReady || now - dirty_at >= kWriteAfter)) save(now);
}
uint32_t Index::due(uint64_t now, bool playing) const {
  if (phase == kOff) return ~0u;
  if (phase == kLoading) return card_job > 0 ? ~0u : 0;
  if (phase == kWalking && list_job <= 0) return 0;
  uint64_t at = ~0ull;
  if (hash_job <= 0 && (asked_n || (!playing && unhashed))) at = hash_at;
  if (phase != kWalking && again && again_at < at) at = again_at;
  if (dirty_at && card_job <= 0 && !playing) {
    const uint64_t w = phase == kReady ? now : dirty_at + kWriteAfter;
    if (w < at) at = w;
  }
  return at == ~0ull ? ~0u : at <= now ? 0 : (uint32_t)(at - now);
}

State Index::resolve(const uint8_t* sha, uint64_t size, const char* path, int* at) const {   // upstream's
  const int h = find(path);
  *at = h;
  if (!sha) return h < 0 ? (sure() ? kMissing : whole ? kUnverified : kPending) : hashed(h) ? kExact : kUnverified;
  if (h >= 0 && hashed(h) && !memcmp(f[h].sha, sha, 32)) return kExact;
  const int m = find_sha(sha, path);
  if (m >= 0) return *at = m, kMoved;
  if (h >= 0) return hashed(h) ? kChanged : f[h].size == size || f[h].size == ~0ull ? kUnverified : kChanged;
  return whole && skipped ? kUnverified : whole && !unhashed ? kMissing : kPending;   // (with files still to hash it may yet turn up)
}
void Index::status(txt::Out* o) const {
  static const char* const kPhase[] = {"OFF", "LOADING", "WALKING", "HASHING", "READY"};
  o->raw("lib: ").raw(kPhase[phase == kReady && again ? (int)kWalking : phase]).raw(", ").num((uint32_t)live).raw(" files, ").num((uint32_t)unhashed).raw(" to hash");
  if (unreadable) o->raw(", ").num((uint32_t)unreadable).raw(" cannot be read");
  if (skipped) o->raw(", ").num(skipped).raw(" left out (no room, or too long a path)");
}

}  // namespace card
