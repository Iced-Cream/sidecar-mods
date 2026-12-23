// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/files_page.h - LIBRARY's side of the web page's Files section (upstream's web-next, Library > Files):
// upstream's fsweb.cpp over the runtime's file jobs, on the card's shared folder. The page's "/" is that folder, so its
// "/Samples" is "/shared/Samples".
//
//   GET /fs/ls?path=P            {"path","entries":[{"n","d":0|1,"s":bytes,"t":"YYYY-MM-DD HH:MM","ro":0|2},..],"more":0|1}
//                                "t" of a take's folder is from its name: the Expander has no clock (takes.h)
//   POST /fs/del?path=P          a file, or an empty folder
//   POST /fs/mkdir?path=P[&p=1]  p: no matter if it is there
//   POST /fs/mv?path=P&to=P
//                                each answered "<code> <words>", as upstream's
//
// Upstream's /fs/get and /fs/put do not come here: the page has the runtime's own (../../web/src/files.ts).
// One request at a time, each a job or a few. A file is changed only when Sidecar wrote it or may (D10): the runtime says.
#pragma once
#include "../common/web.h"
#include "index.h"
#include "takes.h"
#include "text.h"

namespace files_page {

constexpr int kAsks = 6;          // a page sends two at a time
constexpr int kPage = 64, kBite = 8;
constexpr int kMost = 1024;       // of a folder's entries (upstream: 256)
constexpr int kText = 160 * 1024;

inline bool kept(const char* p) {   // Sidecar's own folders: their contents may go
  return txt::same_nocase(p, "/shared") || txt::same_nocase(p, "/shared/Samples") || txt::same_nocase(p, "/shared/Bundles") ||
         txt::same_nocase(p, "/shared/Recordings") || txt::same_nocase(p, "/shared/JUNO") || txt::same_nocase(p, "/shared/DX7");
}
inline bool others(const char* p) {   // the mods' private folders: not the page's
  char a[13];
  txt::copy(a, sizeof a, p);
  return txt::same_nocase(a, "/shared/mods") && (!p[12] || p[12] == '/');
}

class FilesPage {
 public:
  void (*moved)(void* ctx, const char* path);   // a file or folder came there or went
  void* ctx;

  void init(card::Index* idx) { idx_ = idx, n_ = 0, job_ = 0, at_ = kIdle; }

  static int hex(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
  // A query's value as a name on the card. False: not a path of the page's (upstream's path_ok)
  static bool path_of(const char* v, int n, char out[card::kPath]) {
    int k = 7;
    memcpy(out, "/shared", 8);
    for (int i = 0; i < n; ++i) {
      int c = (uint8_t)v[i];
      if (c == '+') c = ' ';
      if (c == '%') {
        if (i + 2 >= n || hex(v[i + 1]) < 0 || hex(v[i + 2]) < 0) return false;
        c = hex(v[i + 1]) * 16 + hex(v[i + 2]), i += 2;
      }
      if (c < 0x20 || c == 0x7F || c == '\\' || c == ':' || k + 1 >= card::kPath) return false;
      if (k == 7 && c != '/') return false;
      if (c == '/' && k > 7 && out[k - 1] == '/') return false;
      if (c == '.' && out[k - 1] == '.' && (k < 9 || out[k - 2] == '/')) return false;
      out[k++] = (char)c;
    }
    if (k > 7 && out[k - 1] == '/') --k;   // ("/" is the shared folder)
    out[k] = 0;
    return n > 0;
  }
  static bool mine(const web::Msg& m) {
    for (int k = 0; k + 4 <= m.n && m.text[k] != '?'; ++k)
      if (!memcmp(m.text + k, "/fs/", 4)) return true;
    return false;
  }
  void ask(web::Page* web, const web::Msg& m) {
    if (n_ == kAsks) return (void)web->result(m, 503, "the Library is busy");
    Ask& a = asks_[n_];
    a.m = m, a.m.text = nullptr, a.any = false, a.path[0] = a.to[0] = 0, a.what = kNothing;   // (the text is the event's)
    static const struct { const char* s; What w; } kOps[] = {{"GET /fs/ls", kList}, {"POST /fs/del", kDelete},
                                                             {"POST /fs/mkdir", kFolder}, {"POST /fs/mv", kMove}};
    int at = 0;
    for (const auto& o : kOps) {
      const int k = (int)strlen(o.s);
      if (m.n >= k && !memcmp(m.text, o.s, (size_t)k) && (m.n == k || m.text[k] == '?')) a.what = o.w, at = k;
    }
    if (a.what == kNothing) return (void)web->result(m, 404, "not in the Library");
    bool good = true;
    for (++at; at < m.n && m.text[at] != '\n';) {
      int end = at;
      while (end < m.n && m.text[end] != '&' && m.text[end] != '\n') ++end;
      const char* v = m.text + at;
      const int n = end - at;
      if (n >= 5 && !memcmp(v, "path=", 5)) good &= path_of(v + 5, n - 5, a.path);
      else if (n >= 3 && !memcmp(v, "to=", 3)) good &= path_of(v + 3, n - 3, a.to);
      else if (n == 3 && !memcmp(v, "p=1", 3)) a.any = true;
      at = end + 1;
    }
    if (!a.path[0] && a.what == kList) txt::copy(a.path, sizeof a.path, "/shared");
    a.bad = !good || !a.path[0] || (a.what == kMove && !a.to[0]);
    ++n_;
  }
  void closed(int page) {   // what is under way is finished, with nobody to tell
    int kept_n = 0;
    for (int i = 0; i < n_; ++i)
      if (asks_[i].m.page != page || (i == 0 && at_ != kIdle)) asks_[kept_n++] = asks_[i];
    n_ = kept_n;
  }
  bool done(const struct exb_event& e) {   // EXB_EV_DONE: false: not its job
    if (job_ <= 0 || e.a != (uint32_t)job_) return false;
    job_ = 0, code_ = (int)e.b, got_ = e.b ? 0 : (int)e.n;
    return true;
  }

  void step(web::Page* web, uint64_t now) {
    if (!n_ || job_ > 0 || (at_ == kIdle && web->busy())) return;   // (the text is the last answer's until that is sent)
    const Ask& a = asks_[0];
    if (at_ == kIdle) return begin(web, a);
    if (a.what == kList) return list(web, a);
    const bool there = at_ == kLooked && !code_, absent = code_ == EXB_DONE_ABSENT;
    switch (a.what) {
      case kDelete:
        if (at_ == kLooked) {
          if (there && got_) return say(web, 409, "the folder is not empty");
          if (!there && !absent && code_ != EXB_DONE_BAD) return failed(web);
          return start(web, kLast, exb_job(EXB_JOB_DELETE, a.path, nullptr));   // (a file is no folder: not "there")
        }
        if (code_) return failed(web);
        idx_->touched(a.path, false, now);
        moved(ctx, a.path);
        return say(web, 200, "deleted");
      case kFolder: {
        if (there) return say(web, a.any ? 200 : 409, "exists");
        // The runtime makes a folder only with a file in it: one is written, and goes again
        char p[card::kPath + 8];
        txt::copy(p, card::kPath, a.path), memcpy(p + strlen(p), "/.new", 6);
        if (at_ == kLooked) return start(web, kMade, exb_file_write(p, "", 0));
        if (at_ == kMade && !code_) return start(web, kLast, exb_job(EXB_JOB_DELETE, p, nullptr));
        return code_ ? failed(web) : say(web, 200, "made");
      }
      default:
        if (code_) return failed(web);
        idx_->renamed(a.path, a.to, now);
        moved(ctx, a.path), moved(ctx, a.to);
        return say(web, 200, "renamed");
    }
  }
  bool working() const { return n_ && job_ <= 0 && at_ != kIdle; }   // a step has work now
  bool waiting() const { return n_ && job_ <= 0; }

 private:
  enum What : uint8_t { kNothing, kList, kDelete, kFolder, kMove };
  enum At : uint8_t { kIdle, kLooked, kMade, kLast, kListed };   // what the job that ended was
  struct Ask {
    web::Msg m;
    What what;
    bool any, bad;
    char path[card::kPath], to[card::kPath];
  };

  void next() {
    at_ = kIdle, --n_;
    for (int i = 0; i < n_; ++i) asks_[i] = asks_[i + 1];
  }
  void say(web::Page* web, int code, const char* words) {
    o_ = txt::Out(text_, sizeof text_);
    o_.num((uint32_t)code).ch(' ').raw(words);
    web->answer(asks_[0].m, text_, o_.n);
    next();
  }
  void failed(web::Page* web) {
    switch (code_) {
      case EXB_DONE_ABSENT: return say(web, 404, "no such file");
      case EXB_DONE_EXISTS: return say(web, 409, "the new name exists");
      case EXB_DONE_DENIED: return say(web, 403, "not Sidecar's: a computer or another mod put it on the card, so change it there");
      case EXB_DONE_BUSY: return say(web, 409, "it is being written now: try again");
      case EXB_DONE_NO_ROOM: return say(web, 507, "no room on the card");
      case EXB_DONE_BAD: return say(web, 400, "the card does not take that name");
      default: return say(web, 500, "the card did not do it");
    }
  }
  void start(web::Page* web, At at, int job) {
    if (job <= 0) return say(web, 500, "the card is busy: try again");
    job_ = job, at_ = at;
  }
  void look(web::Page* web, const char* path, uint32_t from, int n, At at) { start(web, at, exb_file_list(path, from, page_, n)); }
  void begin(web::Page* web, const Ask& a) {
    if (a.bad) return say(web, 400, "bad path");
    if (others(a.path) || (a.to[0] && others(a.to))) return say(web, 404, "no such path");
    if (a.what == kList) {
      o_ = txt::Out(text_, sizeof text_ - 32);
      o_.raw("{\"path\":").json(a.path[7] ? a.path + 7 : "/").raw(",\"entries\":[");
      count_ = 0, from_ = 0;
      return look(web, a.path, 0, kPage, kListed);
    }
    if ((a.what != kFolder && kept(a.path)) || (a.what == kMove && kept(a.to))) return say(web, 403, "kept: the Sidecar's own folder (its contents can go)");
    if (a.what == kMove) return start(web, kLast, exb_job(EXB_JOB_MOVE, a.path, a.to));
    look(web, a.path, 0, 1, kLooked);
  }
  void list(web::Page* web, const Ask& a) {
    if (code_) return code_ == EXB_DONE_ABSENT || code_ == EXB_DONE_BAD ? say(web, 404, "no such folder") : failed(web);
    bool more = false;
    for (int k = 0; k < kBite && from_ < got_ && !more; ++k) {
      const struct exb_file& x = page_[from_];
      char full[card::kPath + sizeof x.name];
      txt::copy(full, card::kPath, a.path);
      const size_t n = strlen(full);
      full[n] = '/', memcpy(full + n + 1, x.name, strlen(x.name) + 1);
      if (!others(full)) {
        const int was = o_.n;
        if (count_) o_.ch(',');
        o_.raw("{\"n\":").json(x.name).raw(",\"d\":").num(x.dir ? 1 : 0).raw(",\"s\":").num64(x.size).raw(",\"t\":\"");
        when(x.dir && txt::same_nocase(a.path, TAKES_FOLDER) ? takes::made(x.name, x.time) : x.time), o_.raw("\",\"ro\":").num(x.dir && kept(full) ? 2 : 0).ch('}');
        if (o_.full || count_ == kMost) more = true, o_.back(was);
        else ++count_;
      }
      if (!more) ++from_;
    }
    if (!more && from_ < got_) return;
    if (!more && got_ == kPage) {
      const uint32_t at = page_[got_ - 1].at + 1;
      from_ = 0;
      return look(web, a.path, at, kPage, kListed);
    }
    o_.cap = (int)sizeof text_;
    o_.raw("],\"more\":").num(more ? 1 : 0).ch('}');
    web->answer(a.m, text_, o_.n);
    next();
  }
  void when(uint32_t t) {   // upstream's fat_time: nothing for no date
    const uint32_t d = t >> 16, mo = d >> 5 & 15, day = d & 31, h = t >> 11 & 31, mi = t >> 5 & 63;
    if (!mo || mo > 12 || !day || h > 23 || mi > 59) return;
    o_.num(1980 + (d >> 9));
    two('-', mo), two('-', day), two(' ', h), two(':', mi);
  }
  void two(char before, uint32_t v) { o_.ch(before).ch((char)('0' + v / 10)).ch((char)('0' + v % 10)); }

  card::Index* idx_;
  Ask asks_[kAsks];
  int n_, job_, code_, got_, from_, count_;
  At at_;
  struct exb_file page_[kPage];
  txt::Out o_{text_, sizeof text_};
  char text_[kText];
};

}  // namespace files_page
