// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/bundle_parts.cpp - a bundle's patterns, kit settings, songs and spare takes (bundles.h): what upstream
// has as files of its own and the port as records of Play and Modulation. Play and Modulation go on having them; this reads
// and writes the same records, and tells both to look again after an import.
#include "../common/requests.h"
#include "bundles.h"
#include "ins_text.h"
#include "sampler.h"
#include "seq_engine.h"

namespace bundle {
bool text_known(const Entry& x);                      // one of the texts bundles.cpp reads: a list, the presets, the user slots
namespace {
constexpr uint16_t kNoItem = 0x3FFF;
constexpr int kKitScope = 3, kPatternKind = 0, kKitKind = 1;
constexpr uint32_t kAskUs = 500000, kSettleUs = 50000;
constexpr int kAskMost = 20, kSettleMost = 100, kRefusedMost = 60, kFolderDepth = 4, kSongName = 36;   // (upstream's kTakeDepth; song.cpp's takes)
constexpr uint32_t kSongBite = kIo;
uint8_t rec[kit_texts::kRecord];
static_assert(ins_text::kKitBytes == 36, "bundles.h's 'I' 'K' and kit_in_");

const char* tail(const char* s, const char* with) { return txt::starts(s, with) ? s + strlen(with) : nullptr; }
// "p005.sqp" for ('p', 5, ".sqp"): the number, -1 another name
int numbered(const char* s, char letter, const char* end) {
  if (*s != letter || !old::digit(s[1]) || !old::digit(s[2]) || !old::digit(s[3]) || !txt::same(s + 4, end)) return -1;
  return (s[1] - '0') * 100 + (s[2] - '0') * 10 + s[3] - '0';
}
void three(txt::Out* o, int v) { o->ch((char)('0' + v / 100 % 10)).ch((char)('0' + v / 10 % 10)).ch((char)('0' + v % 10)); }
int part(int req) {                                   // a control service of the mod: its instance, -1 not here
  int first, count;
  return exb_part(req, -1, &first, &count) == 0 ? first : -1;
}
}  // namespace

// ---- what the others say
bool Bundles::msg(bool mod, const uint8_t* d, int n) {
  if (n == 3 && d[0] == 'B' && d[1] == 'S' && !mod) return said_ = (uint8_t)(d[2] + 1), true;
  if (n == 3 + ins_text::kKitBytes && d[0] == 'I' && d[1] == 'K' && mod) {
    if ((st_ != kKits && st_ != kPartsIn) || !asked_ || d[2] != kit_asked_) return true;   // (asked twice)
    for (int k = 0; k < ins_text::kKitBytes; ++k) reinterpret_cast<uint8_t*>(&ins_text::kit)[k] = d[3 + k] & 127;
    return asked_ = false, kit_said_ = true;
  }
  if (n != 20 || d[0] != 'I' || d[1] != 'N' || !mod) return false;
  if ((st_ != kItems && st_ != kItemsIn) || !asked_ || d[2] != at_ / 16 || d[3] != at_ % 16 * 8) return true;   // (asked twice)
  for (int k = 0; k < 8; ++k) item_[d[2]][d[3] + k] = (uint16_t)((d[4 + 2 * k] & 127) | (d[5 + 2 * k] & 127) << 7);
  return asked_ = false, asks_n_ = 0, ++at_, true;
}
// Play's edits into its records first; not while a song take is recorded
void Bundles::settle(uint64_t now) {
  const int play = part(req::kPlay);
  if (said_ == 1 || play < 0) {
    asked_ = false, asks_n_ = 0;
    if (st_ == kSettle) return to(kItems);
    return got_ = reading_ = appending_ = closing_ = false, to(kStage);
  }
  if (said_ > 1 && (said_ - 1) & 2) return fail("a song take is being recorded: end that first");
  waits_ = "the sequencer";
  if (asked_ && now - asked_at_ < (said_ ? kSettleUs : kAskUs)) return;
  if (++asks_n_ > kSettleMost) return fail("the sequencer could not save its edits: try again");
  static const uint8_t m[2] = {'B', 'S'};
  said_ = 0, asked_ = exb_send(play, EXB_EV_MSG, 0, 0, m, sizeof m, 0) == 0, asked_at_ = now;
}
void Bundles::items(uint64_t now) {
  if (!at_ && !asks_n_) memset(item_, 0xFF, sizeof item_), kit_asked_ = -1;
  for (; at_ < 32 && st_ == kItemsIn && !make_[at_ / 16][at_ % 16]; ++at_) {}
  if (at_ == 32) {
    for (auto& kind : item_)
      for (uint16_t& i : kind) i = i < kNoItem ? i : kNoItem;
    if (st_ == kItems) return to(kRows);
    return n_unnamed_ = n_locked_ = 0, got_ = false, asks_n_ = 0, to(kPartsIn);
  }
  waits_ = "the Rytm";
  if (asked_ && now - asked_at_ < kAskUs) return;
  if (++asks_n_ > kAskMost) return fail("the Rytm did not say which patterns and kits it has: try again");
  const uint8_t make = st_ == kItemsIn ? make_[at_ / 16][at_ % 16] : 0;
  const uint8_t m[6] = {'I', 'G', (uint8_t)(at_ / 16), (uint8_t)(at_ % 16 * 8), (uint8_t)(make & 15), (uint8_t)(make >> 4)};
  asked_ = exb_tell(m, sizeof m) == 0, asked_at_ = now;
}
bool Bundles::box_kit(int k, const uint8_t* set, uint64_t now) {
  if (kit_asked_ != k) kit_asked_ = k, asked_ = kit_said_ = false, asks_n_ = 0;
  if (kit_said_) return kit_asked_ = -1, asks_n_ = 0, true;
  waits_ = "the Rytm";
  if (asked_ && now - asked_at_ < kAskUs) return false;
  if (++asks_n_ > kAskMost) return fail("the Rytm did not answer for a kit's OUT settings: try again"), false;
  uint8_t m[3 + ins_text::kKitBytes] = {'I', 'K', (uint8_t)k};
  if (set) memcpy(m + 3, set, ins_text::kKitBytes);
  return asked_ = exb_tell(m, set ? (int)sizeof m : 3) == 0, asked_at_ = now, false;
}

// ---- export: each as the file 0.5.3 has, gathered in io_ and put onto the end of kExtra
bool Bundles::room(uint32_t n, uint64_t now) {
  if (back_) {
    back_ = false;
    if (!ok("the card did not take the bundle")) return false;
    extra_n_ += in_, in_ = 0;
  }
  if (kIo - in_ >= n) return true;
  ran(exb_file_append(kExtra, io_, (int)in_), now);
  return false;
}
bool Bundles::extra(const char* name, int kind, const char* format, int ver, uint32_t n) {
  const int e = man_.add(name, kind);
  if (e < 0) return fail("too many files for one bundle"), false;
  Entry& x = man_.e[e];
  src_[e] = kInExtra, end_at_[e] = extra_n_ + in_, x.size = n, x.fmt_ver = ver, in_ += n;
  txt::copy(x.fmt, sizeof x.fmt, format);
  if (kind == kSeq && ver > man_.sqp) man_.sqp = ver;
  return true;
}
void Bundles::kits_out(uint64_t now) {                // at_ -1: the project's, for the kits without
  if (sub_ == kit_texts::kKitTexts) ++at_, sub_ = 0;
  for (; at_ >= 0 && at_ < 128 && item(kKitKind, at_) == kNoItem; ++at_) {}
  if (at_ == 128) return to(kSeqs), got_ = false, void();
  if (!room(kit_texts::kText, now)) return;
  const auto w = (kit_texts::What)sub_;
  const int key = kit_texts::key(w);
  if (w == kit_texts::kInserts && at_ < 0) ins_text::kit_clear();
  if (w == kit_texts::kInserts && at_ >= 0 && !box_kit(at_, nullptr, now)) return;
  int n = at_ < 0 ? exb_rec_get(0, key, rec, sizeof rec) : exb_rec_item_get(kKitScope, item(kKitKind, at_), key, rec, sizeof rec);
  if (n <= 0 && n != -2 && w == kit_texts::kInserts && !ins_text::kit_plain()) {   // the Rytm has some of its own: beside the project's
    n = exb_rec_get(0, key, rec, sizeof rec);
    if (n < 0 && n != -2) n = 0;
  } else if (!n) {
    n = -1;
  }
  if (n == -2) return (void)(waits_ = "the project is being read");
  ++sub_;
  if (n < 0) return;
  const int len = n > (int)sizeof rec ? 0 : kit_texts::text(w, rec, n, (char*)io_ + in_, kit_texts::kText);
  if (!len) return warn("settings of a kit are a newer Sidecar's and not in the bundle");
  char name[40];
  txt::Out o(name, sizeof name);
  o.raw("project/").raw(kit_texts::kName[w]);
  if (at_ >= 0) o.raw("/k"), three(&o, at_ + 1);
  extra(o.raw(".txt").b, kProject, kit_texts::kName[w], kit_texts::kFormat[w], (uint32_t)len);
}
void Bundles::patterns_out(uint64_t now) {
  if (!got_) {
    for (; at_ < 128 && item(kPatternKind, at_) == kNoItem; ++at_) {}
    if (at_ < 128) return seq_engine::begin(at_, item(kPatternKind, at_)), got_ = true, void();
  }
  if (at_ == 128) {
    if (!room(kit_texts::kText, now)) return;
    const int n = exb_rec_get(0, kit_texts::key(kit_texts::kTracks), rec, sizeof rec);
    if (n == -2) return (void)(waits_ = "the project is being read");
    const int len = n > 0 && n <= (int)sizeof rec ? kit_texts::text(kit_texts::kTracks, rec, n, (char*)io_ + in_, kit_texts::kText) : 0;
    if (len && !extra("project/seq/tracks.txt", kProject, kit_texts::kName[kit_texts::kTracks], 1, (uint32_t)len)) return;
    if (n > 0 && !len) warn("the sequencer's settings are a newer Sidecar's and not in the bundle");
    return (void)++at_;
  }
  if (at_ > 128) {                                    // what is left in io_
    if (room(kIo, now)) to(kSongs), got_ = false;
    return;
  }
  if (!sub_) {
    const int r = seq_engine::load();
    if (r < 0) waits_ = "the project is being read";
    if (!r) sub_ = 1;
    return;
  }
  if (!room(seq_engine::kFile, now)) return;
  if (seq_engine::locked()) {
    warn("a pattern is a newer Sidecar's and not in the bundle");
  } else if (const int n = seq_engine::pack(io_ + in_, seq_engine::kFile)) {
    char name[40];
    txt::Out o(name, sizeof name);
    o.raw("project/seq/p"), three(&o, at_), o.raw(".sqp");
    if (!extra(name, kSeq, "sqp", io_[in_ + 4], (uint32_t)n)) return;
  }
  ++at_, sub_ = 0, got_ = false;
}
void Bundles::songs_out(uint64_t now) {               // the takes stay where they are: the mod's folder of the project
  if (!got_) {
    if (!back_) {
      char p[card::kPath];
      txt::Out o(p, sizeof p);
      o.raw("songs/").raw(key_);
      return (void)ran(exb_file_list(p, off_, page_, 16), now);
    }
    back_ = false;
    if (code_ && code_ != EXB_DONE_ABSENT) return fail("the card cannot be read");
    left_ = code_ ? 0 : (uint32_t)len_, got_ = true, sub_ = 0;
  }
  for (; sub_ < (int)left_; ++sub_) {
    const struct exb_file& f = page_[sub_];
    off_ = f.at + 1;
    if (f.dir || f.name[0] == '.' || !txt::ends_nocase(f.name, ".json") || !f.size) continue;
    char name[kName];
    txt::Out o(name, sizeof name);
    o.raw("project/songs/").raw(f.name);
    if (o.full || !name_ok(name) || f.size > 0xFFFFFFFFull) {
      warn("a song is not in the bundle: its name or its size");
      continue;
    }
    const int e = man_.add(name, kSong);
    if (e < 0) return fail("too many files for one bundle");
    src_[e] = kSongFile, man_.e[e].size = (uint32_t)f.size, man_.e[e].fmt_ver = man_.song = 1;
    txt::copy(man_.e[e].fmt, sizeof man_.e[e].fmt, "song");
  }
  if (left_ == 16) return (void)(got_ = false);
  to(kTakes);
}
void Bundles::takes_out() {                           // what the sampler recorded for this project and nothing names
  struct exb_project p;
  if (!others_ || exb_project(&p)) return total();
  if (!idx_->whole) return (void)(waits_ = "the card is being read");
  char folder[card::kPath] = "/shared/Samples/";
  sampler::safe_name(p.name[0] ? p.name : "Sidecar", folder + strlen(folder), 40);
  const size_t n = strlen(folder);
  for (int k = 0; k < 128; ++k, ++at_) {
    if (at_ == idx_->files) return total();
    const char* path = idx_->f[at_].path;
    if (!txt::starts_nocase(path, folder) || path[n] != '/') continue;
    int depth = 0;
    bool hidden = false;
    for (const char* s = path + n; *s; ++s)
      if (*s == '/') ++depth, hidden |= s[1] == '.';
    if (hidden || depth > kFolderDepth || (idx_->f[at_].flags & card::kUnreadable)) continue;
    if (!idx_->hashed(at_) || idx_->f[at_].size == ~0ull) return idx_->hash_soon(at_), waits_ = "the card is being read", void();
    if (idx_->f[at_].size > 0xFFFFFFFFull) continue;
    if (add_file(at_, kTake) < 0) return;
  }
}

// ---- import: first what each entry is, and whether it can be read
bool Bundles::song_name(const Entry& x) {
  const char* b = tail(x.name, "project/songs/");
  return b && b[0] != '.' && !txt::find(b, '/') && txt::ends_nocase(b, ".json") && strlen(b) - 5 < (size_t)kSongName && x.size;
}
Bundles::Part Bundles::part_of(const Entry& x, int* what, int* k) {
  *what = 0, *k = -1;
  const char* s = tail(x.name, "project/");
  if (!s) return pNone;
  if (x.kind == kSong) return song_name(x) ? pSong : pUnread;
  if (x.kind != kProject && x.kind != kSeq) return pNone;
  if (const char* q = tail(s, "seq/")) {
    if (txt::same(q, "tracks.txt")) return *what = kit_texts::kTracks, pTracks;
    if (txt::ends_nocase(q, ".sqs") || txt::ends_nocase(q, ".prv")) return pCopy;
    *k = numbered(q, 'p', ".sqp");
    return *k >= 0 && *k < 128 ? pPattern : pUnread;
  }
  if (tail(s, "kits/")) return pCopy;
  for (int w = 0; w < kit_texts::kKitTexts; ++w) {
    const char* q = tail(s, kit_texts::kName[w]);
    if (!q) continue;
    *what = w;
    if (txt::same(q, ".txt")) return pKit;            // the project's, for the kits without
    if (*q != '/') continue;
    *k = numbered(q + 1, 'k', ".txt") - 1;
    return *k >= 0 && *k < 128 ? pKit : pUnread;
  }
  return pUnread;
}
bool Bundles::part_text(int e, uint64_t now) {
  const Entry& x = man_.e[e];
  if (got_) return true;
  if (!back_) return ran(exb_file_read(file_, x.data, io_, (int)x.size), now), false;
  back_ = false;
  if (code_ || (uint32_t)len_ != x.size) return fail("the bundle cannot be read"), false;
  return got_ = true;
}
void Bundles::look_parts(uint64_t now) {
  if (!at_ && !back_ && !got_) {
    n_patterns_ = n_kits_ = n_songs_ = n_sends_ = n_decays_ = n_copies_ = n_unread_ = 0, tracks_in_ = outs_left_ = false;
    memset(make_, 0, sizeof make_), memset(part_, pNone, sizeof part_), memset(kits_seen_, 0, sizeof kits_seen_);
  }
  for (int n = 0; n < 32; ++n, ++at_, got_ = false) {
    if (at_ == man_.n) return got_ = false, to(kGroups);
    const Entry& x = man_.e[at_];
    int w, k;
    Part p = part_of(x, &w, &k);
    bool some = true;                                 // read this step: enough for one
    if (p == pNone || text_known(x)) continue;
    if (p == pKit || p == pTracks || p == pPattern) {
      if (!x.size || x.size > (uint32_t)(p == pPattern ? seq_engine::kFile : kit_texts::kText)) {
        p = pUnread, some = false;
      } else {
        if (!part_text(at_, now)) return;
        if (p == pPattern) seq_engine::begin(k, -1);
        if (p == pPattern ? !seq_engine::unpack(io_, (int)x.size) : !kit_texts::record((kit_texts::What)w, (const char*)io_, x.size, rec)) p = pUnread;
        if (p == pKit && w == kit_texts::kInserts) {
          n_sends_ += (ins_text::left & ins_text::kSends) != 0, n_decays_ += (ins_text::left & ins_text::kDecays) != 0;
          outs_left_ |= k < 0 && !ins_text::kit_plain();
        }
      }
    } else {
      some = false;
    }
    part_[at_] = p;
    if (p == pPattern) ++n_patterns_, make_[kPatternKind][k / 8] |= (uint8_t)(1u << k % 8);
    if (p == pKit && k >= 0) make_[kKitKind][k / 8] |= (uint8_t)(1u << k % 8);
    if (const int bit = k < 0 ? 128 : k; p == pKit && !(kits_seen_[bit / 8] >> bit % 8 & 1)) ++n_kits_, kits_seen_[bit / 8] |= (uint8_t)(1u << bit % 8);
    n_songs_ += p == pSong, n_copies_ += p == pCopy, n_unread_ += p == pUnread, tracks_in_ |= p == pTracks;
    if (some) return got_ = false, ++at_, void();
  }
}

// ... then, last of all, into the records and the folder. A record is refused for want of room, or while the project is being
// loaded again: then project() comes and starts this over
void Bundles::refused(uint64_t now) {
  if (++asks_n_ > kRefusedMost) return fail("no room for the project's records. Load the project again to take the import back");
  waits_ = "the project is being read", retry_at_ = now + kSettleUs;
}
void Bundles::parts_in(uint64_t now) {
  for (int n = 0; n < 256 && at_ < man_.n && (part_[at_] == pNone || part_[at_] > pSong); ++n) ++at_;
  if (at_ == man_.n) return to(kAgain);
  const Entry& x = man_.e[at_];
  int w, k;
  const Part p = (Part)part_[at_];
  if (p == pNone || p > pSong) return;
  part_of(x, &w, &k);
  if (p == pSong) return song_in(at_, now);
  if (p == pPattern) return pattern_in(at_, k, now);
  if (p == pKit && k >= 0 && item(kKitKind, k) == kNoItem) return ++n_unnamed_, ++at_, void();
  if (sub_) {                                         // its record is written: the Rytm's part of its INSERT settings
    if (!box_kit(k, kit_in_, now)) return;
    return got_ = false, sub_ = 0, ++at_, void();
  }
  if (!part_text(at_, now)) return;
  const int len = kit_texts::record((kit_texts::What)w, (const char*)io_, x.size, rec), key = kit_texts::key((kit_texts::What)w);
  if (len && (k < 0 ? exb_rec_put(0, key, rec, len) : exb_rec_item_put(kKitScope, item(kKitKind, k), key, rec, len))) return refused(now);
  asks_n_ = 0;
  if (w == kit_texts::kInserts && k >= 0) return memcpy(kit_in_, &ins_text::kit, sizeof kit_in_), sub_ = 1, void();
  got_ = false, ++at_;
}
void Bundles::pattern_in(int e, int k, uint64_t now) {   // over what the project has there: only the records that differ are written
  if (item(kPatternKind, k) == kNoItem) return ++n_unnamed_, ++at_, void();
  if (!part_text(e, now)) return;
  if (!sub_) return seq_engine::begin(k, item(kPatternKind, k)), sub_ = 1, void();
  const int r = sub_ == 1 ? seq_engine::load() : sub_ == 2 ? 0 : seq_engine::save();
  if (r > 0) return;
  if (r < 0 && sub_ == 1) return (void)(waits_ = "the project is being read");
  if (r < 0) return refused(now);
  if (sub_ == 1 && seq_engine::locked()) ++n_locked_, sub_ = 3;
  if (sub_ == 2) seq_engine::unpack(io_, (int)man_.e[e].size);
  if (++sub_ > 3) sub_ = 0, got_ = false, ++at_, asks_n_ = 0;
}
// A take into the project's folder, under its own name; where another has that, under the next number that is free
void Bundles::song_in(int e, uint64_t now) {
  const Entry& x = man_.e[e];
  enum { kWipe = 0, kCopy, kPut, kSame, kDrop };
  char to_[card::kPath], tmp[card::kPath];            // written beside the takes: only a write makes folders, a move does not
  txt::Out(tmp, sizeof tmp).raw("songs/").raw(key_).raw("/.import");
  const char* own = tail(x.name, "project/songs/");
  const int stem = (int)strlen(own) - 5;
  txt::Out o(to_, sizeof to_);
  o.raw("songs/").raw(key_).ch('/');
  const bool take = stem == 8 && txt::starts(own, "take-") && old::digit(own[5]) && old::digit(own[6]) && old::digit(own[7]);
  if (!song_no_) o.raw(own);
  else if (take) o.raw("take-"), three(&o, song_no_), o.raw(".json");
  else txt::copy(to_ + o.n, sizeof to_ - (size_t)o.n, own, (size_t)stem), o.n += stem, o.ch('-').num((uint32_t)song_no_).raw(".json");
  if (sub_ == kWipe) {                                // what an import that was cut short left there
    if (!back_) return (void)ran(exb_job(EXB_JOB_DELETE, tmp, nullptr), now);
    return back_ = reading_ = appending_ = false, off_ = 0, song_no_ = 0, sub_ = kCopy, void();
  }
  if (sub_ == kCopy) {
    if (back_) {
      back_ = false;
      if (code_ || (reading_ && (uint32_t)len_ != want_)) return fail(reading_ ? "the bundle cannot be read" : "the card did not take the songs. Import again");
      if (!reading_) off_ += want_;
      reading_ = !reading_;
      if (!reading_) return (void)(appending_ = true);
    }
    if (appending_) return (void)(appending_ = !ran(exb_file_append(tmp, io_, (int)want_), now));
    if (off_ == x.size) return sub_ = kPut, song_no_ = 0, void();
    want_ = x.size - off_ < kSongBite ? x.size - off_ : kSongBite;
    reading_ = ran(exb_file_read(file_, x.data + off_, io_, (int)want_), now);
    return;
  }
  if (!back_) {
    if (sub_ == kPut) ran(exb_job(EXB_JOB_MOVE, tmp, to_), now);
    else if (sub_ == kSame) ran(exb_file_hash(to_, sum_), now);
    else ran(exb_job(EXB_JOB_DELETE, tmp, nullptr), now);
    return;
  }
  back_ = false;
  if (sub_ == kPut && code_ == EXB_DONE_EXISTS) return (void)(sub_ = kSame);
  if (sub_ == kSame && (code_ || memcmp(sum_, x.sha, 32))) {
    if (!song_no_ && take) song_no_ = (own[5] - '0') * 100 + (own[6] - '0') * 10 + own[7] - '0';
    if (++song_no_ > 999) return fail("the project has too many songs");
    return (void)(sub_ = kPut);
  }
  if (sub_ == kSame) return (void)(sub_ = kDrop);     // the project has it already
  if (!ok("the card did not take the songs. Import again")) return;
  ++at_, sub_ = kWipe;
}
void Bundles::again_all() {
  static const uint8_t m[2] = {'B', 'R'};
  for (; at_ < 2; ++at_) {
    const int to_ = part(at_ ? req::kModulation : req::kPlay);
    if (to_ >= 0 && exb_send(to_, EXB_EV_MSG, 0, 0, m, sizeof m, 0)) return (void)(waits_ = "the sequencer");
  }
  txt::Out o(msg_, sizeof msg_);
  o.raw("imported into ").raw(name_).raw(": ").num((uint32_t)n_put_).raw(" files written, ").num((uint32_t)n_reuse_).raw(" already on the card. ");
  if (n_unnamed_ + n_locked_) o.num((uint32_t)(n_unnamed_ + n_locked_)).raw(" patterns or kit settings did not go in. ");
  o.raw("Save the project on the Rytm to keep it; load it again to take the import back.");
  finish(pDone);
}

}  // namespace bundle
