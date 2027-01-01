// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/bundles.cpp - see bundles.h.
#include "bundles.h"

#include "files_page.h"
#include "old_presets.h"

namespace bundle {
namespace {
using Row = pools::Entry;
using pools::kInstr;
using pools::kLists;
using Item = ::bundle::Entry;                         // of the archive

constexpr uint32_t kSumBite = 32768, kShaBite = 4096;  // bytes a step: 20 us on a PC at most
constexpr int kScan = 4096;                           // characters of an .sfz
constexpr uint32_t kRetryUs = 50000, kPollUs = 20000;
constexpr int kTries = 200;
const char kPart[] = "library/bundle/part", kShared[] = "/shared/Bundles/", kEnding[] = ".sidecar.zip";
const char* const kNames[kLists] = {"SAMPLES", "WAVETABLES", "INSTRUMENTS"};
const char* const kFormats[] = {"samplepool", "wtpool", "instpool", "poolused", "juno", "fm", "slots", "slotnotes", "fxslots"};
const char* const kEntryNames[] = {"project/samples.pool.txt", "project/wavetables.pool.txt", "project/instruments.pool.txt",
                                   "project/pool-used.txt", "project/juno.txt", "project/fm.txt",
                                   "project/slots.txt", "project/slots.inf", "project/fxslots.txt"};
constexpr int kUsedText = 3, kPresetText = 4, kSlotText = 6, kNoteText = 7, kFxText = 8;

uint32_t least(uint64_t a, uint64_t b) { return (uint32_t)(a < b ? a : b); }
bool is_file(int kind) { return kind == kSample || kind == kTake || kind == kSfz; }
bool in_project(int kind) { return kind == kPool || kind == kProject || kind == kSong || kind == kSeq; }
int text_of(const char* name) {
  for (int w = 0; w <= kFxText; ++w)
    if (txt::same(name, kEntryNames[w])) return w;
  return -1;
}
void in_shared(char out[card::kPath], const char* path) {   // (it fits: the caller has looked)
  memcpy(out, "/shared", 7), txt::copy(out + 7, card::kPath - 7, path);
}
bool too_long(const char* path) { return strlen(path) + 7 >= (size_t)card::kPath; }
void hex(txt::Out* o, const uint8_t* d, int n) {
  for (int i = 0; i < n; ++i) o->ch("0123456789abcdef"[d[i] >> 4]).ch("0123456789abcdef"[d[i] & 15]);
}
void two(txt::Out* o, uint32_t v) { o->ch((char)('0' + v / 10 % 10)).ch((char)('0' + v % 10)); }
bool zeros(const uint8_t* d) {
  for (int k = 0; k < 32; ++k)
    if (d[k]) return false;
  return true;
}
void staged(char out[40], int k) {
  txt::Out o(out, 40);
  o.raw(kFolder).ch('/').num((uint32_t)k);
}
}  // namespace

bool text_known(const Entry& x) { return text_of(x.name) >= 0; }
void Bundles::init(pools::Pools* l, presets::Lists* p, user::Slots* u, card::Index* i) {   // (the memory comes zeroed)
  lists_ = l, pre_ = p, um_ = u, idx_ = i, waits_ = "";
}

// ---- the jobs
bool Bundles::ran(int h, uint64_t now) {
  if (h > 0) return job_ = h, tries_ = 0, true;
  retry_at_ = now + kRetryUs;                         // (too many jobs)
  if (++tries_ >= kTries) fail("the card is busy: try again");
  return false;
}
bool Bundles::done(const struct exb_event& e) {
  if (rd_.done(e)) return true;
  if (job_ <= 0 || e.a != (uint32_t)job_) return false;
  job_ = 0, back_ = true, code_ = (int)e.b, len_ = (int)e.n;
  return true;
}
void Bundles::halt() {
  if (job_ > 0) exb_job_cancel(job_);                 // (the memory is this instance's again)
  if (rd_.st == inst::Reader::kCard && rd_.job > 0) exb_job_cancel(rd_.job);
  job_ = 0, back_ = false, rd_.st = inst::Reader::kIdle, rd_.job = 0;
}
bool Bundles::ok(const char* what) {
  if (!code_) return true;
  return fail(code_ == EXB_DONE_NO_ROOM ? "no room on the card" : what), false;
}
void Bundles::finish(Phase p) {
  phase_ = p, waits_ = "", tries_ = 0, retry_at_ = 0;
  to(kTidy);
}
void Bundles::fail(const char* a, const char* b, const char* c) {
  if (phase_ == pFailed) return;
  if (st_ == kRowsIn && !dry_ && got_) lists_->old_done();
  halt();
  txt::Out o(msg_, sizeof msg_);
  o.raw(a).raw(b).raw(c);
  finish(pFailed);
}
void Bundles::project() {
  if (st_ == kIdle || st_ == kTidy) return;
  struct exb_project p;
  if (exb_project(&p) || p.id != id_) return fail("another project was loaded on the Rytm");
  if ((st_ == kRowsIn && !dry_) || (st_ > kRowsIn && st_ <= kAgain)) halt(), to(kRowsIn), got_ = false;   // (its records are read again: once more)
}
void Bundles::sum(uint32_t most) {
  const uint32_t n = least(left_, most);
  crc_ = core::lib::crc32(crc_, io_ + in_, n);
  in_ += n, left_ -= n, off_ += n, done_ += n;
}
void Bundles::warn(const char* w) {
  for (int i = 0; i < n_warn_; ++i)
    if (txt::same(warn_[i], w)) return;
  if (n_warn_ < 4) txt::copy(warn_[n_warn_++], sizeof warn_[0], w);
}

// ---- export: the lists as text, and the files they name
void Bundles::begin_export(uint32_t epoch, bool takes) {
  man_.clear();
  others_ = takes, extra_n_ = 0, n_locked_ = 0;
  memset(src_, kInText, sizeof src_), memset(make_, 0, sizeof make_);
  importing_ = false, epoch_ = epoch, dos_ = dos_time(epoch);
  text_n_ = 0, list_ = row_ = 0, file_[0] = msg_[0] = 0, bytes_ = 0, n_warn_ = 0;
  if (epoch) {
    txt::Out o(man_.created, sizeof man_.created);
    const uint32_t d = dos_ >> 16;
    o.num(1980 + (d >> 9)).ch('-'), two(&o, d >> 5 & 15), o.ch('-'), two(&o, d & 31), o.ch('T');
    two(&o, epoch / 3600 % 24), o.ch(':'), two(&o, epoch / 60 % 60), o.ch(':'), two(&o, epoch % 60), o.ch('Z');
  }
  txt::copy(man_.clock, sizeof man_.clock, epoch ? "browser" : "none");
  txt::copy(man_.sidecar, sizeof man_.sidecar, "0.5.3 on Expander"), txt::copy(man_.board, sizeof man_.board, "pi");
  txt::copy(man_.rytm_name, sizeof man_.rytm_name, name_), txt::copy(man_.key, sizeof man_.key, key_);
  phase(pCollect, 0), to(kSweep);
}
// Where a reference's file is, once its content is known: *at -1 it is not there. 0: not known yet
int Bundles::need(const char* path, const uint8_t* sha, uint64_t size, int* at) {
  const card::State s = idx_->resolve(sha, size, path, at);
  if (*at < 0) return !idx_->whole || s == card::kPending ? (waits_ = "the card is being read", 0) : 1;
  const card::File& f = idx_->f[*at];
  if (f.flags & card::kUnreadable) return *at = -1, 1;
  if (!idx_->hashed(*at) || f.size == ~0ull) return idx_->hash_soon(*at), waits_ = "the card is being read", 0;
  if (f.size > 0xFFFFFFFFull) return fail("too big for a bundle: ", f.path + 7), 0;
  return 1;
}
int Bundles::add_file(int at, int kind) {             // its entry, -1 failed
  const card::File& f = idx_->f[at];
  char name[kName] = "files";
  txt::copy(name + 5, sizeof name - 5, f.path + 7);
  int e = man_.find(name);
  if (e >= 0) return e;
  if ((e = man_.add(name, kind)) < 0 || !man_.add_path(e, f.path + 7)) return fail("too many files for one bundle"), -1;
  memcpy(man_.e[e].sha, f.sha, 32), man_.e[e].size = (uint32_t)f.size, src_[e] = kOnCard;
  return e;
}
void Bundles::missing(const char* path) {
  for (int i = 0; i < man_.n_missing; ++i)
    if (txt::same_nocase(man_.missing[i], path)) return;
  man_.add_missing(path);
}
void Bundles::reference(txt::Out* o, const uint8_t* sha, uint64_t size, const char* path) {
  if (sha) hex(o, sha, 32);
  else o->ch('-');
  o->ch(' ').num64(size).ch(' ').raw(path);
}
bool Bundles::text_entry(const char* name, const char* format) {   // what was written from text_at_ on
  const bool pool = text_of(name) <= kUsedText;
  const int e = man_.add(name, pool ? kPool : kProject);
  if (e < 0) return fail("too many files for one bundle"), false;
  end_at_[e] = text_at_, man_.e[e].size = text_n_ - text_at_, man_.e[e].fmt_ver = 1;
  txt::copy(man_.e[e].fmt, sizeof man_.e[e].fmt, format);
  if (pool) man_.add_format(format, 1);
  return true;
}
void Bundles::rows() {
  for (int b = 0; b < 16; ++b) {
    if (!lists_->ready() || !pre_->ready()) return (void)(waits_ = "the project is being read");
    if (list_ == kLists) return to(kUsed);
    const auto& l = lists_->l[list_];
    if (l.locked) return fail(kNames[list_], " is locked: ", l.why);
    if (!l.own) {                                     // (the template: 0.5.3 has no file then)
      ++list_, row_ = 0;
      continue;
    }
    if (row_ == pools::kCodes) {
      if (!text_entry(kEntryNames[list_], kFormats[list_])) return;
      ++list_, row_ = 0;
      continue;
    }
    txt::Out o(text_ + text_n_, (int)(kTexts - text_n_));
    if (!row_) text_at_ = text_n_, o.raw("#sidecar ").raw(kFormats[list_]).raw(" 1\n");
    const Row& x = lists_->e[list_][row_];
    int entry = -1;
    if (pools::row_of(row_) && x.type > pools::kOff) {
      char row[5];
      pools::row_text(row_, row);
      o.raw(row);
      if (!pools::has_file(x)) {
        o.raw(x.type == pools::kInput ? " input " : " builtin ").raw(x.name).ch('\n');
      } else {
        const bool sfz = x.type == pools::kInstrument;
        int at;
        if (!need(x.path, x.has_sha ? x.sha : nullptr, x.size, &at)) return;
        const card::File* f = at < 0 ? nullptr : &idx_->f[at];
        o.raw(sfz ? " instrument " : " sample ");
        reference(&o, x.has_sha ? x.sha : f ? f->sha : nullptr, x.size ? x.size : f ? f->size : 0, (f ? f->path : x.path) + 7);
        o.ch('\t');
        for (const char* s = x.name; *s; ++s) o.ch((uint8_t)*s < 0x20 ? ' ' : *s);
        if (!sfz && x.frames && x.rate) o.ch('\t').num(x.frames).ch(' ').num(x.ch).ch(' ').num(x.rate);
        o.ch('\n');
        if (!f) missing(x.path + 7);
        else if ((entry = add_file(at, sfz ? kSfz : kSample)) < 0) return;
        if (!sfz) entry = -1;
        else if (f) rd_.start(f->path);
      }
    }
    if (o.full) return fail("the project's lists are too long for a bundle");
    text_n_ += (uint32_t)o.n, ++row_, ++done_;
    if (entry >= 0) return to(kMembers), sub_ = entry, got_ = false, void();
  }
}
// An instrument's samples: its .sfz read as MULTISAMPLE's is, and their contents as they were last known
void Bundles::members(uint64_t now) {
  Item& x = man_.e[sub_];
  if (!rd_.ended()) return rd_.step(now);
  if (rd_.st == inst::Reader::kBad) return warn("an instrument could not be read: it is in the bundle without its samples"), to(kRows);
  if (!got_) {
    if (!back_) {
      char p[32];
      inst::sfz_name(x.sha, p);
      return (void)ran(exb_file_read(p, 0, kept_, sizeof kept_), now);
    }
    back_ = false, got_ = true;
    kept_n_ = !code_ && len_ >= 4 && kept_[0] == 'M' && kept_[1] == inst::kKeepVersion ? kept_[2] | kept_[3] << 8 : 0;
    if (kept_n_ != rd_.d.nsamples || len_ < 4 + kept_n_ * inst::kMember) kept_n_ = 0;
  }
  if ((int)off_ < rd_.len) {                          // does it name any from the card's root on
    int i = (int)off_, v, end;
    bool folder;
    if (absolute(rd_.text, rd_.len, &i, i + kScan, &v, &end, &folder)) x.abs_refs = true, i = rd_.len;
    return (void)(off_ = (uint32_t)i);
  }
  for (int k = 0; k < 4; ++k) {
    if (at_ == rd_.d.nsamples) return to(kRows);
    const uint8_t* was = at_ < kept_n_ ? kept_ + 4 + at_ * inst::kMember : nullptr;
    uint64_t size = 0;
    if (was && zeros(was)) was = nullptr;
    if (was) memcpy(&size, was + 32, 8);
    char p[card::kPath];
    int at = -1;
    if (rd_.path_of(at_, p) && !need(p, was, size, &at)) return;
    txt::Out o(text_ + text_n_, (int)(kTexts - text_n_));
    o.raw(" m ");
    if (at < 0) {
      reference(&o, was, size, rd_.sample[at_]), missing(rd_.sample[at_]);
    } else {
      const card::File& f = idx_->f[at];
      reference(&o, f.sha, f.size, f.path + 7);
      if (add_file(at, kSample) < 0) return;
    }
    o.ch('\n');
    if (o.full) return fail("the project's lists are too long for a bundle");
    text_n_ += (uint32_t)o.n, ++at_;
  }
}
void Bundles::used() {
  txt::Out o(text_ + text_n_, (int)(kTexts - text_n_));
  if (!at_) text_at_ = text_n_, o.raw("#sidecar poolused 1\n"), got_ = false;
  constexpr int kAll = kLists * pools::kCodes;
  for (int k = 0; k < 128 && at_ < 2 * kAll; ++k, ++at_) {   // the counts, then what is always in RAM, as 0.5.3
    const int l = at_ / pools::kCodes % kLists, c = at_ % pools::kCodes;
    char row[5];
    pools::row_text(c, row);
    if (at_ >= kAll) {
      if (pools::row_of(c) ? lists_->e[l][c].ram : !c && lists_->l[l].ram_all)
        o.raw("ram ").raw(pools::tag(l)).ch(' ').raw(c ? row : "*").ch('\n'), got_ = true;
      continue;
    }
    if (!lists_->used[l][c]) continue;
    o.raw(pools::tag(l)).ch(' ').raw(row).ch(' ').num(lists_->used[l][c]).ch('\n'), got_ = true;
  }
  if (o.full) return fail("the project's lists are too long for a bundle");
  text_n_ += (uint32_t)o.n;
  if (at_ < 2 * kAll) return;
  if (!got_) text_n_ = text_at_;
  else if (!text_entry(kEntryNames[kUsedText], kFormats[kUsedText])) return;
  to(kPresets);
}
void Bundles::slot_texts() {
  Manifest& m = man_;
  for (int w = kSlotText; w <= kFxText; ++w) {
    const int h = w == kFxText;
    if (um_->locked[h]) {
      warn("its user slots are not in the bundle: they are locked");
      continue;
    }
    if (!um_->holds(h)) continue;
    char* t = text_ + text_n_;
    const int cap = (int)(kTexts - text_n_);
    text_at_ = text_n_, text_n_ += (uint32_t)(w == kSlotText ? um_->map_text(t, cap) : h ? um_->fx_text(t, cap) : um_->notes_text(t, cap));
    if (text_n_ > text_at_ && !text_entry(kEntryNames[w], kFormats[w])) return;
  }
  for (int s = 0; s < user::kU && !um_->locked[0]; ++s) {   // named to who reads the manifest, as 0.5.3 does
    const rmp_slot_entry& e = um_->map.slot[s];
    if (!e.id[0]) continue;
    const int k = m.n_slots++;
    m.slots = 1, m.slot_no[k] = s + 1, m.slot_fp[k] = um_->notes.slot[s].fp;
    txt::copy(m.slot_id[k], sizeof m.slot_id[k], e.id), txt::copy(m.slot_name[k], sizeof m.slot_name[k], um_->offer[s].name);
    txt::Out o(m.slot_ver[k], sizeof m.slot_ver[k]);
    user::version_text(&o, e.version);
  }
}
void Bundles::preset_texts() {
  if (sub_ == presets::kKinds) {
    if (!um_->ready()) return (void)(waits_ = "the project is being read");
    slot_texts();
    if (st_ != kPresets) return;                      // (it failed)
    to(kKits), at_ = -1, in_ = 0;
    return;
  }
  if (!pre_->ready()) return (void)(waits_ = "the project is being read");
  const auto& l = pre_->l[sub_];
  if (l.locked) return fail(sub_ == presets::kJuno ? "JUNO's list is locked: " : "6-OP FM's list is locked: ", l.locked);
  if (!at_) text_at_ = text_n_;
  txt::Out o(text_ + text_n_, (int)(kTexts - text_n_));
  for (int k = 0; k < 4 && l.own && at_ < l.n; ++k, ++at_) {
    const presets::Row& r = l.row[at_];
    if (r.used && sub_ == presets::kJuno) {
      hex(&o, r.b, presets::kJunoBytes), o.ch('\t').raw(r.name);
    } else if (r.used) {
      hex(&o, r.md5, 16), o.ch('\t').num(r.voice).ch('\t').raw(r.name);
      if (r.have) hex(&o.ch('\t'), r.b, presets::kFmBytes);
    }
    o.ch('\n');
  }
  if (o.full) return fail("the project's lists are too long for a bundle");
  text_n_ += (uint32_t)o.n;
  if (l.own && at_ < l.n) return;
  if (text_n_ > text_at_ && !text_entry(kEntryNames[kPresetText + sub_], kFormats[kPresetText + sub_])) return;
  ++sub_, at_ = 0;
}
void Bundles::total() {
  uint64_t all = 0;
  for (int e = 0; e < man_.n; ++e) all += man_.e[e].size;
  if (all + (uint64_t)(man_.n + 1) * 2 * kAlign > kMost) return fail("too big for one bundle: the limit is 4 GB");
  bytes_ = all, phase(pHash, all), to(kSum);
}
void Bundles::source(int e, char p[card::kPath], uint32_t* base) const {
  const Item& x = man_.e[e];
  *base = 0;
  if (src_[e] == kOnCard) return in_shared(p, man_.path[x.first]);
  if (src_[e] == kInExtra) return *base = end_at_[e], txt::copy(p, card::kPath, kExtra);
  txt::Out o(p, card::kPath);
  o.raw("songs/").raw(key_).raw(txt::last(x.name, '/'));
}
void Bundles::changed(const Item& x) {
  if (!x.paths) return fail(x.name, " changed during the export: export again");
  char p[card::kPath];
  in_shared(p, man_.path[x.first]);
  idx_->touched(p, true, exb_now());
  fail(p + 7, " changed during the export: export again");
}
// Every entry's CRC-32, which stands before its bytes in the archive; a file's sha256 is the index's
void Bundles::sums(uint64_t now) {
  if (at_ == man_.n) return mw_.start(&man_, text_ + text_n_, kText), got_ = false, to(kHead);
  Item& x = man_.e[at_];
  const uint8_t src = src_[at_];
  if (src == kInText) {
    if (!off_) sh_.init(), x.crc = 0;
    const uint32_t n = least(x.size - off_, kShaBite);
    const char* t = text_ + end_at_[at_] + off_;
    x.crc = core::lib::crc32(x.crc, t, n), sh_.update(t, n);
    if ((off_ += n, done_ += n, off_) < x.size) return;
    sh_.final(x.sha), ++at_, off_ = 0;
    return;
  }
  if (back_) {
    back_ = false;
    if (code_ || (uint32_t)len_ != want_) return changed(x);
    in_ = 0, left_ = want_;
  }
  if (left_) {
    const uint32_t from = in_;
    sum(src == kOnCard ? kSumBite : kShaBite);
    if (src != kOnCard) sh_.update(io_ + from, in_ - from);
    return;
  }
  if (off_ == x.size && src != kOnCard) {
    if (!off_) sh_.init();
    sh_.final(x.sha);
  }
  if (off_ == x.size) return x.crc = off_ ? crc_ : 0, ++at_, off_ = crc_ = 0, void();
  if (!off_) crc_ = 0, sh_.init();
  char p[card::kPath];
  uint32_t base;
  source(at_, p, &base);
  want_ = least(x.size - off_, kIo);
  ran(exb_file_read(p, base + off_, io_, (int)want_), now);
}
void Bundles::head() {
  if (!got_) {
    for (int k = 0; k < 4 && !got_; ++k) {
      const int r = mw_.step();
      if (r < 0) return fail("too many files for one bundle");
      got_ = !r;
    }
    if (got_) memset(&self_, 0, sizeof self_), txt::copy(self_.name, sizeof self_.name, "manifest.json"), self_.size = mw_.len(), self_.kind = kProject;
    return;
  }
  const uint32_t n = least(self_.size - off_, kSumBite);
  self_.crc = core::lib::crc32(self_.crc, text_ + text_n_ + off_, n);
  if ((off_ += n) == self_.size) phase(pWrite, bytes_ + self_.size), to(kWrite), at_ = sub_ = -1, pos_ = 0, in_ = 0, headed_ = closing_ = appending_ = false;
}
bool Bundles::flush(uint64_t now) { return appending_ = ran(exb_file_append(kPart, io_, (int)in_), now); }
// io_ fills with headers, texts and files and goes onto the end of the archive when it is full
void Bundles::write(uint64_t now) {
  if (back_) {
    back_ = false;
    if (appending_) {
      appending_ = false;
      if (!ok("the card did not take the bundle")) return;
      pos_ += in_, in_ = 0;
      if (closing_) return bytes_ = pos_, to(kPlace);
    } else {
      if (code_ || (uint32_t)len_ != want_) return changed(man_.e[at_]);
      left_ = want_;
    }
  }
  if (left_) return sum(kSumBite);
  if (closing_) return (void)flush(now);
  const uint32_t room = kIo - in_;
  if (at_ < man_.n) {                                 // -1: the manifest
    Item& x = at_ < 0 ? self_ : man_.e[at_];
    if (!headed_) {
      if (room < (uint32_t)kLocal) return (void)flush(now);
      const int n = put_local(&x, pos_ + in_, dos_, io_ + in_);
      if (!n) return fail("too big for one bundle: the limit is 4 GB");
      return in_ += (uint32_t)n, headed_ = true, off_ = crc_ = 0, void();
    }
    const uint8_t src = at_ < 0 ? (uint8_t)kInText : src_[at_];
    if (off_ == x.size) {
      if (src != kInText && x.size && crc_ != x.crc) return changed(x);
      return headed_ = false, ++at_, void();
    }
    if (!room) return (void)flush(now);
    want_ = least(x.size - off_, room);
    if (src == kInText) {
      want_ = least(want_, kSumBite);
      memcpy(io_ + in_, text_ + (at_ < 0 ? text_n_ : end_at_[at_]) + off_, want_);
      return in_ += want_, off_ += want_, done_ += want_, void();
    }
    char p[card::kPath];
    uint32_t base;
    source(at_, p, &base);
    return (void)ran(exb_file_read(p, base + off_, io_ + in_, (int)want_), now);
  }
  if (sub_ < 0) cd_at_ = (uint32_t)(pos_ + in_), cd_n_ = 0;
  for (int k = 0; k < 8; ++k) {
    if (kIo - in_ < (uint32_t)kCentral) return (void)flush(now);
    if (sub_ == man_.n) {
      if (pos_ + in_ + kEnd > kMost) return fail("too big for one bundle: the limit is 4 GB");
      in_ += (uint32_t)put_end(man_.n + 1, cd_at_, cd_n_, io_ + in_), closing_ = true;
      return;
    }
    const uint32_t n = (uint32_t)put_central(sub_ < 0 ? self_ : man_.e[sub_], dos_, io_ + in_);
    in_ += n, cd_n_ += n, ++sub_;
  }
}
void Bundles::place(uint64_t now) {
  if (!back_) {
    txt::Out o(file_, sizeof file_);
    o.raw(kShared).raw(key_).ch(' ');
    if (epoch_) {
      const uint32_t d = dos_ >> 16;
      o.num(1980 + (d >> 9)), two(&o, d >> 5 & 15), two(&o, d & 31), o.ch('-'), two(&o, epoch_ / 3600 % 24), two(&o, epoch_ / 60 % 60);
      if (at_) o.ch(' ').num((uint32_t)at_ + 1);
    } else {
      o.num((uint32_t)(at_ + 1) / 100), two(&o, (uint32_t)(at_ + 1) % 100);
    }
    o.raw(kEnding);
    return (void)ran(exb_job(EXB_JOB_MOVE, kPart, file_), now);
  }
  back_ = false;
  if (code_ == EXB_DONE_EXISTS && at_ < 998) return (void)++at_;
  if (!ok("the bundle could not be put into the card's Bundles folder")) return;
  txt::Out o(msg_, sizeof msg_);
  o.raw(file_ + sizeof kShared - 1).raw(" is on the card.");
  if (man_.n_missing) o.raw(" Files that are not on the card, and not in it: ").num((uint32_t)man_.n_missing).ch('.');
  if (n_warn_) o.ch(' ').raw(warn_[0]).ch('.');
  finish(pDone);
}

// ---- import: the archive looked through
void Bundles::begin_import(const char* path) {
  man_.clear();
  importing_ = true, dry_ = true, text_n_ = 0, msg_[0] = 0, bytes_ = 0, n_warn_ = 0, prefix_ = 1;
  txt::copy(file_, sizeof file_, path);
  memset(copied_, 0, sizeof copied_);
  for (bool& h : has_) h = false;
  for (int& n : n_rows_) n = 0;
  phase(pVerify, 0), to(kFind);
}
void Bundles::find(uint64_t now) {
  if (st_ == kFind) {
    if (!back_) return (void)ran(exb_file_list("/shared/Bundles", off_, page_, 16), now);
    back_ = false;
    if (code_ && code_ != EXB_DONE_ABSENT) return fail("the card cannot be read");
    const int n = code_ ? 0 : len_;
    for (int i = 0; i < n; ++i)
      if (!page_[i].dir && txt::same_nocase(page_[i].name, file_ + sizeof kShared - 1)) return size_ = page_[i].size, bytes_ = size_, to(kTail);
    if (n < 16) return fail("no such bundle on the card");
    return (void)(off_ = page_[n - 1].at + 1);
  }
  if (!back_) {
    if (size_ < (uint64_t)kEnd) return fail("not a bundle (too short)");
    return (void)ran(exb_file_read(file_, size_ - kEnd, io_, kEnd), now);
  }
  back_ = false;
  const char* err = "";
  if (code_ || len_ != kEnd) return fail("the bundle cannot be read");
  if (!get_end(io_, size_, &dir_, &err)) return fail(err);
  if (dir_.size > (uint32_t)(kEntries + 1) * kCentral) return fail("too many entries for this Sidecar");
  to(kDir);
}
// The directory into text_, and behind it the manifest
void Bundles::directory(uint64_t now) {
  const char* err = "";
  if (st_ == kDir) {
    if (!back_) return dir_.size ? (void)ran(exb_file_read(file_, dir_.at, text_, (int)dir_.size), now) : fail("a damaged ZIP directory");
    back_ = false;
    if (code_ || (uint32_t)len_ != dir_.size) return fail("the bundle cannot be read");
    const int n = get_central((const uint8_t*)text_, dir_.size, dir_, &self_, &err);
    if (n < 0) return fail(err);
    if (!txt::same(self_.name, "manifest.json")) return fail("not a Sidecar bundle (manifest.json is not the first entry)");
    if (self_.size > kText || !self_.size) return fail("manifest: over 1 MB, or empty");
    Item next;
    cd_off_ = (uint32_t)n, end_at_[0] = dir_.at;
    if (dir_.n > 1) {
      if (get_central((const uint8_t*)text_ + n, dir_.size - cd_off_, dir_, &next, &err) < 0) return fail(err);
      if (next.local <= self_.local) return fail("the ZIP's entries are not in order");
      end_at_[0] = next.local;
    }
    return to(kFirst);
  }
  if (st_ == kFirst) {
    if (!back_) return (void)ran(exb_file_read(file_, self_.local, io_, (int)least(end_at_[0] - self_.local, kIo)), now);
    back_ = false;
    if (code_) return fail("the bundle cannot be read");
    if (!get_local(io_, (uint32_t)len_, end_at_[0], &self_, &err)) return fail(err);
    return crc_ = 0, got_ = false, to(kManText);
  }
  char* t = text_ + dir_.size;
  if (st_ == kManText) {
    if (!got_) {
      if (!back_) return (void)ran(exb_file_read(file_, self_.data, t, (int)self_.size), now);
      back_ = false;
      if (code_ || (uint32_t)len_ != self_.size) return fail("the bundle cannot be read");
      got_ = true;
    }
    const uint32_t n = least(self_.size - off_, kSumBite);
    crc_ = core::lib::crc32(crc_, t + off_, n);
    if ((off_ += n) < self_.size) return;
    if (crc_ != self_.crc) return fail("damaged: manifest.json");
    return mr_.start(t, self_.size, &man_), to(kRead);
  }
  for (int k = 0; k < 4; ++k) {
    const int r = mr_.step();
    if (r < 0) return fail(mr_.err);
    if (!r) return last_ = -1, want_ = self_.local, row_ = 0, to(kMatch);
  }
}
void Bundles::match() {                               // the directory's other entries are the manifest's
  const char* err = "";
  for (int k = 0; k < 8; ++k) {
    if (at_ == dir_.n - 1) {
      if (last_ >= 0) end_at_[last_] = dir_.at;
      if (cd_off_ != dir_.size) return fail("a damaged ZIP directory");
      if (row_ != man_.n) return fail("damaged: the manifest names files that are not in the bundle");
      return to(kTable);
    }
    Item x;
    const int n = get_central((const uint8_t*)text_ + cd_off_, dir_.size - cd_off_, dir_, &x, &err);
    if (n < 0) return fail(err);
    if (x.local <= want_) return fail("the ZIP's entries are not in order");
    if (last_ >= 0) end_at_[last_] = x.local;
    cd_off_ += (uint32_t)n, want_ = x.local, ++at_;
    if ((last_ = man_.find(x.name)) < 0) continue;    // (0.5.3 passes over it too)
    Item& e = man_.e[last_];
    if (e.data) return fail("damaged: twice in the bundle: ", x.name);
    if (e.size != x.size) return fail("damaged: ", x.name);
    if (!txt::starts(x.name, in_project(e.kind) ? "project/" : is_file(e.kind) ? "files/" : e.kind == kPackage ? "plugins/" : "rytm/"))
      return fail("an entry outside its folder: ", x.name);
    if (is_file(e.kind) && !e.paths) return fail("manifest: no card path for ", x.name);
    e.crc = x.crc, e.local = x.local, e.data = 1, ++row_;
  }
}
int Bundles::path_at(const char* path) const {
  int k = chain_[card::key_of(path) & 4095];
  while (k >= 0 && !txt::same_nocase(man_.path[k], path)) k = pl_[k].next;
  return k;
}
void Bundles::table() {
  if (!at_) memset(chain_, 0xFF, sizeof chain_);
  for (int k = 0; k < 32; ++k, ++at_) {
    if (at_ == man_.n_paths) return headed_ = false, phase(pVerify, 0), to(kCheck);
    if (path_at(man_.path[at_]) >= 0) return fail("manifest: a card path is named twice: ", man_.path[at_]);
    Place& p = pl_[at_];
    int16_t& c = chain_[card::key_of(man_.path[at_]) & 4095];
    p.group = p.literal = -1, p.act = kLeft, p.same = p.open = false, p.to[0] = 0;
    p.next = c, c = (int16_t)at_;
  }
}
// Every entry's bytes against its CRC-32, before anything is written; the lists' texts stay here, and their sha256 is
// looked at too (a file's is once it is on the card)
void Bundles::check(uint64_t now) {
  if (!total_)
    for (int e = 0; e < man_.n; ++e) total_ += man_.e[e].size;
  if (at_ == man_.n) return to(kTry), list_ = -1, next_text();
  Item& x = man_.e[at_];
  const int w = text_of(x.name);
  const bool sha = w >= 0 || in_project(x.kind);
  if (back_) {
    back_ = false;
    if (code_ || (uint32_t)len_ != want_) return fail("the bundle cannot be read");
    in_ = 0;
    if (!headed_) {
      const char* err = "";
      if (!get_local(io_, want_, end_at_[at_], &x, &err)) return fail(err, ": ", x.name);
      in_ = x.data - x.local;
      if (in_ > want_) return fail("damaged: ", x.name);
      headed_ = true, crc_ = 0, sh_.init();
      if (w >= 0) {
        if (x.size > kTexts - text_n_) return fail("too long for this Sidecar: ", x.name);
        has_[w] = true, text_off_[w] = text_n_, text_len_[w] = x.size, text_n_ += x.size;
      }
    }
    left_ = least(want_ - in_, x.size - off_);
  }
  if (left_) {
    const uint32_t from = off_, at = in_;
    sum(sha ? kShaBite : kSumBite);
    if (w >= 0) memcpy(text_ + text_off_[w] + from, io_ + at, off_ - from);
    if (sha) sh_.update(io_ + at, off_ - from);
    return;
  }
  if (headed_ && off_ == x.size) {
    if (sha) sh_.final(sum_);
    if (crc_ != x.crc || (sha && memcmp(sum_, x.sha, 32))) return fail("damaged: ", x.name);
    return headed_ = false, off_ = 0, ++at_, void();
  }
  want_ = headed_ ? least(x.size - off_, kIo) : least(end_at_[at_] - x.local, kIo);
  ran(exb_file_read(file_, headed_ ? x.data + off_ : x.local, io_, (int)want_), now);
}

// ---- where its files go: decided as upstream's decide()
// A sample=/X or default_path=/X of an .sfz from *at on, before `end`: where its value is
bool Bundles::absolute(const char* t, int n, int* at, int end, int* v, int* v_end, bool* folder) {
  if (end > n) end = n;
  for (; *at < end; ++*at) {
    const int i = *at;
    if ((t[i] != 's' && t[i] != 'd') || (i && t[i - 1] != ' ' && t[i - 1] != '\t' && t[i - 1] != '\n' && t[i - 1] != '>')) continue;
    *folder = t[i] == 'd';
    if (!txt::starts(t + i, *folder ? "default_path=" : "sample=")) continue;
    int a = i + (*folder ? 13 : 7);
    while (a < n && (t[a] == ' ' || t[a] == '\t')) ++a;
    if (a >= n || t[a] != '/') continue;
    int b = a;                                        // to the line's end, or the next opcode (names may hold spaces)
    for (; b < n && t[b] != '\n' && t[b] != '\r'; ++b) {
      if (t[b] != ' ') continue;
      int c = b + 1;
      while (c < n && t[c] != ' ' && t[c] != '=' && t[c] != '\n') ++c;
      if (c < n && t[c] == '=') break;
    }
    while (b > a && t[b - 1] == ' ') --b;
    return *v = a, *v_end = b, true;
  }
  return false;
}
void Bundles::groups(uint64_t now) {                  // an instrument moves together with the samples it names relatively
  for (int k = 0; k < 256 && at_ < man_.n && !got_ && !back_ && man_.e[at_].kind != kSfz; ++k) ++at_;
  if (at_ == man_.n) return to(kLook);
  const Item& x = man_.e[at_];
  if (x.kind != kSfz) return;
  if (!got_) {
    if (!back_) {
      for (int j = 0; j < x.paths; ++j) pl_[x.first + j].group = (int16_t)at_;
      if (!x.size || x.size > (uint32_t)inst::kText || too_long(man_.path[x.first])) return (void)++at_;
      return (void)ran(exb_file_read(file_, x.data, rd_.text, (int)x.size), now);
    }
    back_ = false;
    if (code_ || (uint32_t)len_ != x.size) return fail("the bundle cannot be read");
    rd_.len = len_, rd_.at = 0, rd_.job = 0, rd_.d.err[0] = 0, rd_.text[len_] = 0, rd_.st = inst::Reader::kLook;
    in_shared(rd_.path, man_.path[x.first]);
    return off_ = 0, sub_ = 0, got_ = true, void();
  }
  if (x.abs_refs && off_ < x.size) {                  // a sample it names from the root on goes its own way
    int i = (int)off_, v, end;
    bool folder;
    if (absolute(rd_.text, rd_.len, &i, i + kScan, &v, &end, &folder)) {
      char p[kCardPath];
      txt::copy(p, sizeof p, rd_.text + v, (size_t)(end - v));
      const int k = folder ? -1 : path_at(p);
      if (k >= 0) pl_[k].literal = (int16_t)at_;
      i = end;
    }
    return (void)(off_ = (uint32_t)i);
  }
  if (!rd_.ended()) return rd_.step(now);
  for (int n = 0; n < 8; ++n, ++sub_) {
    if (rd_.st == inst::Reader::kBad || sub_ == rd_.d.nsamples) return rd_.st = inst::Reader::kIdle, got_ = false, ++at_, void();
    const int k = path_at(rd_.sample[sub_]);
    if (k >= 0 && pl_[k].group < 0 && pl_[k].literal != at_) pl_[k].group = (int16_t)at_;
  }
}
void Bundles::look() {                                // what the card has of it
  if (!idx_->whole) return (void)(waits_ = "the card is being read");
  for (int n = 0; n < 8; ++n) {
    while (at_ < man_.n && (!is_file(man_.e[at_].kind) || sub_ == man_.e[at_].paths)) ++at_, sub_ = 0;
    if (at_ == man_.n) return to(kSort);
    const Item& x = man_.e[at_];
    Place& p = pl_[x.first + sub_];
    const char* path = man_.path[x.first + sub_];
    char full[card::kPath] = "/shared/Samples/";
    p.act = kLeft, p.same = p.open = false, p.to[0] = 0;
    if (!too_long(path)) {
      in_shared(full, path);
      const int at = idx_->find(full);
      if (at >= 0 && !(idx_->f[at].flags & card::kUnreadable) && (idx_->f[at].size == x.size || idx_->f[at].size == ~0ull)) {
        if (!idx_->hashed(at)) return idx_->hash_soon(at), waits_ = "the card is being read", void();
        p.same = !memcmp(idx_->f[at].sha, x.sha, 32);
      }
      p.open = at < 0 && txt::starts(full, "/shared/Samples/");
    }
    if (!p.same && p.group < 0) {
      const int c = idx_->find_sha(x.sha, full);
      if (c >= 0) txt::copy(p.to, sizeof p.to, idx_->f[c].path);
    }
    ++sub_;
  }
}
void Bundles::under(char* out, const char* path) const {
  txt::Out o(out, card::kPath);
  o.raw("/shared/Samples/Projects/").raw(key_);
  if (prefix_ > 1) o.ch(' ').num((uint32_t)prefix_);
  o.raw(path);
}
void Bundles::sort() {                                // an instrument a step
  for (int k = 0; k < 256 && at_ < man_.n && man_.e[at_].kind != kSfz; ++k) ++at_;
  if (at_ == man_.n) return n_put_ = n_reuse_ = n_moved_ = n_left_ = 0, new_bytes_ = old_bytes_ = 0, to(kPlan);
  if (man_.e[at_].kind != kSfz) return;
  bool all = !copied_[at_];
  size_t longest = 0;
  for (int k = 0; k < man_.n_paths; ++k) {
    if (pl_[k].group != at_) continue;
    all = all && (pl_[k].same || pl_[k].open);
    const size_t n = strlen(man_.path[k]);
    if (n > longest) longest = n;
  }
  char p[card::kPath];
  under(p, "");
  fits_[at_] = all ? 1 : strlen(p) + 4 + longest >= (size_t)card::kPath ? 2 : 0;
  ++at_;
}
void Bundles::plan() {
  for (int n = 0; n < 8; ++n) {
    while (at_ < man_.n && (!is_file(man_.e[at_].kind) || sub_ == man_.e[at_].paths)) ++at_, sub_ = 0;
    if (at_ == man_.n) return got_ = false, to(kChange);
    const Item& x = man_.e[at_];
    const int k = x.first + sub_;
    Place& p = pl_[k];
    const char* path = man_.path[k];
    char full[card::kPath] = "";
    if (!too_long(path)) in_shared(full, path);
    const int fits = p.group >= 0 ? fits_[p.group] : 0;
    if (fits == 2) {
      p.act = kLeft, ++n_left_, ++sub_;
      continue;
    }
    if (p.group >= 0 ? fits == 1 : p.same || (p.open && !p.to[0])) {
      p.act = p.same ? kReuse : kPut, txt::copy(p.to, sizeof p.to, full);
    } else if (p.group < 0 && p.to[0]) {
      p.act = kReuse;                                 // its content, elsewhere
    } else {
      char q[card::kPath], head_[card::kPath];
      under(head_, "");
      if (strlen(head_) + strlen(path) < sizeof q) {
        under(q, path);
      } else {                                        // a sample on its own may have any name: its row finds it by content
        txt::Out o(q, sizeof q);
        o.raw(head_).ch('/'), hex(&o, x.sha, 4), o.ch('-').num((uint32_t)k).raw(txt::last(path, '.') ? ".wav" : "");
        const char* dot = txt::last(path, '.');
        if (dot && strlen(dot) <= 5) o.back(o.n - 4), o.raw(dot);
      }
      const int at = idx_->find(q);
      p.act = kPut;
      if (at >= 0) {
        if (!idx_->hashed(at) && !(idx_->f[at].flags & card::kUnreadable)) return idx_->hash_soon(at), waits_ = "the card is being read", void();
        if (!idx_->hashed(at) || memcmp(idx_->f[at].sha, x.sha, 32) || (x.kind == kSfz && copied_[at_])) {   // another file has the name: another folder for all
          if (++prefix_ > 99) return fail("the card's Samples/Projects folder has other files of these names");
          return to(kLook);
        }
        p.act = kReuse;
      }
      txt::copy(p.to, sizeof p.to, q);
    }
    if (p.act == kPut) ++n_put_, new_bytes_ += x.size;
    else ++n_reuse_, old_bytes_ += x.size;
    n_moved_ += !txt::same_nocase(p.to, full);
    ++sub_;
  }
}
// An .sfz that names files from the root on: those that go elsewhere are named there. One the card has already is not
// changed, for others may use it: if a file it names goes elsewhere it is planned again, as a copy for the project
void Bundles::change(uint64_t now) {
  if (at_ == man_.n) return phase(pReady, 0), to(kReady);
  const Item& x = man_.e[at_];
  if (!sub_) new_len_[at_] = 0;
  if (x.kind != kSfz || !x.abs_refs || pl_[x.first].act == kLeft || !x.size || x.size > (uint32_t)inst::kText) return (void)++at_;
  const Place& own = pl_[x.first];
  if (!sub_) {
    if (!back_) return (void)ran(exb_file_read(file_, x.data, rd_.text, (int)x.size), now);
    back_ = false;
    if (code_ || (uint32_t)len_ != x.size) return fail("the bundle cannot be read");
    return rd_.text[x.size] = 0, sub_ = 1, off_ = 0, text_at_ = text_n_, got_ = false, sh_.init(), void();
  }
  if (sub_ == 1) {
    int i = (int)off_, v = 0, end = 0;
    bool folder = false;
    const bool found = absolute(rd_.text, (int)x.size, &i, i + kScan, &v, &end, &folder);
    const int plain = found ? v : i;
    char was[kCardPath], moved[kCardPath + card::kPath];
    const char* now_at = nullptr;
    if (found) {
      txt::copy(was, sizeof was, rd_.text + v, (size_t)(end - v));
      const int k = folder ? -1 : path_at(was);
      if (k >= 0 && pl_[k].act != kLeft) now_at = pl_[k].to + 7;
      else if (!txt::same_nocase(own.to + 7, man_.path[x.first])) {
        under(moved, "");
        txt::copy(moved + strlen(moved), sizeof moved - card::kPath, was), now_at = moved + 7;
      }
      if (now_at && txt::same(now_at, was)) now_at = nullptr;
    }
    if (now_at && own.act == kReuse) {
      if (!txt::same_nocase(now_at, was)) return again();
      now_at = nullptr;                               // (the card does not tell capitals apart)
    }
    const uint32_t a = (uint32_t)(plain - (int)off_), b = now_at ? (uint32_t)strlen(now_at) : (uint32_t)(found ? end - v : 0);
    if (a + b > kTexts - text_n_) return fail("too many instruments to change");
    memcpy(text_ + text_n_, rd_.text + off_, a), memcpy(text_ + text_n_ + a, now_at ? now_at : rd_.text + plain, b);
    text_n_ += a + b, got_ |= now_at != nullptr, off_ = (uint32_t)(found ? end : i);
    if (off_ >= x.size) sub_ = 2, off_ = 0;
    return;
  }
  const uint32_t all = text_n_ - text_at_, n = got_ ? least(all - off_, kShaBite) : 0;
  sh_.update(text_ + text_at_ + off_, n), off_ += n;
  if (got_ && off_ < all) return;
  if (got_) memcpy(old_sha_[at_], x.sha, 32), sh_.final(man_.e[at_].sha), new_off_[at_] = text_at_, new_len_[at_] = all;
  else text_n_ = text_at_;
  ++at_, sub_ = 0;
}

void Bundles::again() {
  for (int e = 0; e < at_; ++e)
    if (new_len_[e]) memcpy(man_.e[e].sha, old_sha_[e], 32), new_len_[e] = 0;
  copied_[at_] = 1, text_n_ = text_at_, got_ = false;
  to(kLook);
}

// ---- the import itself
bool Bundles::next_put() {                            // at_, sub_: the next file to be put on the card
  for (; at_ < man_.n; ++at_, sub_ = 0)
    if (is_file(man_.e[at_].kind))
      for (; sub_ < man_.e[at_].paths; ++sub_)
        if (pl_[man_.e[at_].first + sub_].act == kPut) return true;
  return false;
}
void Bundles::stage(uint64_t now) {                   // into the mod's own folder, and each looked at there
  if (!next_put()) return phase(pCommit, (uint64_t)n_put_), to(kMove);
  const Item& x = man_.e[at_];
  const uint32_t changed_n = new_len_[at_], size = changed_n ? changed_n : x.size;
  char name[40];
  staged(name, x.first + sub_);
  if (back_) {
    back_ = false;
    if (closing_) {
      closing_ = false;
      if (!ok("the card cannot be read")) return;
      if (memcmp(sum_, x.sha, 32)) return fail("damaged: ", x.name, " is not what the manifest says");
      return off_ = 0, got_ = false, ++sub_, void();
    }
    if (reading_) {
      if (code_ || (uint32_t)len_ != want_) return fail("the bundle cannot be read");
      reading_ = false, appending_ = true;
    } else {
      if (!ok("the card did not take the files")) return;
      off_ += want_, done_ += want_, got_ = true;
    }
  }
  if (appending_) return (void)(appending_ = !ran(exb_file_append(name, io_, (int)want_), now));
  if (!got_ && (changed_n || !size)) return want_ = size, (void)ran(exb_file_write(name, text_ + new_off_[at_], (int)size), now);
  if (off_ < size) return want_ = least(size - off_, kIo), reading_ = ran(exb_file_read(file_, x.data + off_, io_, (int)want_), now), void();
  closing_ = ran(exb_file_hash(name, sum_), now);
}
void Bundles::move(uint64_t now) {
  if (back_) {
    back_ = false;
    const char* path = pl_[man_.e[at_].first + sub_].to;
    if (code_ == EXB_DONE_EXISTS) return fail("another file has come to the card since: ", path + 7, ". Import again");
    if (!ok("the card did not take the files. Import again")) return;
    came(ctx, path);
    ++sub_, ++done_;
  }
  if (!next_put()) return phase(pLink, 0), dry_ = false, got_ = false, to(kRowsIn);
  char name[40];
  staged(name, man_.e[at_].first + sub_);
  ran(exb_job(EXB_JOB_MOVE, name, pl_[man_.e[at_].first + sub_].to), now);
}
void Bundles::next_text() {                           // list_: the next list the bundle has, kUsedText its used rows, kPresetText none
  ++list_, off_ = 0, head_seen_ = false, inst_ = -1;
  while (list_ < kPresetText && !has_[list_]) ++list_;
  if (list_ >= kLists) return;
  lines_.start(list_);
  if (dry_) return;
  Row none;
  memset(&none, 0, sizeof none);
  lists_->set_ram(list_, -1, false);
  for (int c = 0; c < pools::kCodes; ++c) {
    lists_->set_ram(list_, c, false);
    if (pools::row_of(c)) lists_->old_row(list_, c, none);
    lists_->used[list_][c] = 0;
  }
}
// The lists' texts, a few lines a step, as old_lists.cpp takes 0.5.3's files: first only to see that they can be read
void Bundles::rows_in(uint64_t now) {
  if (back_) back_ = false;                           // (an instrument's contents; not kept: they are learned again)
  if (!dry_ && !got_) {
    if (!lists_->ready() || !pre_->ready()) return (void)(waits_ = "the project is being read");
    lists_->old_wait(), got_ = true, list_ = -1;
    return next_text();
  }
  if (list_ == kPresetText) {
    if (dry_) {
      rmp_slot_entry fx[user::kFx];
      if (!slots_in(nullptr, fx)) return fail("the bundle's user slots cannot be read");
      return got_ = false, phase(pPlan, 0), to(kParts);
    }
    return lists_->old_done(), got_ = false, to(kPresetsIn);
  }
  const char *t = text_ + text_off_[list_], *format = kFormats[list_];
  const uint32_t len = text_len_[list_];
  for (int k = 0; k < 8; ++k) {
    if (off_ >= len) {
      if (inst_ >= 0 && keep(now)) return;
      if (!head_seen_ && list_ < kLists) return fail(kNames[list_], ": the bundle's list cannot be read");
      if (!dry_ && list_ < kLists) lists_->old_taken(list_), lists_->l[list_].undo = false;
      return next_text();
    }
    const char* s = t + off_;
    if (inst_ >= 0 && *s != ' ' && *s != '#' && *s != '\r' && *s != '\n') {
      if (keep(now)) return;
      continue;
    }
    char line[old::kLine];
    uint32_t n = 0;
    bool odd = false;
    const uint32_t cap = list_ < kLists ? old::kLine : old::kUsedLine;
    for (; off_ + n < len && s[n] != '\n' && n < cap + 1; ++n)
      odd |= (uint8_t)s[n] < 0x20 && s[n] != '\t' && !(s[n] == '\r' && (off_ + n + 1 == len || s[n + 1] == '\n'));
    off_ += n + 1;
    if (n && s[n - 1] == '\r') --n;
    const char* why = odd || n >= cap ? "it is damaged" : nullptr;
    if (!why) {
      txt::copy(line, sizeof line, s, n);
      if (!head_seen_) {
        head_seen_ = true, why = old::header(line, format);
      } else if (list_ == kUsedText) {
        int l, c;
        uint32_t count;
        const int r = old::used(line, &l, &c, &count);
        if (r < 0) why = "";
        if (r == 1 && !dry_ && has_[l]) lists_->old_used(l, c, count);
        if (r > 1 && !dry_ && has_[l]) lists_->set_ram(l, r == 3 ? -1 : c, true);
      } else {
        old::Line o;
        const int r = lines_.read(line, &o);
        if (r < 0) why = "it is damaged";
        else if (r) row_in(o);
      }
    }
    if (!why) continue;
    if (list_ == kUsedText) return next_text();       // (it matters little)
    return fail(kNames[list_], ": the bundle's list cannot be read: ", why);
  }
}
bool Bundles::keep(uint64_t now) {                    // an instrument's samples have all come: true: a job of it runs
  const int n = inst_n_;
  if (dry_ || !inst_has_ || !n || n > inst::kSamples) {
    if (!dry_) lists_->old_members(inst_, n);
    return inst_ = -1, false;
  }
  kept_[0] = 'M', kept_[1] = inst::kKeepVersion, kept_[2] = (uint8_t)n, kept_[3] = (uint8_t)(n >> 8);
  char p[32];
  inst::sfz_name(inst_sha_, p);
  if (ran(exb_file_write(p, kept_, 4 + n * inst::kMember), now)) lists_->old_members(inst_, n), inst_ = -1;
  return true;
}
void Bundles::row_in(const old::Line& o) {
  if (o.member) {
    if (inst_ >= 0 && inst_n_ < inst::kSamples) {
      uint8_t* m = kept_ + 4 + inst_n_ * inst::kMember;
      memset(m, 0, inst::kMember);
      if (o.has_sha) memcpy(m, o.sha, 32), memcpy(m + 32, &o.size, 8);
    }
    ++inst_n_;
    return;
  }
  if (dry_) return (void)++n_rows_[list_];
  Row e;
  memset(&e, 0, sizeof e);
  e.type = o.type, e.id = o.id, e.ch = o.ch, e.frames = o.frames, e.rate = o.rate, e.size = o.size, e.has_sha = o.has_sha;
  if (o.has_sha) memcpy(e.sha, o.sha, 32);
  txt::copy(e.name, sizeof e.name, o.name);
  if (pools::has_file(e)) {
    const int k = path_at(o.hint);
    if (k >= 0) {
      if (pl_[k].act == kLeft) return;
      txt::copy(e.path, sizeof e.path, pl_[k].to);
      if (!e.name[0]) {                               // (its name is its file's, which may be another now)
        const char* b = txt::last(o.hint, '/') + 1;
        const char* dot = txt::last(b, '.');
        txt::copy(e.name, sizeof e.name, b, dot ? (size_t)(dot - b) : strlen(b));
      }
      const int x = pl_[k].group;
      if (o.type == pools::kInstrument && x >= 0 && new_len_[x]) memcpy(e.sha, man_.e[x].sha, 32), e.has_sha = true, e.size = new_len_[x];
    } else if (too_long(o.hint)) {
      return;
    } else {
      in_shared(e.path, o.hint);
    }
  }
  if (!lists_->old_row(list_, o.code, e) || o.type != pools::kInstrument) return;
  inst_ = o.code, inst_n_ = 0, inst_has_ = e.has_sha;
  memcpy(inst_sha_, e.sha, 32);
}
// The user slots it has, read into both; an empty one is no slot. False: they cannot be read
bool Bundles::slots_in(rmp_slot_map* map, rmp_slot_entry fx[user::kFx]) const {
  rmp_slot_map m;
  char names[user::kFx][user::kName];
  memset(&m, 0, sizeof m), memset(fx, 0, sizeof(rmp_slot_entry) * user::kFx);
  if (has_[kSlotText] && !rmp_slots_parse(text_ + text_off_[kSlotText], text_len_[kSlotText], &m)) return false;
  if (map) *map = m;
  return !has_[kFxText] || user::Slots::parse_fx(text_ + text_off_[kFxText], (int)text_len_[kFxText], fx, names);
}
void Bundles::presets_in() {
  if ((sub_ < presets::kKinds && !pre_->ready()) || !um_->ready()) return (void)(waits_ = "the project is being read");
  if (sub_ == presets::kKinds) {
    if (has_[kSlotText] || has_[kNoteText])
      um_->take_map(text_ + text_off_[kSlotText], has_[kSlotText] ? (int)text_len_[kSlotText] : 0, text_ + text_off_[kNoteText], has_[kNoteText] ? (int)text_len_[kNoteText] : 0);
    if (has_[kFxText]) um_->take_fx(text_ + text_off_[kFxText], (int)text_len_[kFxText]);
    return asked_ = false, asks_n_ = 0, to(kItemsIn);
  }
  const int w = kPresetText + sub_;
  if (!has_[w]) return (void)++sub_;
  presets::Lists::List& x = pre_->l[sub_];
  if (!off_ && !got_) x.n = 0, got_ = true;
  const char* t = text_ + text_off_[w];
  const uint32_t len = text_len_[w];
  const int cap = sub_ == presets::kJuno ? old::kJunoLine : old::kPresetLine;
  for (int k = 0; k < 4; ++k) {
    if (off_ >= len || x.n == presets::kRows) return pre_->trim(sub_), pre_->touch(sub_), ++sub_, off_ = 0, got_ = false, void();
    char line[old::kPresetLine];
    int n = 0;
    uint32_t i = off_;
    for (; i < len && t[i] != '\n' && i - off_ < 4096; ++i)   // (what is past a line's most is dropped, as upstream)
      if (t[i] != '\r' && n < cap - 1) line[n++] = t[i];
    line[n] = 0, off_ = i + 1;
    old::preset_row(pre_, sub_, line);
  }
}

// ---- the page
bool Bundles::mine(const web::Msg& m) {
  for (int k = 0; k + 8 <= m.n && m.text[k] != '?' && m.text[k] != '\n'; ++k)
    if (!memcmp(m.text + k, "/bundle/", 8)) return true;
  return false;
}
void Bundles::ask(web::Page* web, const web::Msg& m) {
  if (n_asks_ == kAsks) return (void)web->result(m, 503, "the Library is busy");
  static const struct { const char* s; What w; } kOps[] = {
      {"GET /bundle/status", kStatus}, {"GET /bundle/plan", kShow}, {"POST /bundle/export", kExport},
      {"POST /bundle/verify", kVerify}, {"POST /bundle/import", kImport}, {"POST /bundle/cancel", kCancel}};
  Ask& a = asks_[n_asks_];
  a.m = m, a.m.text = nullptr, a.epoch = 0, a.takes = true, a.path[0] = 0;   // (the text is the event's)
  int at = 0;
  for (const auto& o : kOps) {
    const int k = (int)strlen(o.s);
    if (m.n >= k && !memcmp(m.text, o.s, (size_t)k) && (m.n == k || m.text[k] == '?' || m.text[k] == '\n')) a.what = o.w, at = k;
  }
  if (!at) return (void)web->result(m, 404, "not in the Library");
  while (at < m.n && m.text[at] != '\n') ++at;        // (what it takes is in the body)
  for (++at; at < m.n;) {
    int end = at;
    while (end < m.n && m.text[end] != '&') ++end;
    const char* v = m.text + at;
    if (end - at > 5 && !memcmp(v, "path=", 5) && !files_page::FilesPage::path_of(v + 5, end - at - 5, a.path)) a.path[0] = 0;
    if (end - at > 6 && end - at <= 16 && !memcmp(v, "epoch=", 6)) {
      uint64_t s = 0;
      for (int k = 6; k < end - at; ++k) s = old::digit(v[k]) ? s * 10 + (uint64_t)(v[k] - '0') : ~0ull >> 8;
      if (s >= 1600000000ull && s <= 4000000000ull) a.epoch = (uint32_t)s;
    }
    if (end - at == 7 && !memcmp(v, "takes=0", 7)) a.takes = false;
    at = end + 1;
  }
  ++n_asks_;
}
void Bundles::closed(int page) {
  int kept = 0;
  for (int i = 0; i < n_asks_; ++i)
    if (asks_[i].m.page != page) asks_[kept++] = asks_[i];
  n_asks_ = kept;
}
const char* Bundles::ask_now(What w, const char* path, uint32_t epoch, bool playing, bool takes) {
  const bool runs = this->runs();
  const char* no = nullptr;
  if (held && (w == kExport || w == kVerify || w == kImport)) {
    no = "the project's settings from 0.5.3 are being taken over: try again in a moment";
  } else if (w == kCancel && runs && st_ != kTidy) {
    if (st_ == kMove || st_ > kRowsIn || (st_ == kRowsIn && !dry_)) no = "too late: the files are being put in their places";
    else halt(), txt::copy(msg_, sizeof msg_, "cancelled"), finish(pCancelled);
  } else if (w == kCancel && st_ == kReady) {
    txt::copy(msg_, sizeof msg_, "cancelled"), finish(pCancelled);
  } else if (w == kExport || w == kVerify) {
    struct exb_project p;
    const size_t n = strlen(path);
    if (runs) no = "busy: wait for the end, or cancel";
    else if (exb_project(&p) || !lists_->ready() || !pre_->ready()) no = "no project is loaded yet";
    else if (w == kVerify && (!txt::starts(path, kShared) || n <= sizeof kShared + sizeof kEnding - 2 ||
                                   !txt::same_nocase(path + n - (sizeof kEnding - 1), kEnding) || txt::find(path + sizeof kShared - 1, '/')))
      no = "path=/Bundles/<name>.sidecar.zip expected";
    if (!no) {
      id_ = p.id, txt::copy(name_, sizeof name_, p.name);
      for (size_t k = strlen(name_); k && name_[k - 1] == ' ';) name_[--k] = 0;
      old::key_of_name(name_, key_);
      if (w == kExport) begin_export(epoch, takes);
      else begin_import(path);
    }
  } else if (w == kImport) {
    if (st_ != kReady) no = "look through a bundle first";
    else if (playing) no = "stop the Rytm first: the lists are changed";
    else if (!lists_->ready() || !pre_->ready()) no = "the project is being read: try again";
    for (int l = 0; !no && l < kLists; ++l)
      if (has_[l] && lists_->l[l].locked) no = "a list of this project is locked: see Pool";
    for (int k = 0; !no && k < presets::kKinds; ++k)
      if (has_[kPresetText + k] && pre_->l[k].locked) no = "a preset list of this project is locked";
    if (!no && !um_->ready()) no = "the project is being read: try again";
    if (!no && ((has_[kSlotText] && um_->locked[0]) || (has_[kFxText] && um_->locked[1]))) no = "the user slots of this project are locked";
    if (!no) phase(pStage, new_bytes_), to(kClear);
  }
  return no;
}
void Bundles::act(const Ask& a, bool playing, txt::Out* o) {
  if (a.what == kShow) return st_ == kReady ? plan_json(o) : status_json(o, "no import is planned");
  status_json(o, a.what == kStatus ? nullptr : ask_now(a.what, a.path, a.epoch, playing, a.takes));
}
Bundles::Shown Bundles::shown() const {
  Shown s = {(Phase)phase_, importing_, done_, total_, new_bytes_, old_bytes_, name_, msg_, waits_, man_.rytm_name[0] ? man_.rytm_name : man_.key, 0, 0};
  if (st_ != kReady) return s;
  rmp_slot_map map;
  rmp_slot_entry fx[user::kFx];
  slots_in(&map, fx);
  for (int k = 0; k < user::kAll; ++k) {
    const rmp_slot_entry& e = k < user::kU ? map.slot[k] : fx[k - user::kU];
    if (!e.id[0]) continue;
    s.slots |= 1u << k;
    if (um_->known.find(e.id, e.version, k >= user::kU) < 0) s.absent |= 1u << k;
  }
  return s;
}
void Bundles::status_json(txt::Out* o, const char* error) {
  static const char* const kPhases[] = {"IDLE", "COLLECT", "HASH", "WRITE", "VERIFY", "PLAN", "READY", "STAGE", "COMMIT", "LINK",
                                        "DONE", "FAILED", "CANCELLED"};
  o->raw(error ? "{\"ok\":false,\"error\":" : "{\"ok\":true");
  if (error) o->json(error);
  o->raw(",\"job\":").json(phase_ == pIdle ? "none" : importing_ ? "import" : "export").raw(",\"phase\":").json(kPhases[phase_]);
  o->raw(",\"done\":").num64(done_).raw(",\"total\":").num64(total_).raw(",\"key\":").json(key_);
  o->raw(",\"file\":").json(file_[0] ? file_ + 7 : "").raw(",\"msg\":").json(msg_).raw(",\"waiting\":").json(waits_);
  o->raw(",\"bytes\":").num64(bytes_).ch('}');
}
void Bundles::plan_json(txt::Out* o) {
  int old_lists = 0, packs = 0, rytm = 0, files = 0;
  for (int e = 0; e < man_.n; ++e) {
    const Item& x = man_.e[e];
    const int w = text_of(x.name);
    if (is_file(x.kind)) files += x.paths;
    else if (x.kind == kPackage) ++packs;
    else if (x.kind == kRytm) ++rytm;
    else if (x.kind == kPool) old_lists += w < 0;
  }
  o->raw("{\"ok\":true,\"bundle\":").json(file_ + 7).raw(",\"from\":{\"name\":").json(man_.rytm_name[0] ? man_.rytm_name : man_.key);
  o->raw(",\"key\":").json(man_.key).raw(",\"created\":").json(man_.created).raw(",\"sidecar\":").json(man_.sidecar);
  o->raw("},\"into\":").json(name_).raw(",\"new_bytes\":").num64(new_bytes_).raw(",\"reused_bytes\":").num64(old_bytes_);
  o->raw(",\"files\":{\"all\":").num((uint32_t)files).raw(",\"write\":").num((uint32_t)n_put_).raw(",\"reuse\":").num((uint32_t)n_reuse_);
  o->raw(",\"relocated\":").num((uint32_t)n_moved_).raw(",\"left_out\":").num((uint32_t)n_left_).raw("},\"lists\":[");
  bool first = true;
  for (int w = 0; w < kLists; ++w) {                  // [its name, its rows in the bundle, in the project now]
    if (!has_[w]) continue;
    o->raw(first ? "[" : ",[").json(kNames[w]).ch(',').num((uint32_t)n_rows_[w]).ch(',').num((uint32_t)(lists_->l[w].own ? lists_->count(w) : 0)).ch(']');
    first = false;
  }
  for (int k = 0; k < presets::kKinds; ++k) {
    if (!has_[kPresetText + k]) continue;
    uint32_t n = 0;                                   // (a line of 127 at most, with something in it)
    const char* t = text_ + text_off_[kPresetText + k];
    for (uint32_t i = 0; i < text_len_[kPresetText + k] && i < 64 * 1024; ++i) n += t[i] != '\n' && (!i || t[i - 1] == '\n');
    o->raw(first ? "[" : ",[").json(k == presets::kJuno ? "JUNO presets" : "6-OP FM presets").ch(',').num(n).ch(',').num((uint32_t)pre_->used(k)).ch(']');
    first = false;
  }
  o->raw("],\"parts\":{\"patterns\":").num((uint32_t)n_patterns_).raw(",\"kits\":").num((uint32_t)n_kits_).raw(",\"songs\":").num((uint32_t)n_songs_);
  o->raw(",\"sequencer\":").raw(tracks_in_ ? "true" : "false").raw("},\"not_yet\":{\"decays\":").num((uint32_t)n_decays_).raw(",\"outs\":").raw(outs_left_ ? "true" : "false");
  o->raw(",\"copies\":").num((uint32_t)n_copies_).raw(",\"unread\":").num((uint32_t)n_unread_);
  o->raw(",\"old_lists\":").num((uint32_t)old_lists).raw(",\"rytm\":").num((uint32_t)rytm).raw(",\"packages\":").num((uint32_t)packs);
  o->raw("},\"slots\":[");                          // [the slot, its plugin's id and version, whether that is installed here]
  rmp_slot_map map;
  rmp_slot_entry fx[user::kFx];
  slots_in(&map, fx), first = true;
  for (int s = 0; s < user::kAll; ++s) {
    const bool effect = s >= user::kU;
    const rmp_slot_entry& e = effect ? fx[s - user::kU] : map.slot[s];
    if (!e.id[0]) continue;
    o->raw(first ? "[" : ",[").raw(effect ? "\"UFX" : "\"U").num((uint32_t)(effect ? s - user::kU : s) + 1).raw("\",").json(e.id).raw(",\"");
    user::version_text(o, e.version), o->raw(um_->known.find(e.id, e.version, effect) >= 0 ? "\",true]" : "\",false]"), first = false;
  }
  int now = 0;
  for (int s = 0; s < user::kAll; ++s) now += um_->offer[s].state && (has_[s < user::kU ? kSlotText : kFxText]);
  o->raw("],\"slots_now\":").num((uint32_t)now).raw(",\"n_missing\":").num((uint32_t)man_.n_missing).raw(",\"missing\":[");
  for (int i = 0; i < man_.n_missing && i < 20; ++i) o->raw(i ? "," : "").json(man_.missing[i]);
  o->raw("]}");
}

// ---- the steps
void Bundles::step(web::Page* web, uint64_t now, bool playing) {
  if (n_asks_ && !web->busy()) {                      // (the text is the last answer's until that is sent)
    txt::Out o(answer_, sizeof answer_);
    act(asks_[0], playing, &o);
    web->answer(asks_[0].m, answer_, o.n);
    --n_asks_;
    for (int i = 0; i < n_asks_; ++i) asks_[i] = asks_[i + 1];
    return;
  }
  if (st_ == kIdle || st_ == kReady || job_ > 0 || now < retry_at_) return;
  waits_ = "";
  switch (st_) {
    case kTidy: case kSweep: case kClear:
      if (!back_) return (void)(ran(exb_job(EXB_JOB_DELETE, kFolder, nullptr), now));
      if (st_ == kSweep) to(kSettle), said_ = 0, asked_ = false, asks_n_ = 0;
      else if (st_ == kClear) to(kSettleIn), said_ = 0, asked_ = false, asks_n_ = 0;
      else to(kIdle);
      return;
    case kSettle: case kSettleIn: return settle(now);
    case kItems: case kItemsIn: return items(now);
    case kKits: return kits_out(now);
    case kSeqs: return patterns_out(now);
    case kSongs: return songs_out(now);
    case kTakes: return takes_out();
    case kParts: return look_parts(now);
    case kPartsIn: return parts_in(now);
    case kAgain: return again_all();
    case kRows: return rows();
    case kMembers: return members(now);
    case kUsed: return used();
    case kPresets: return preset_texts();
    case kSum: return sums(now);
    case kHead: return head();
    case kWrite: return write(now);
    case kPlace: return place(now);
    case kFind: case kTail: return find(now);
    case kDir: case kFirst: case kManText: case kRead: return directory(now);
    case kMatch: return match();
    case kTable: return table();
    case kCheck: return check(now);
    case kTry: case kRowsIn: return rows_in(now);
    case kGroups: return groups(now);
    case kLook: return look();
    case kSort: return sort();
    case kPlan: return plan();
    case kChange: return change(now);
    case kStage: return stage(now);
    case kMove: return move(now);
    case kPresetsIn: return presets_in();
    default: return;
  }
}
uint32_t Bundles::due(uint64_t now) const {
  if (st_ == kIdle || st_ == kReady || job_ > 0) return ~0u;
  if (now < retry_at_) return (uint32_t)(retry_at_ - now);
  if ((st_ == kMembers || st_ == kGroups) && rd_.st == inst::Reader::kCard && rd_.job > 0) return ~0u;
  return waits_[0] ? kPollUs : 0;
}

}  // namespace bundle
