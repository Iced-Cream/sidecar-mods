// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/pool_page.h - LIBRARY's side of the web page's Pool section (upstream's web-next, Library > Pool), over
// ../common/web.h: the answer to GET /pool, upstream's poolweb.cpp.
//
//   GET /pool?l=smp&b=0[&u=1]   -> {"st":{"ready","smp":{"n","locked","ro","why"},"wt":..,"inst":..},"ram":{..},
//                                   "unused":[bank * 128 + row,..],"warn":"..", (with u=1)
//                                   "bank":{"list","bank","locked","ro","count","rows":[[row,type,name,state,path,times
//                                   seen,voices,size,members,channels,always in RAM],..]}}
//
// Not told: the project's name (the runtime does not say it).
// A full bank is too much work for one step, so an answer is written a bite a step and sent when it is whole.
#pragma once
#include "../common/web.h"
#include "pools.h"
#include "text.h"
#include "voices.h"

namespace pool_page {

constexpr int kAsks = 8;                          // questions waiting; a page asks one every 2 s
constexpr int kRowsBite = 16, kCodesBite = 128;   // a step's work
// The longest answer: 127 rows of 380 characters (a name and a path of quotes only), 1016 unused rows of 5, and the head
constexpr int kText = 56 * 1024;

inline const char kHello[] = R"({"name":"Library","topics":["voices"],"commands":["voicepick","pool","lib","juno","fm","preset","um","rec","play","samp","asamp","mac","a4","a4ch","a4att","fxin","sdtest"],"paths":["/pool","/fs/ls","/fs/del","/fs/mkdir","/fs/mv","/lists","/presets","/um","/bundle/status","/bundle/plan","/bundle/export","/bundle/verify","/bundle/import","/bundle/cancel","/time"],"sections":["/tracks","/voices/voice","/library/pool","/library/files","/library/projects","/voices/presets","/voices/machines","/rec/recorder","/rec/takes","/rec/sample","/settings/audio"]})";

// The page names a card's file as 0.5.3 does, "/Samples/kick.wav" (pools.cpp on_card), and puts "/Samples/" before what
// a row shows when it is to be replaced: a row's path goes there without it, other folders' as they are
inline const char* for_page(const char* path) {
  if (txt::starts(path, "/shared/Samples/")) return path + 16;
  return txt::starts(path, "/shared/") ? path + 7 : path;
}

class PoolPage {
 public:
  void init() { n_ = 0, at_ = kIdle; }

  // A query of the page's. Refused in words when it is not one of these
  void ask(web::Page* web, const web::Msg& m) {
    char q[64];
    txt::copy(q, sizeof q, m.text, (size_t)m.n);
    if (!txt::starts(q, "GET /pool") || (q[9] && q[9] != '?')) return (void)web->result(m, 404, "not in the Library");
    if (n_ == kAsks) return (void)web->result(m, 503, "the Library is busy");
    Ask& a = asks_[n_++];
    a = {m, pools::kSamples, 0, false};
    a.m.text = nullptr;                           // (the event's)
    for (const char* p = q[9] ? q + 10 : q + 9; *p;) {
      const char* end = txt::find(p, '&');
      const int n = end ? (int)(end - p) : (int)strlen(p);
      if (n > 2 && p[1] == '=') value(&a, p[0], p + 2, n - 2);
      p += n + (end ? 1 : 0);
    }
  }
  void closed(int page) {
    if (n_ && asks_[0].m.page == page) at_ = kIdle;
    int kept = 0;
    for (int i = 0; i < n_; ++i)
      if (asks_[i].m.page != page) asks_[kept++] = asks_[i];
    n_ = kept;
  }

  // Once a step: a bite of the answer being written. The text is the last answer's until all of that is sent.
  void step(web::Page* web, const pools::Pools& l, const voices::Ram& ram) {
    if (!n_ || (at_ == kIdle && web->busy())) return;
    const Ask& a = asks_[0];
    if (at_ == kIdle) {
      o_ = txt::Out(text_, sizeof text_);
      l.status_json(&o_.raw("{\"st\":"));
      if (ram.budget_kb) {
        o_.raw(",\"ram\":{\"budget\":").num64((uint64_t)ram.budget_kb << 10).raw(",\"used\":").num64((uint64_t)ram.used_kb << 10);
        o_.raw(",\"tables\":0,\"entries\":").num(ram.ready).raw(",\"pct\":");
        o_.num((uint32_t)((uint64_t)ram.used_kb * 100 / ram.budget_kb)).ch('}');
      }
      if (a.unused) o_.raw(",\"unused\":[");
      at_ = a.unused ? 0 : kBank, first_ = true;
    } else if (at_ < kBank) {
      l.unused_json(a.list, at_, at_ + kCodesBite, &first_, &o_);
      if ((at_ += kCodesBite) == kBank) o_.raw("],\"warn\":\"").raw(pools::kUnusedWarning).ch('"');
    } else {
      if (at_ == kBank) l.bank_head(a.list, a.bank, &o_.raw(",\"bank\":")), first_ = true;
      const int r = at_ - kBank, end = r + kRowsBite < pools::kRows ? r + kRowsBite : (int)pools::kRows;
      l.bank_rows(a.list, a.bank, r, end, for_page, &first_, &o_);
      at_ = kBank + end;
      if (end == pools::kRows) {
        o_.raw("]}}");
        if (o_.full) web->result(a.m, 500, "the bank is too long to send");
        else web->answer(a.m, text_, o_.n);
        at_ = kIdle, --n_;
        for (int i = 0; i < n_; ++i) asks_[i] = asks_[i + 1];
      }
    }
  }
  bool writing() const { return at_ != kIdle; }
  bool waiting() const { return n_ > 0; }

 private:
  static constexpr int kIdle = -1, kBank = pools::kCodes;   // at_: the codes looked at for "unused", then kBank + row
  struct Ask {
    web::Msg m;
    int list, bank;
    bool unused;
  };
  static void value(Ask* a, char what, const char* v, int n) {   // as upstream: what it does not know is the first
    char t[8];
    txt::copy(t, sizeof t, v, (size_t)n);
    const int b = txt::lower(t[0]);
    if (what == 'l' && pools::list_of(t) >= 0) a->list = pools::list_of(t);
    else if (what == 'b') a->bank = b >= '0' && b <= '7' ? b - '0' : b >= 'a' && b <= 'h' ? b - 'a' : 0;
    else if (what == 'u') a->unused = b == '1';
  }

  Ask asks_[kAsks];
  int n_, at_;
  bool first_;
  txt::Out o_{text_, sizeof text_};
  char text_[kText];
};

}  // namespace pool_page
