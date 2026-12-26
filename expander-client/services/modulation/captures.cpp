// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/captures.cpp - see captures.h.
#include "captures.h"

#include <string.h>

#include "chains.h"
#include "core_port.h"
#include "exb.h"
#include "fx/insert.h"
#include "nam_file.h"

extern "C" int strcasecmp(const char*, const char*);

namespace captures {
namespace {
using namespace core;

constexpr const char* kFolder = "/shared/NAM";
constexpr int kMost = 64, kShort = 8;           // files listed; a short name with its 0
constexpr int kPage = 8;                        // entries a list job
constexpr int kPiece = 4096, kParse = 2048;     // of a .nam: bytes a read job, and a step
constexpr int kPieceWeights = 255;              // in a message of 1024 bytes
constexpr uint32_t kAgainMs = 250;              // the card is not there yet
constexpr uint32_t kAnswerMs = 2000;            // an instance that does not answer (it warms a capture up for 0.13 s)
enum { kMsgWeights = 2, kMsgPlay = 3, kMsgDry = 4 };   // ../fx/amp_svc.h, and its answers, less one
enum Said : uint8_t { kNothing, kPlays, kBad, kCap, kNoAmp };
enum Why : uint8_t { kGood, kNotLite, kBadFile, kNot48k };

struct File {
  char name[kNameMax], shrt[kShort];
  uint32_t id, size;                            // id: its name, size and time; even, and never 0
  Why why;                                      // not kGood: it was read, and is no capture
};
struct List { int n; File f[kMost]; };
List g_list, g_new;
bool g_listed, g_look, g_changed;

struct Slot { uint32_t sent, at_ms; uint8_t due; Said said; };   // sent: the capture's id | PAIR, 0 none; due: answers to come
struct Inst { int inst; uint8_t serial; Slot s[kSlots]; } g_inst[kInsts];
const uint8_t* g_voice_of;                      // of the tracks: their chains

enum Doing : uint8_t { kIdle, kListing, kReading, kParsing };
Doing g_doing;
int g_job;                                      // the card's, 0 none is running
uint32_t g_again_ms, g_from;                    // of the list, or of the file
int g_file, g_got, g_used;                      // the file being read (in g_list); of the piece in g_buf
bool g_wait;                                    // the card took no job: again at g_again_ms
alignas(8) uint8_t g_buf[nam_file::kNambMax];
struct exb_file g_page[kPage];
nam_file::Json g_json;

struct { uint32_t id; float w[nam_file::kWeights]; } g_have;   // the capture read last
int g_to = -1, g_slot, g_at;                    // the instance and slot its weights are on their way to, from which on
struct { uint8_t head[4]; float w[kPieceWeights]; } g_msg;

bool ends(const char* s, const char* ext) {
  const size_t a = strlen(s), b = strlen(ext);
  return a > b && !strcasecmp(s + a - b, ext);
}
bool is_namb(const char* s) { return ends(s, ".namb"); }
void short_name(const char* f, char* o) {       // "Plexi Crunch.namb" -> "PLEXICR"
  int k = 0;
  const char* dot = strrchr(f, '.');
  for (const char* p = f; *p && p != dot && k < kShort - 1; ++p)
    if (*p != ' ' && *p != '_' && *p != '-' && (unsigned char)*p >= 32 && *p != '"' && *p != '\\') o[k++] = *p >= 'a' && *p <= 'z' ? (char)(*p - 32) : *p;
  if (!k) o[k++] = '?';
  o[k] = 0;
}
int pick(int v) { return g_list.n ? (v < 0 ? 0 : v > 127 ? 127 : v) * g_list.n / 128 : -1; }
int find(const char* name) {
  for (int i = 0; i < g_list.n; ++i)
    if (!strcasecmp(g_list.f[i].name, name)) return i;
  return -1;
}
int by_id(uint32_t id) {
  for (int i = 0; i < g_list.n; ++i)
    if (g_list.f[i].id == id) return i;
  return -1;
}

// ---- the list
void took(const struct exb_file& e) {
  if (e.dir || e.name[0] == '.' || !(is_namb(e.name) || ends(e.name, ".nam")) || strlen(e.name) >= kNameMax || g_new.n >= kMost) return;
  int at = g_new.n++;                           // sorted by name, case ignored
  for (; at > 0 && strcasecmp(g_new.f[at - 1].name, e.name) > 0; --at) g_new.f[at] = g_new.f[at - 1];
  File& f = g_new.f[at];
  memcpy(f.name, e.name, strlen(e.name) + 1);
  short_name(f.name, f.shrt);
  uint32_t h = 2166136261u;
  const uint32_t more[2] = {(uint32_t)e.size, e.time};
  for (const char* p = f.name; *p; ++p) h = (h ^ (uint8_t)*p) * 16777619u;
  for (int k = 0; k < 8; ++k) h = (h ^ (more[k >> 2] >> (k & 3) * 8 & 255)) * 16777619u;
  f.id = (h & ~1u) ? h & ~1u : 2, f.size = (uint32_t)(e.size > nam_file::kFileMax ? nam_file::kFileMax + 1 : e.size), f.why = kGood;
}
void publish() {
  for (int i = 0; i < g_new.n; ++i)             // the same file: what was found out about it holds
    if (const int k = by_id(g_new.f[i].id); k >= 0) g_new.f[i].why = g_list.f[k].why;
  chains::name_captures();                      // by the list the knobs are of
  g_list = g_new, g_listed = g_changed = true;
  chains::find_captures();
}

// ---- the jobs
bool start(uint32_t ms, int job) {              // false: not now
  if (job > 0) return g_job = job, true;
  return g_wait = true, g_again_ms = ms + kAgainMs, false;
}
void list_on(uint32_t ms) { start(ms, exb_file_list(kFolder, g_from, g_page, kPage)); }
void read_on(uint32_t ms) {
  char path[16 + kNameMax];
  const File& f = g_list.f[g_file];
  sniprintf(path, sizeof path, "%s/%s", kFolder, f.name);
  const uint32_t left = f.size - g_from, most = is_namb(f.name) ? sizeof g_buf : kPiece;
  start(ms, exb_file_read(path, g_from, g_buf, (int)(left < most ? left : most)));
}
void judge(nam_file::Result r) {                // the file is read
  using namespace nam_file;
  File& f = g_list.f[g_file];
  f.why = r == kOk ? kGood : r == nam_file::kNotLite ? captures::kNotLite : r == kRate ? kNot48k : kBadFile;
  g_have.id = r == kOk ? f.id : 0;
  g_doing = kIdle, g_changed = true;
}
void load(int i, uint32_t ms) {
  File& f = g_list.f[i];
  g_file = i, g_have.id = 0, g_from = 0;
  if (f.size > (is_namb(f.name) ? nam_file::kNambMax : nam_file::kFileMax)) return judge(nam_file::kNotLite);
  if (f.size < 80) return judge(nam_file::kTruncated);
  g_doing = kReading;
  g_json.begin(g_have.w);
  read_on(ms);
}
void parse(uint32_t ms) {                       // a step's worth of what is in g_buf
  const File& f = g_list.f[g_file];
  if (is_namb(f.name)) return judge(nam_file::namb(g_buf, (uint32_t)g_got, g_have.w));
  const int n = g_got - g_used < kParse ? g_got - g_used : kParse;
  const bool good = g_json.more((const char*)g_buf + g_used, (uint32_t)n);
  g_used += n;
  if (good && g_used < g_got) return;
  g_from += (uint32_t)g_got;
  if (!good || g_from >= f.size) return judge(g_json.end());
  g_doing = kReading;
  read_on(ms);
}

// ---- the instances
int chain_of(int i, int s) { return i < req::kTracks ? g_voice_of[i] : ins::kM0 + (s >> 1); }
bool tell(int inst, const void* d, int n) { return exb_send(inst, EXB_EV_MSG, 0, 0, d, n, 0) == 0; }
bool waits(const Inst& x) {                     // for an answer: its weights are still in use
  for (const Slot& s : x.s)
    if (s.due) return true;
  return false;
}
// The rest of the weights and the word to play them. False: its queue is full, on with the next step
bool deliver(uint32_t ms, uint32_t want) {
  Inst& x = g_inst[g_to];
  while (g_at < nam_file::kWeights) {
    const int left = nam_file::kWeights - g_at, n = left < kPieceWeights ? left : kPieceWeights;
    g_msg.head[0] = kMsgWeights, g_msg.head[1] = 0, g_msg.head[2] = (uint8_t)g_at, g_msg.head[3] = (uint8_t)(g_at >> 8);
    memcpy(g_msg.w, g_have.w + g_at, sizeof(float) * (size_t)n);
    if (!tell(x.inst, &g_msg, 4 + 4 * n)) return false;
    g_at += n;
  }
  const uint8_t m[2] = {kMsgPlay, (uint8_t)g_slot};
  if (!tell(x.inst, m, 2)) return false;
  Slot& s = x.s[g_slot];
  s.sent = want, s.said = kNothing, s.due = (uint8_t)(1 + (want & 1)), s.at_ms = ms;
  return true;
}
}  // namespace

void begin() {
  g_listed = g_look = g_changed = g_wait = false, g_doing = kIdle, g_job = 0, g_have.id = 0, g_to = -1, g_list.n = 0;
  for (Inst& x : g_inst) x = Inst{}, x.inst = -1;
}
void look() { g_look = true; }
bool amp_on() {
  for (auto& c : ins::control.type)
    for (const uint8_t t : c)
      if (t == ins::kAmp) return true;
  return false;
}

uint32_t step(uint32_t ms, const Target* t, const uint8_t* voice_of, bool settled, int (*plays)(const void*, int, int), const void* of) {
  bool more = false, waiting = false;
  g_voice_of = voice_of;
  for (int i = 0; i < kInsts; ++i) {
    Inst& x = g_inst[i];
    if (t[i].inst == x.inst && t[i].serial == x.serial) continue;
    x = Inst{}, x.inst = t[i].inst, x.serial = t[i].serial, g_changed = true;
    if (g_to == i) g_to = -1;
  }
  if (!g_listed && amp_on()) g_look = true;
  if (g_wait && (int32_t)(ms - g_again_ms) >= 0) {
    g_wait = false;
    if (g_doing == kListing) list_on(ms);
    else read_on(ms);
  }
  if (g_doing == kParsing) parse(ms);
  if (g_doing == kIdle && g_look && g_to < 0) g_look = false, g_doing = kListing, g_from = 0, g_new.n = 0, list_on(ms);

  int next = -1;                                // the file read next: the first one a slot waits for
  for (int k = 0; k < kInsts * kSlots; ++k) {
    const int i = g_to >= 0 ? (g_to + k / kSlots) % kInsts : k / kSlots, s = k % kSlots;   // (what is under way first)
    Inst& x = g_inst[i];
    if (x.inst < 0 || (i < req::kTracks && s >= ins::kSlots)) continue;
    const int c = chain_of(i, s);
    const bool amp = ins::control.type[c][s & 1] == ins::kAmp;
    Slot& y = x.s[s];
    if (y.due && ms - y.at_ms > kAnswerMs) y = Slot{};   // (lost: once more)
    waiting |= y.due;
    const bool mine = g_to == i && g_slot == s;
    if (amp && !g_listed) continue;
    const int f = amp ? pick(plays(of, c, s & 1)) : -1;
    const uint32_t want = f >= 0 && g_list.f[f].why == kGood ? g_list.f[f].id | (i == req::kTracks && chains::knob(chains::kGlobal, 4 + s)) : 0;
    if (mine && (!want || (want & ~1u) != g_have.id)) g_to = -1;   // it is to play something else now
    if (y.sent == want) continue;
    if (!settled || waits(x) || (g_to >= 0 && g_to == i && !mine)) { more = true; continue; }
    if (!want) {
      const uint8_t m[2] = {kMsgDry, (uint8_t)s};
      if (tell(x.inst, m, 2)) y = Slot{}, g_changed = true;
      else more = true;
      if (i == req::kTracks)                    // room for one the master refused
        for (Slot& z : x.s)
          if (z.said == kCap) z = Slot{};
    } else if ((want & ~1u) == g_have.id) {
      if (g_to < 0) g_to = i, g_slot = s, g_at = 0;
      if (g_to != i || !deliver(ms, want)) { more = true; continue; }
      g_to = -1, more = g_changed = true;
    } else {
      if (next < 0) next = f;
      if (g_doing == kIdle) more = true;
    }
  }
  if (next >= 0 && g_doing == kIdle && g_to < 0 && !g_look) load(next, ms);
  if (more || g_doing == kParsing || (g_look && g_doing == kIdle)) return 500;
  const int32_t left = (int32_t)(g_again_ms - ms);
  return g_wait ? (left > 0 ? (uint32_t)left * 1000 : 500) : waiting ? 100000 : ~0u;
}

bool done(int job, int code, int n) {
  if (!g_job || job != g_job) return false;
  g_job = 0;
  code &= 255;
  g_again_ms = (uint32_t)(exb_now() / 1000);    // (the next page at once)
  if (code == EXB_DONE_BUSY) return g_again_ms += kAgainMs, g_wait = true;
  if (g_doing == kListing) {
    if (code == EXB_DONE_OK)
      for (int k = 0; k < n; ++k) took(g_page[k]);
    if (code == EXB_DONE_OK && n == kPage) g_from = g_page[n - 1].at + 1, g_wait = true;
    else g_doing = kIdle, publish();            // (no such folder: no captures)
  } else if (g_doing == kReading) {
    if (code != EXB_DONE_OK || n <= 0) judge(nam_file::kTruncated);
    else g_got = n, g_used = 0, g_doing = kParsing;
  }
  return true;
}
bool answer(int inst, const uint8_t* d, int n) {
  if (n != 3 || d[0] != kMsgPlay || d[1] >= kSlots || d[2] > 3) return false;
  for (Inst& x : g_inst) {
    if (x.inst != inst) continue;
    Slot& s = x.s[d[1]];
    if (d[2]) s.due = 0, s.said = (Said)(d[2] + 1);
    else if (s.due && !--s.due) s.said = kPlays;
    g_changed = true;
    return true;
  }
  return false;
}

const char* file_for(int v) { return g_list.n ? g_list.f[pick(v)].name : ""; }
int knob_for(const char* file, int v) {
  const int i = find(file), n = g_list.n;
  if (i < 0 || pick(v) == i) return i < 0 ? -1 : v;
  const int lo = (i * 128 + n - 1) / n, hi = ((i + 1) * 128 + n - 1) / n - 1;   // the values that pick it
  return (lo + hi) / 2;
}
void text(int c, int s, int v, char* b, int cap) {
  const int i = pick(v);
  if (!g_listed) return (void)sniprintf(b, cap, "LOADING");
  if (i < 0) return (void)sniprintf(b, cap, "NO NAM");
  const File& f = g_list.f[i];
  if (f.why != kGood) return (void)sniprintf(b, cap, "%s", f.why == kNotLite ? "NOTLITE" : f.why == kNot48k ? "NOT 48K" : "BADFILE");
  const Slot* y = nullptr;                      // an instance that plays the chain; the one that has least to say for itself
  for (int k = 0; k < kInsts; ++k) {
    const int at = k < req::kTracks ? s : 2 * (c - ins::kM0) + s;
    if (g_inst[k].inst < 0 || (k < req::kTracks ? g_voice_of[k] != c : c < ins::kM0)) continue;
    if (!y || g_inst[k].s[at].said != kPlays) y = &g_inst[k].s[at];
  }
  if (y && y->said == kCap) sniprintf(b, cap, "MAX 2");
  else if (y && y->said == kNoAmp) sniprintf(b, cap, "NO ROOM");
  else if (y && (y->said != kPlays || (y->sent & ~1u) != f.id)) sniprintf(b, cap, "%.6s~", f.shrt);
  else sniprintf(b, cap, "%s", f.shrt);
}
bool take_changed() { return g_changed && !(g_changed = false); }
}  // namespace captures
