// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/web.h - a control service's side of the messages with Sidecar's web page (../../web/README.md, "The
// channel"; the page's side is ../../web/src/channel.ts). Every message goes to every control service of the mod, so
// the first byte is the request number (requests.h) it is for or from.
//
//   In make():      page.init(req::kDisplay, R"({"name":"Display","topics":[],"commands":["brightness"],...})");
//   In each step, for each event:   web::Msg m;
//                   if (page.take(ev, &m)) { ... page.result(m, 200, ""); }
//                   and at its end: page.pump();
//
// A page's subscription ends when it closes: EXB_WEB_CLOSE still comes to the service, which drops it there (Topics).
// What is sent waits here while the runtime has no room and goes out in order. The text is not copied: it stays as it is
// until pump() has sent it (busy()). No allocation, and of the C library memcpy, memmove and memset only.
// pump() may ask for a wake, and an instance has one: a service with wakes of its own asks for them after it, no later than
// kAgainUs while busy().
#pragma once
#include <stdint.h>
#include <string.h>

#include "exb.h"

namespace web {

constexpr int kLogLine = 159;            // the runtime's log: the characters of a line
constexpr uint32_t kAgainUs = 2000;      // what the runtime has no room for yet: tried again

// A console line's answer goes to the runtime's log, where upstream's page looks for it. A long one is cut in the middle, in
// place: the page looks at both ends.
inline void log(char* text, int n) {
  if (n > kLogLine) memcpy(text + kLogLine - 59, "...", 3), memmove(text + kLogLine - 56, text + n - 56, 57);
  exb_log(text);
}

enum Kind : char { kCommand = 'c', kQuery = 'q', kSubscribe = 's', kUnsubscribe = 'u' };

struct Msg {
  int page;           // the open page (EXB_EV_WEB's a)
  int id;             // the request's, 0 for a subscription: goes back with the answer
  Kind kind;
  const char* text;   // "brightness=50", "GET /lists?x=1\n<body>", "voices 250" (topic, ms, and a strip if any); no 0 at its end
  int n;
};

class Page {
 public:
  // hello: JSON, {"name","topics","commands","paths","sections"}, for as long as the service lives.
  void init(int self, const char* hello) {
    memset(this, 0, sizeof *this);
    self_ = self, hello_ = hello;
    put(0, 0, 'h', 0, nullptr, hello, length(hello));   // to the pages open already
  }

  // A message for this service. A page that opens, or asks who is there, is answered here.
  bool take(const exb_event& e, Msg* m) {
    if (e.type != EXB_EV_WEB) return false;
    if (e.b == EXB_WEB_OPEN) put(e.a, 0, 'h', 0, nullptr, hello_, length(hello_));
    if (e.b == EXB_WEB_CLOSE) drop(e.a);
    if (e.b != EXB_WEB_MSG || e.n < kHead) return false;
    const uint8_t* d = static_cast<const uint8_t*>(e.data);
    if (d[0] != self_) return false;
    *m = {e.a, d[1] | d[2] << 8, static_cast<Kind>(d[3]), reinterpret_cast<const char*>(d) + kHead, static_cast<int>(e.n) - kHead};
    if (m->kind != kQuery || m->n) return true;
    put(e.a, 0, 'h', 0, nullptr, hello_, length(hello_));
    return false;
  }

  // What became of a command, or why a query has no answer: 200, or an HTTP-like code and a sentence for the user.
  // All three: false when too much waits already.
  bool result(const Msg& m, int code, const char* why) { return put(m.page, m.id, 'r', code, nullptr, why, length(why)); }
  // A query's answer.
  bool answer(const Msg& m, const char* text, int n) { return put(m.page, m.id, 'd', 0, nullptr, text, n); }
  // A topic's news as JSON, to one page or to all (0). "status" is a part of the page's status, sent to all unasked.
  bool push(int page, const char* topic, const char* json, int n) {
    if (++pushes_ == 0) pushes_ = 1;
    return put(page, pushes_, 'p', 0, topic, json, n);
  }
  bool busy() const { return waiting_ > 0; }

  // Sends what there is room for, a few pieces a step so that no step gets long; asks for another step when some is left.
  void pump() {
    for (int k = 0; k < kPieces && waiting_; ++k) {
      Out& o = out_[first_];
      const int left = o.n - o.at;
      uint8_t* p = buf_;
      *p++ = static_cast<uint8_t>(self_), *p++ = o.id & 255, *p++ = o.id >> 8, *p++ = static_cast<uint8_t>(o.kind);
      if (o.kind == 'r') *p++ = o.code & 255, *p++ = o.code >> 8;
      if (o.kind == 'p') {
        const int t = length(o.topic);
        *p++ = static_cast<uint8_t>(t);
        memcpy(p, o.topic, t), p += t;
      }
      if (o.kind == 'p' || o.kind == 'd') p = u32(u32(p, o.at), o.n);
      const int room = static_cast<int>(buf_ + sizeof buf_ - p), n = left < room ? left : room;
      memcpy(p, o.text + o.at, n);
      if (exb_web(o.page, buf_, static_cast<int>(p - buf_) + n) != 0) break;
      o.at += n;
      if (o.at >= o.n || o.kind == 'h' || o.kind == 'r') first_ = (first_ + 1) % kOut, --waiting_;   // (those two are one message)
    }
    if (waiting_) exb_wake(kAgainUs);
  }

 private:
  static constexpr int kHead = 4, kOut = 16, kPieces = 4, kPiece = 1024;
  struct Out {
    int page, code, n, at;
    uint16_t id;
    char kind;
    const char* topic;
    const char* text;
  };
  static int length(const char* s) { int n = 0; while (s[n]) ++n; return n; }
  static uint8_t* u32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; ++i) *p++ = static_cast<uint8_t>(v >> 8 * i); return p; }
  bool put(int page, int id, char kind, int code, const char* topic, const char* text, int n) {
    if (waiting_ == kOut) return false;
    out_[(first_ + waiting_++) % kOut] = {page, code, n, 0, static_cast<uint16_t>(id), kind, topic, text};
    return true;
  }
  void drop(int page) {
    int kept = 0;
    for (int i = 0; i < waiting_; ++i) {
      const Out o = out_[(first_ + i) % kOut];
      if (o.page != page) out_[(first_ + kept++) % kOut] = o;
    }
    waiting_ = kept;
  }

  int self_, first_, waiting_;
  uint16_t pushes_;
  const char* hello_;
  Out out_[kOut];
  uint8_t buf_[kPiece];
};

// Which open page wants which of a service's N topics, and how often. Every EXB_EV_WEB goes to event(), every message of a
// page that take() gave to take().
template <int N>
class Topics {
 public:
  static constexpr int kPages = 8;
  void init(const char* const* names) { memset(this, 0, sizeof *this), names_ = names; }
  void event(const exb_event& e) {
    if (e.type != EXB_EV_WEB || (e.b != EXB_WEB_OPEN && e.b != EXB_WEB_CLOSE)) return;
    for (One& p : page_)
      if (p.open && p.page == e.a) p.open = false;
    if (e.b == EXB_WEB_OPEN) find(e.a), fresh_ = true;
  }
  // A subscription or its end: true. Any message says that its page is open, which a service made later was not told
  bool take(const Msg& m) {
    One* p = find(m.page);
    if (m.kind != kSubscribe && m.kind != kUnsubscribe) return false;
    int w = 0, ms = 0;
    while (w < m.n && m.text[w] != ' ') ++w;
    for (int i = w + 1; i < m.n && m.text[i] >= '0' && m.text[i] <= '9' && ms < 10000; ++i) ms = ms * 10 + (m.text[i] - '0');
    for (int t = 0; p && t < N; ++t) {
      int k = 0;
      while (k < w && names_[t][k] == m.text[k]) ++k;
      if (k != w || names_[t][k]) continue;
      p->ms[t] = m.kind == kUnsubscribe ? 0 : static_cast<uint16_t>(ms ? ms : 1);
      p->due[t] = m.kind == kSubscribe;
    }
    return true;
  }
  bool any() const {                     // some page is open
    for (const One& p : page_)
      if (p.open) return true;
    return false;
  }
  bool opened() {                        // one more is, since the last call
    const bool x = fresh_;
    return fresh_ = false, x;
  }
  uint32_t every(int t, uint32_t lo, uint32_t def) const {   // ms between two pushes, by the page that wants them most often; 0 none does
    uint32_t ms = 0;
    for (const One& p : page_)
      if (const uint32_t x = !p.open || !p.ms[t] ? 0 : p.ms[t] == 1 ? def : p.ms[t] < lo ? lo : p.ms[t]; x && (!ms || x < ms)) ms = x;
    return ms;
  }
  // To each page that wants it: one that asked since its last gets it also when it is no news. False: nobody was sent it
  bool push(Page& web, int t, const char* json, int n, bool news) {
    bool sent = false;
    for (One& p : page_)
      if (p.open && p.ms[t] && (news || p.due[t]) && web.push(p.page, names_[t], json, n)) p.due[t] = false, sent = true;
    return sent;
  }
  bool due(int t) const {                // somebody asked and has had nothing yet
    for (const One& p : page_)
      if (p.open && p.ms[t] && p.due[t]) return true;
    return false;
  }

 private:
  struct One { int page; bool open, due[N]; uint16_t ms[N]; };
  One* find(int page) {
    One* free = nullptr;
    for (One& p : page_) {
      if (p.open && p.page == page) return &p;
      if (!p.open && !free) free = &p;
    }
    if (free) memset(free, 0, sizeof *free), free->page = page, free->open = true, fresh_ = true;
    return free;
  }
  const char* const* names_;
  bool fresh_;
  One page_[kPages];
};

}  // namespace web
