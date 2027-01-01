// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/old_settings.cpp - see old_settings.h.
#include "old_settings.h"

#include "../common/requests.h"
#include "index.h"
#include "ins_text.h"

namespace old {
namespace {
constexpr uint64_t kAgainUs = 50000, kPollUs = 20000, kStillUs = 100000, kAskUs = 500000;
constexpr int kTries = 40, kAsks = 20, kSettles = 200, kNames = 2, kSongName = 36;   // (kSongName: song.cpp's takes)
constexpr int kKitScope = 3;
constexpr uint8_t kMarkVersion = 1;
constexpr char kRoot[] = "shared/rytm/";
enum Place { kSeqPlace = kit_texts::kKitTexts, kSongPlace, kFolders };
static_assert(ins_text::kKitBytes == 36, "want and is");

const char* trim(char* s) {
  size_t n = strlen(s);
  while (n && s[n - 1] == ' ') s[--n] = 0;
  return s;
}
void three(txt::Out* o, int v) { o->ch((char)('0' + v / 100 % 10)).ch((char)('0' + v / 10 % 10)).ch((char)('0' + v % 10)); }
// "p005.sqp", and "p005.sqp.prev", which is the file where 0.5.3 was cut between its two renames: 5, -1 another name
int numbered(const char* s, char letter, const char* end) {
  if (*s != letter || !digit(s[1]) || !digit(s[2]) || !digit(s[3]) || !txt::starts(s + 4, end)) return -1;
  const char* rest = s + 4 + strlen(end);
  return !*rest || txt::same(rest, ".prev") ? (s[1] - '0') * 100 + (s[2] - '0') * 10 + s[3] - '0' : -1;
}
int part(int req) {                             // a control service of the mod: its instance, -1 not here
  int first, count;
  return exb_part(req, -1, &first, &count) == 0 ? first : -1;
}
}  // namespace

void Settings::init(const int* adopt_job) {
  memset(static_cast<void*>(this), 0, sizeof *this);
  adopt = adopt_job;
}
void Settings::stop() {
  if (job > 0) exb_job_cancel(job);             // (the memory is this instance's again)
  st = kIdle, job = 0;
}
void Settings::start() {
  struct exb_project p;
  stop();
  if (exb_project(&p)) return;
  txt::copy(title, sizeof title, p.name), trim(title);
  key[0] = 0, by_hand = false, tries = 0, retry_at = 0;
  to(kWait);
}
bool Settings::start(const char* k) {
  struct exb_project p;
  if (st != kIdle || !is_key(k) || exb_project(&p)) return false;
  txt::copy(title, sizeof title, p.name), trim(title);
  txt::copy(key, sizeof key, k);
  by_hand = true, tries = 0, retry_at = 0;
  return to(kWait), true;
}
void Settings::ran(int h, uint64_t now) {
  if (h > 0) return job = h, tries = 0, void();
  retry_at = now + kAgainUs;                    // (too many jobs)
  if (++tries >= kTries) give_up("the card is busy");
}
bool Settings::done(const struct exb_event& e) {
  if (job <= 0 || e.a != (uint32_t)job) return false;
  job = 0, back = true, code = (int)e.b, len = (int)e.n;
  return true;
}
void Settings::give_up(const char* why) {       // without the mark: the next time the project is opened, again
  char t[159];
  txt::Out o(t, sizeof t);
  const bool wrote = st > kItems;
  exb_log(o.raw("settings: of 0.5.3 (").raw(key).raw(") not all taken over: ").raw(why).b);
  if (wrote) to(st < kFlush ? kFlush : kAgain);
  else stop();
}
bool Settings::refused(int r, uint64_t now) {
  if (!r) return asks = 0, false;
  retry_at = now + kAgainUs;
  if (++asks > kTries) give_up("no room for the project's records");
  return true;
}
// ---- what the others say
bool Settings::msg(bool mod, const uint8_t* d, int n_) {
  if (!asked) return false;
  if ((st == kSettle || st == kFlush) && !mod && n_ == 3 && d[0] == 'B' && d[1] == 'S') return said = (uint8_t)(d[2] + 1), true;
  if (!mod || d[0] != 'I') return false;
  if (st == kKits && n_ == 3 + ins_text::kKitBytes && d[1] == 'K') {
    if (d[2] != at / kTexts) return true;       // (asked twice)
    for (int k = 0; k < ins_text::kKitBytes; ++k) is[k] = d[3 + k] & 127;
    return asked = false, asks = 0, said_kit = true;
  }
  if (st != kItems || n_ != 20 || d[1] != 'N') return false;
  if (d[2] != at / 16 || d[3] != at % 16 * 8) return true;
  const Bits& make = d[2] ? of_kits : of_patterns;
  bool all = true;
  for (int k = 0; k < 8; ++k) {
    uint16_t& i = item[d[2]][d[3] + k];
    i = (uint16_t)((d[4 + 2 * k] & 127) | (d[5 + 2 * k] & 127) << 7);
    all &= i != kNone || !make.has(d[3] + k);
  }
  asked = false;
  if (all || sub++ >= kNames) ++at, sub = 0;    // (one the Rytm shows is named a moment after the project is there)
  else asked = true, asked_at = exb_now();
  return asks = 0, true;
}

// ---- the files
void Settings::name(txt::Out* o, int w, int k) const {
  o->raw(kRoot);
  if (w == kit_texts::kTracks) o->raw("seq/").raw(key).raw("/tracks.txt");
  else if (w > kit_texts::kTracks) o->raw("seq/").raw(key).raw("/p"), three(o, k), o->raw(".sqp");
  else if (k < 0) o->raw(kit_texts::kName[w]).ch('/').raw(key).raw(".txt");
  else o->raw(kit_texts::kName[w]).ch('/').raw(key).raw("/k"), three(o, k + 1), o->raw(".txt");
}
bool Settings::whole(const char* path, uint32_t most, uint64_t now) {
  if (!back) {
    char p[96];
    txt::Out(p, sizeof p).raw(path).raw(prev ? ".prev" : "");
    return ran(exb_file_read(p, 0, buf, (int)most + 1), now), false;
  }
  back = false;
  if (code == EXB_DONE_ABSENT && !prev) return prev = true, false;
  n = code == EXB_DONE_ABSENT ? -1 : code || len > (int)most ? -2 : len;
  return prev = false, true;
}
void Settings::learn(uint64_t now) {
  uint8_t b;
  const int has = exb_rec_get(1, kit_texts::kLearnKey, &b, 1), mark = exb_rec_get(0, kMark, &b, 1);
  if (has == -2 || mark == -2) return (void)(retry_at = now + kPollUs);
  if (has <= 0) {
    if (!whole("shared/rytm/learn.txt", kit_texts::kText, now)) return;
    int bad = 0;
    if (n > 0) n_learn = kit_texts::learned(buf, (uint32_t)n, rec_learn, &qp, &bad);
    if (!told && (n == -2 || (n > 0 && !n_learn) || bad)) {
      told = true;
      char t[120];
      txt::Out o(t, sizeof t);
      o.raw("settings: 0.5.3's learn.txt ");
      if (bad) o.raw("has lines that cannot be read: ").num((uint32_t)bad);
      else o.raw("cannot be read, or is a newer Sidecar's");
      exb_log(t);
    }
  }
  marked = !by_hand && mark > 0;
  nothing = true;
  if (marked) return to(kStill);
  if (!by_hand) return pos = 0, found = n = 0, several[0] = 0, to(kIndex);
  to(kLook);
}
void Settings::index_line(char* s) {
  char k[kKey], t[kKey];
  if (!old::project(s, k, t) || txt::same(k, "@000") || !txt::same(trim(t), title)) return;
  txt::copy(key, sizeof key, k);
  txt::Out o(several + strlen(several), (int)(sizeof several - strlen(several)));
  o.raw(found++ ? ", " : "").raw(k);
}
void Settings::index(uint64_t now) {            // projects.txt, in pieces of whole lines
  if (!back) return ran(exb_file_read("shared/rytm/projects.txt", pos, buf, 4096), now);
  back = false;
  const bool last = code || len < 4096;
  int i = 0;                                    // where the line begins
  for (int k = 0; !code && k < len; ++k) {
    if (buf[k] != '\n' && !(last && k == len - 1)) continue;
    int e = buf[k] == '\n' ? k : k + 1;
    while (e > i && buf[e - 1] == '\r') --e;
    char line[kLine];
    txt::copy(line, sizeof line, buf + i, (size_t)(e - i));
    index_line(line), i = k + 1;
  }
  if (!last) return pos += (uint32_t)(i ? i : len), void();
  if (found > 1) {
    char t[159];
    txt::Out o(t, sizeof t);
    exb_log(o.raw("settings: several 0.5.3 projects are named ").raw(title).raw(" (").raw(several).raw("): pool=import:<key> takes one").b);
    return to(kStill);
  }
  if (!found) key_of_name(title, key);
  to(kLook);
}
void Settings::looked(int place, const struct exb_file& f) {
  if (f.dir) return;
  if (place == kSongPlace) return (void)(takes |= f.name[0] != '.' && txt::ends_nocase(f.name, ".json"));
  if (place == kSeqPlace) {
    const int k = numbered(f.name, 'p', ".sqp");
    if (k >= 0 && k < kAll) pattern.set(k), of_patterns.set(k);
    tracks |= txt::same(f.name, "tracks.txt") || txt::same(f.name, "tracks.txt.prev");
    return;
  }
  const int k = numbered(f.name, 'k', ".txt") - 1;
  if (k >= 0 && k < kAll) kit[place].set(k), of_kits.set(k);
}
void Settings::look(uint64_t now) {             // at: the folders, then the texts for every kit
  if (at == kFolders + kTexts) {
    nothing = !(defaults || tracks || takes || of_patterns.any() || of_kits.any());
    if (nothing && by_hand) {
      char t[80];
      txt::Out o(t, sizeof t);
      exb_log(o.raw("settings: none of 0.5.3 are under ").raw(key).b);
    }
    return to(kStill);
  }
  char p[96];
  txt::Out o(p, sizeof p);
  if (at >= kFolders) {
    name(&o, at - kFolders, -1);
    if (!whole(p, 1, now)) return;              // (only whether it is there)
    if (n != -1) defaults |= (uint8_t)(1u << (at - kFolders));
    return (void)++at;
  }
  if (!back) {
    o.raw(kRoot).raw(at == kSongPlace ? "songs" : at == kSeqPlace ? "seq" : kit_texts::kName[at]).ch('/').raw(key);
    return ran(exb_file_list(p, from, page, 16), now);
  }
  back = false;
  if (code && code != EXB_DONE_ABSENT) return give_up("the card cannot be read");
  const int k = code ? 0 : len;
  for (int i = 0; i < k; ++i) looked(at, page[i]);
  if (k == 16) from = page[15].at + 1;
  else from = 0, ++at;
}

// ---- into the records
void Settings::settle(uint64_t now) {           // Play's edits into its records first; not while a song take is recorded
  const int play = part(req::kPlay);
  if (said == 1 || play < 0) return to(st == kSettle ? kBox : kAgain);
  const bool songs_run = said > 1 && (said - 1) & 2;
  if (asked && now - asked_at < (said ? kAgainUs : kAskUs)) return;
  if (songs_run) asks = 0;
  if (++asks > kSettles) return give_up("the sequencer does not answer");
  static const uint8_t m[2] = {'B', 'S'};
  said = 0, asked = exb_send(play, EXB_EV_MSG, 0, 0, m, sizeof m, 0) == 0, asked_at = now;
}
void Settings::box(uint64_t now) {
  const uint8_t mode = (uint8_t)qp;
  uint8_t b;
  if (n_learn && refused(exb_rec_put(1, kit_texts::kLearnKey, rec_learn, n_learn), now)) return;
  if (n_learn && qp >= 0 && exb_rec_get(1, kit_texts::kQperfKey, &b, 1) <= 0 && refused(exb_rec_put(1, kit_texts::kQperfKey, &mode, 1), now)) return;
  controllers = n_learn > 4;
  if (nothing) return to(kFlush);
  for (auto& k : item)
    for (uint16_t& i : k) i = kNone;
  to(kItems);
}
void Settings::items(uint64_t now) {            // which records are whose, as a bundle's import asks for them
  auto make = [&] { return (at / 16 ? of_kits : of_patterns).b[at % 16]; };
  for (; at < 32 && !make(); ++at) {}
  if (at == 32) return to(kPatterns);
  if (asked && now - asked_at < kAskUs) return;
  if (++asks > kAsks) return give_up("the Rytm did not say which patterns and kits it has");
  const uint8_t m[6] = {'I', 'G', (uint8_t)(at / 16), (uint8_t)(at % 16 * 8), (uint8_t)(make() & 15), (uint8_t)(make() >> 4)};
  asked = exb_tell(m, sizeof m) == 0, asked_at = now;
}
void Settings::patterns(uint64_t now) {
  auto next = [&] { ++at, sub = 0; };
  for (; at < kAll && !pattern.has(at); ++at) {}
  if (at == kAll) return to(kKits);
  if (item[0][at] == kNone) return ++n_unnamed, next();
  if (!sub) return seq_engine::begin(at, item[0][at]), sub = 1, void();
  if (sub == 1) {                               // what the project has of it
    const int r = seq_engine::load();
    if (r < 0) return (void)(retry_at = now + kPollUs);
    if (r) return;
    return seq_engine::locked() || seq_engine::kept() ? next() : (void)(sub = 2);
  }
  if (sub == 2) {
    char p[96];
    txt::Out o(p, sizeof p);
    name(&o, kit_texts::kTracks + 1, at);
    if (!whole(p, seq_engine::kFile, now)) return;
    if (n < 0 || !seq_engine::unpack((const uint8_t*)buf, n)) return n_unread += n != -1, next();
    return (void)(sub = 3);
  }
  const int r = seq_engine::save();
  if (r > 0 || refused(r, now)) return;
  ++n_patterns, next();
}
void Settings::kits(uint64_t now) {             // at: a kit's four texts, one kit after the other
  auto next = [&] { ++at, sub = 0; };
  for (; at < kAll * kTexts && !kit[at % kTexts].has(at / kTexts); ++at) {}
  if (at == kAll * kTexts) return to(kProject);
  const int k = at / kTexts, w = at % kTexts, id = kit_texts::key((kit_texts::What)w);
  if (!room(k)) return ++n_unnamed, next();
  if (!sub) {
    uint8_t b;
    const int has = exb_rec_item_get(kKitScope, item[1][k], id, &b, 1);
    if (has == -2) return (void)(retry_at = now + kPollUs);
    return has > 0 ? next() : (void)(sub = 1);
  }
  if (sub == 1) {
    char p[96];
    txt::Out o(p, sizeof p);
    name(&o, w, k);
    if (!whole(p, kit_texts::kText, now)) return;
    if (n == -1) return next();
    sub = 2;
  }
  if (sub == 2) {
    const int r = n < 0 ? 0 : kit_texts::record((kit_texts::What)w, buf, (uint32_t)n, rec);
    if (!r) return ++n_unread, next();
    if (refused(exb_rec_item_put(kKitScope, item[1][k], id, rec, r), now)) return;
    got_kits.set(k);
    if (w != kit_texts::kInserts) return next();
    n_decays += ins_text::decays;
    if (ins_text::kit_plain()) return next();
    memcpy(want, &ins_text::kit, sizeof want);
    return sub = 3, said_kit = asked = false, void();
  }
  if (said_kit) {                               // 3: what the kit has now; 4: it was set
    said_kit = false;
    if (sub == 4) return next();
    memcpy(&ins_text::kit, is, sizeof is);
    return ins_text::kit_plain() ? (void)(sub = 4) : next();
  }
  if (asked && now - asked_at < kAskUs) return;
  if (++asks > kAsks) return give_up("the Rytm did not answer for a kit's OUT settings");
  uint8_t m[3 + ins_text::kKitBytes] = {'I', 'K', (uint8_t)k};
  memcpy(m + 3, want, sizeof want);
  asked = exb_tell(m, sub == 4 ? (int)sizeof m : 3) == 0, asked_at = now;
}
void Settings::project(uint64_t now) {          // at: the texts for every kit, and the sequencer's settings
  if (at > kit_texts::kTracks) return from = 0, take = len = 0, take_no = 0, to(kSongs);
  const auto w = (kit_texts::What)at;
  const int id = kit_texts::key(w);
  if (!(w == kit_texts::kTracks ? tracks : defaults >> w & 1)) return ++at, void();
  if (!sub) {
    uint8_t b;
    const int has = exb_rec_get(0, id, &b, 1);
    if (has == -2) return (void)(retry_at = now + kPollUs);
    return has > 0 ? (void)++at : (void)(sub = 1);
  }
  if (sub == 1) {
    char p[96];
    txt::Out o(p, sizeof p);
    name(&o, w, -1);
    if (!whole(p, kit_texts::kText, now)) return;
    sub = 2;
  }
  const int r = n < 0 ? 0 : kit_texts::record(w, buf, (uint32_t)n, rec);
  if (r && refused(exb_rec_put(0, id, rec, r), now)) return;
  if (!r) n_unread += n != -1;
  else if (w == kit_texts::kTracks) sequencer = true;
  else settings_in = true;
  if (r && w == kit_texts::kInserts) outs = !ins_text::kit_plain();
  ++at, sub = 0;
}
// The takes, each under its own name; where the project has another of that name, under the next number that is free
void Settings::songs(uint64_t now) {
  enum { kMade = 0, kList, kCopy, kOld, kNew, kDrop };
  char p[96], q[card::kPath];
  txt::Out a(p, sizeof p), b(q, sizeof q);
  a.raw(kRoot).raw("songs/").raw(key);
  if (!takes) return to(kDone);
  char folder[kKey];
  key_of_name(title, folder);
  if (sub == kMade || sub == kDrop) {           // only a write makes the folder, a copy does not: a file that goes again
    b.raw("songs/").raw(folder).raw("/.import");
    if (!back) return ran(sub == kMade ? exb_file_write(q, "", 1) : exb_job(EXB_JOB_DELETE, q, nullptr), now);
    back = false;
    if (sub == kDrop) return to(kDone);
    return code ? give_up("the card did not take the songs") : (void)(sub = kList);
  }
  if (sub == kList) {
    if (!back) return ran(exb_file_list(p, from, page, 16), now);
    back = false;
    if (code && code != EXB_DONE_ABSENT) return give_up("the card cannot be read");
    n = code ? 0 : len, take = -1, sub = kCopy;
    if (n) from = page[n - 1].at + 1;
  }
  auto next = [&] {
    take_no = 0, sub = kCopy;
    while (++take < n) {
      const struct exb_file& f = page[take];
      if (f.dir || f.name[0] == '.' || !f.size || !txt::ends_nocase(f.name, ".json")) continue;
      if (strlen(f.name) - 5 < (size_t)kSongName) return true;
      ++n_unread;
    }
    return false;
  };
  if (take < 0 && !next()) return (void)(sub = n == 16 ? kList : kDrop);
  const char* own = page[take].name;
  const int stem = (int)strlen(own) - 5;
  const bool numbered_ = stem == 8 && txt::starts(own, "take-") && digit(own[5]) && digit(own[6]) && digit(own[7]);
  a.ch('/').raw(own);
  b.raw("songs/").raw(folder).ch('/');
  if (!take_no) b.raw(own);
  else if (numbered_) b.raw("take-"), three(&b, take_no), b.raw(".json");
  else {
    for (int k = 0; k < stem; ++k) b.ch(own[k]);
    b.ch('-').num((uint32_t)take_no).raw(".json");
  }
  if (!back) return ran(sub == kCopy ? exb_job(EXB_JOB_COPY, p, q) : exb_file_hash(sub == kOld ? p : q, sums[sub == kNew]), now);
  back = false;
  bool over = false;
  if (sub == kCopy) {
    if (code == EXB_DONE_EXISTS) return (void)(sub = take_no ? kNew : kOld);
    if (code) return give_up(code == EXB_DONE_NO_ROOM ? "no room on the card" : "the card did not take the songs");
    ++n_takes, over = true;
  } else if (code) {
    return give_up("the card cannot be read");
  } else if (sub == kOld) {
    return (void)(sub = kNew);
  } else {
    over = !memcmp(sums[0], sums[1], 32);       // the project has it already
    if (!over) {
      if (!take_no && numbered_) take_no = (own[5] - '0') * 100 + (own[6] - '0') * 10 + own[7] - '0';
      if (++take_no > 999) return give_up("the project has too many songs");
      return (void)(sub = kCopy);
    }
  }
  if (over && !next()) sub = n == 16 ? kList : kDrop;
}
void Settings::finish(uint64_t now) {
  const uint8_t m[4] = {'O', 'S', kMarkVersion, 0};
  if (refused(exb_rec_put(0, kMark, m, sizeof m), now)) return;
  char t[159];
  txt::Out o(t, sizeof t);
  int n_kits = 0;
  for (int k = 0; k < kAll; ++k) n_kits += got_kits.has(k);
  o.raw("settings: taken over from 0.5.3 (").raw(key).raw("): patterns ").num((uint32_t)n_patterns).raw(", kits ").num((uint32_t)n_kits);
  o.raw(", songs ").num((uint32_t)n_takes);
  if (settings_in) o.raw(", for every kit");
  if (sequencer) o.raw(", sequencer");
  if (n_unread) o.raw("; cannot be read: ").num((uint32_t)n_unread);
  if (n_unnamed) o.raw("; no place: ").num((uint32_t)n_unnamed);
  if (n_decays) o.raw("; kits with a DEC: ").num((uint32_t)n_decays);
  if (outs) o.raw("; an OUT for every kit");
  exb_log(t);
  to(kFlush);
}
void Settings::again(uint64_t now) {            // Play and Modulation read all of it
  static const uint8_t m[2] = {'B', 'R'};
  for (; at < 2; ++at) {
    const int p = part(at ? req::kModulation : req::kPlay);
    if (p >= 0 && exb_send(p, EXB_EV_MSG, 0, 0, m, sizeof m, 0)) return (void)(retry_at = now + kPollUs);
  }
  if (controllers) {
    char t[80];
    txt::Out o(t, sizeof t);
    exb_log(o.raw("settings: taken over from 0.5.3: learned controllers ").num(rec_learn[1]).b);
  }
  st = kIdle;
}

void Settings::step(uint64_t now, bool playing, bool held) {
  if (st == kIdle || job > 0 || now < retry_at) return;
  switch (st) {
    case kWait:
      if (*adopt > 0) return;
      memset(&pattern, 0, sizeof pattern), memset(kit, 0, sizeof kit);
      memset(&of_kits, 0, sizeof of_kits), memset(&of_patterns, 0, sizeof of_patterns), memset(&got_kits, 0, sizeof got_kits);
      defaults = 0, tracks = takes = outs = sequencer = settings_in = controllers = prev = said_kit = false;
      n_patterns = n_unread = n_unnamed = n_decays = n_takes = n_learn = 0, qp = -1, from = 0, said = 0;
      return to(kLearn);
    case kLearn: return learn(now);
    case kIndex: return index(now);
    case kLook: return look(now);
    case kStill:
      if (nothing && !n_learn) return (void)(st = kIdle);
      if (!playing && !held) return to(kSettle);
      return (void)(retry_at = now + kStillUs);
    case kSettle: return settle(now);
    case kBox: return box(now);
    case kItems: return items(now);
    case kPatterns: return patterns(now);
    case kKits: return kits(now);
    case kProject: return project(now);
    case kSongs: return songs(now);
    case kDone: return finish(now);
    case kFlush: return settle(now);
    case kAgain: return again(now);
    default: return;
  }
}
uint32_t Settings::due(uint64_t now) const {
  if (st == kIdle || job > 0 || (st == kWait && *adopt > 0)) return ~0u;
  if (now < retry_at) return (uint32_t)(retry_at - now);
  return asked ? (uint32_t)kPollUs : 0;
}

}  // namespace old
