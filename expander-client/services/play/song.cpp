// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/song.cpp - SONG (upstream docs/SONG.md): a performance on the Rytm recorded against its clock, kept as a
// JSON file, replayed into the Rytm after a confirmation, and that replay undone. The take, its file, the recorder, the
// replay, the restore and the undo's run are upstream's (core/song/model, json, replay). This is the engine around them,
// after core/song/song.cpp (sidecar-firmware ace19d7) and kept close to it. What differs, and why:
//   - the clock and the transport are the runtime's (exb_clock), so no step ticks are asked of the Rytm;
//   - the card is the runtime's file jobs (exb_file_*, exb_job): one at a time, each ending in an EXB_EV_DONE;
//   - a step has 100 us: a file is written and read in small pieces, a take larger than any buffer streams through;
//   - memory is given once, in make(): a take's 65536 events, and a Buf for every dump;
//   - an undo reads its backup from memory; its files are the copy a power cut leaves.
#include <initializer_list>
#include <new>
#include <stdlib.h>
#include <string.h>

#include "exb.h"
#include "hooks.h"
#include "machines.h"
#include "play.h"
#include "pool/pool.h"
#include "project_key.h"
#include "seq/patwrite.h"
#include "seq/rytm_dump.h"
#include "song/song.h"
#include "ui/remote.h"

void operator delete(void*, size_t) noexcept {}   // (named by Port's virtual destructor; nothing is ever deleted)

namespace core {
namespace song {
namespace {
constexpr int kDump = 16384 + 16;          // a Buf for a dump (the longest is pattern X, 14988 B)
constexpr int kJournal = 128 * 1024;       // the journal's lines on their way: its header is up to 60 KB of base64
constexpr int kWrite = 48 * 1024;          // a song file's piece
constexpr int kFile = 160 * 1024;          // a backup file whole
constexpr int kRaw = 32 * 1024;            // a file's piece as read
constexpr int kText = 64 * 1024;           // ... and the text the parser stands in
constexpr int kOut = 96 * 1024;            // messages for the Rytm its port has no room for yet
constexpr int kLongs = 6;                  // dumps a file's header may have
constexpr int kEvents = 8;                 // events formatted or read at once
constexpr uint32_t kDumpTimeoutMs = 1500;  // a request unanswered: again after 1.5 s, then every 3 s, 4 in all
constexpr int kDumpTries = 4;
constexpr int kMaxTakes = 64;
constexpr uint32_t kUndoMs = 30000;        // UNDO REPLAY: offered until 30 s stopped
constexpr uint32_t kGraceMs = 1000;        // ... and named by the page this long after
constexpr int kBackupSlots = 8;            // backup sets kept on the card (.backup-1 .. -8, in turn)
constexpr uint32_t kRefusedMs = 3000;      // a job or a message not taken this long: failed

struct Req {                               // one user's card job
  int h, code, n;
  bool done;
  uint32_t since;
};
struct Fx {                                // the send FX as the box has them (the bases)
  bool known;
  uint8_t send[kTracks][2], knob[2][6], route;
};
struct Scan {                              // a file's header as it comes in: its long strings decoded on the way
  int depth, run, slots, big;              // big: the slot being decoded, -1 none, kLongs a string nobody can take
  bool str, esc, events, bad, end;
  uint32_t acc;
  int bits;
};

struct Engine {
  State state = kOff;
  Take take;                               // the take recorded or loaded
  bool take_valid = false;
  uint32_t take_gen = 1;                   // counts what changes `take`, the events of a recording apart
  Recorder rec;
  Replayer rep;
  Restore rst[2];                          // rst[cur]: what the undo puts back; rst[ri]: the last confirm's
  int ri = 0, cur = 0;
  Clock rclk;                              // the replay's clock
  MidiConfig cfg;                          // the newest GLOBAL X read
  bool cfg_valid = false, settings = false, trace = false;
  char msg[64] = "";
  int transport = 0;                       // 0 stop, 1 play, 2 pause
  uint32_t tempo = 0;                      // bpm x 120
  int pattern = -1;
  // the arm snapshot's and the config check's dumps
  uint8_t fetch_q[4];
  int fetch_n = 0, fetch_i = 0, fetch_want = -1, fetch_tries = 0;
  uint32_t fetch_ms = 0;
  bool fetch_for_arm = false;
  // to the Rytm: <length, two bytes> <message> ...
  uint8_t* out = nullptr;
  int out_at = 0, out_n = 0;
  uint32_t out_ms = 0;
  // the journal: jbuf gathers, jout is on its way
  Buf jbuf, jout;
  Req jrq = {};
  JsonGen jgen;
  bool jheader = false, jready = false, jfinal = false, jended = false;
  uint32_t jretry = 0, jbar = 0;
  int jfails = 0, jwritten = 0, jrun = 0;
  char jpath[96] = "", tdir[48] = "";      // tdir: the folder of the take recorded
  // a writer (the song file, a recovered take)
  JsonGen gen;
  Buf wbuf;
  Req wrq = {};
  enum : uint8_t { kWsStale, kWsPiece, kWsRemove, kWsRename, kWsDropTmp, kWsJournal, kWsSource } ws = kWsStale;
  bool writing = false, wmore = false, wok = false, wfull = false;
  int write_kind = 0;                      // 1 song, 3 recovered
  char wpath[96] = "", wtmp[100] = "", wsrc[96] = "";
  Take scratch;                            // a recovered take
  // the backup's files
  Req brq = {};
  int bs = -1;                             // its step: -1 none
  int bset = 0, bk = 0, bend = 0;          // the set, the file, the last one + 1
  bool brelink = false, btext = false;
  JsonGen bgen;
  Buf bbuf;
  uint32_t bseq = 0;                       // the next set's number (.backups.txt; 0 not read yet)
  int slotn[kBackupSlots + 1] = {};        // each slot's files
  char bdir[48] = "";
  int setn[2] = {0, 0}, setslot[2] = {0, 0};
  bool setmk[2] = {false, false}, setpart[2] = {false, false};
  bool bnew = false;                       // the confirm's set is on the card: the undo's once the replay writes
  // UNDO REPLAY
  bool undo = false, undo_settings = false, undo_was = false;
  uint32_t undo_since = 0, undo_gone = 0;
  char undo_why[40] = "";
  UndoRun urun;
  int32_t mutes = -1;                      // the Rytm's mutes, -1 not seen
  uint32_t pc_ms = 0;                      // Sidecar's own last PC
  // a reader
  Req rrq = {};
  uint8_t* raw = nullptr;
  uint64_t roff = 0;
  int rat = 0, rn = 0;                     // of raw: taken, there
  bool reof = false, rfirst = false, read_recover = false;
  enum : uint8_t { kRsNone, kRsHead, kRsBegin, kRsEvents, kRsLines, kRsBad } rs = kRsNone;
  Buf rtext;
  Scan scan = {};
  Buf longs[kLongs];
  JsonRead rd;
  uint32_t rlast = 0;
  int rtake_i = -1;
  char rpath[96] = "", rbad[100] = "";
  // the takes in the project's folder
  char takes[kMaxTakes][40];
  int ntakes = 0, take_i = -1, take_hi = 0;
  bool list_due = false, arm_due = false, recover_due = false;
  Req lrq = {};
  struct exb_file lrec[16];
  bool listing = false, lfor_list = false, lfor_rec = false;
  uint32_t lfrom = 0, lgen = 0;
  char ldir[48] = "", lnew[kMaxTakes][40], lfound[40] = "";
  int ln = 0, lhi = 0;
  uint32_t project_gen = 1, project_n = 0;
  // Sidecar's own
  Fx fx = {};
  int16_t mach[kTracks], src[kTracks];
  uint32_t poll_ms = 0;
  uint32_t show_req = 0;
  int ui_question = 0;                     // the page: 2 shows the MIDI CONFIG's how-to
  uint32_t ms = 0;
  bool more = false;                       // idle() has another piece at once
  // what the mod was told
  uint32_t said_ms = 0, msg_n = 0, said_key = 0;
};
Engine* E;
char project[24];                          // the name the mod gave the project the box has loaded

void set_msg(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void set_msg(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsniprintf(E->msg, sizeof E->msg, fmt, ap);
  va_end(ap);
  ++E->msg_n;
  log("song: %s", E->msg);
}
double now_frame() { return (double)stream_now(); }
const char* leaf(const char* p) {
  const char* s = p;
  for (; *p; ++p)
    if (*p == '/') s = p + 1;
  return s;
}

// ---- a card job: false while it runs; true once, when r has its result
template <class F>
bool async(Req& r, F start) {
  if (r.done) return r.done = false, r.h = 0, true;
  if (r.h) return false;
  int h = start();
  if (h > 0) return r.h = h, r.since = 0, false;
  if (!r.since) r.since = E->ms | 1;
  else if (E->ms - r.since > kRefusedMs) return r.since = 0, r.code = EXB_DONE_FAILED, r.n = 0, true;
  return false;
}
bool job(Req& r, int what, const char* from, const char* to = nullptr) {
  return async(r, [&] { return exb_job(what, from, to); });
}

// ---- out: in order, as fast as the box's port takes them
void flush() {
  Engine& e = *E;
  while (e.out_at < e.out_n) {
    int n = e.out[e.out_at] << 8 | e.out[e.out_at + 1];
    if (exb_box_midi(e.out + e.out_at + 2, n)) {
      if (!e.out_ms) e.out_ms = e.ms | 1;
      else if (e.ms - e.out_ms > kRefusedMs) {
        log("song: the box takes no MIDI: %d bytes dropped", e.out_n - e.out_at);
        e.out_at = e.out_n = 0, e.out_ms = 0;
      }
      return;
    }
    e.out_at += 2 + n, e.out_ms = 0;
  }
  e.out_at = e.out_n = 0;
}
void out(const uint8_t* m, int n) {
  Engine& e = *E;
  if (n > 5 && m[0] == 0xF0 && m[1] == 0x7D) return to_rytm(m, n);   // the mod's
  if (e.out_n + n + 2 > kOut && e.out_at) {
    memmove(e.out, e.out + e.out_at, (size_t)(e.out_n - e.out_at));
    e.out_n -= e.out_at, e.out_at = 0;
  }
  if (e.out_n + n + 2 > kOut) return;
  e.out[e.out_n] = (uint8_t)(n >> 8), e.out[e.out_n + 1] = (uint8_t)n;
  memcpy(e.out + e.out_n + 2, m, (size_t)n);
  e.out_n += n + 2;
  flush();
}
void request(uint8_t id) {
  uint8_t m[15];
  dump_request(m, id);
  out(m, 15);
}

// ---- the take list and the journals a power cut left: one walk of the project's folder
bool read_begin(const char* path, bool recover);
void arm_go();
bool ends(const char* s, int l, const char* with) {
  int w = (int)strlen(with);
  return l > w && !memcmp(s + l - w, with, (size_t)w);
}
void list_end() {
  Engine& e = *E;
  e.listing = false;
  if (e.lgen != e.project_gen) return;     // another project meanwhile: its own walk is due
  if (e.lhi > e.take_hi) e.take_hi = e.lhi;   // (never lowered: a walk that failed saw nothing)
  if (e.lfor_list) {
    e.ntakes = e.ln;
    memcpy(e.takes, e.lnew, sizeof(e.takes[0]) * (size_t)e.ln);
    for (int i = 1; i < e.ntakes; ++i)
      for (int j = i; j > 0 && strcmp(e.takes[j - 1], e.takes[j]) > 0; --j) {
        char t[40];
        memcpy(t, e.takes[j], 40), memcpy(e.takes[j], e.takes[j - 1], 40), memcpy(e.takes[j - 1], t, 40);
      }
    e.take_i = -1;
    for (int i = 0; i < e.ntakes; ++i)
      if (e.take_valid && !strcmp(e.takes[i], e.take.name)) e.take_i = i;
  }
  if (e.lfor_rec && e.lfound[0]) {         // (one a walk, more may follow)
    char p[96];
    sniprintf(p, sizeof p, "%s/%s", e.ldir, e.lfound);
    if (read_begin(p, true)) e.recover_due = true;
  }
  if (e.arm_due && !e.list_due) e.arm_due = false, arm_go();
}
bool list_step() {
  Engine& e = *E;
  if (!e.listing) {
    if (!e.list_due && !e.recover_due) return false;
    bool can = e.state != kRec && !e.rs && !e.writing;
    if (!e.list_due && !can) return false;
    e.lfor_list = e.list_due, e.lfor_rec = e.recover_due && can;
    if (e.lfor_rec) e.recover_due = false;
    e.list_due = false, e.listing = true;
    e.ln = e.lhi = 0, e.lfrom = 0, e.lfound[0] = 0, e.lgen = e.project_gen;
    folder(e.ldir, sizeof e.ldir);
  }
  constexpr int kMax = (int)(sizeof e.lrec / sizeof e.lrec[0]);
  if (!async(e.lrq, [&] { return exb_file_list(e.ldir, e.lfrom, e.lrec, kMax); })) return false;
  int got = e.lrq.code == EXB_DONE_OK ? e.lrq.n : 0;
  if (e.lrq.code != EXB_DONE_OK && e.lrq.code != EXB_DONE_ABSENT) log("song: cannot list %s (%d)", e.ldir, e.lrq.code);
  for (int i = 0; i < got; ++i) {
    const char* nm = e.lrec[i].name;
    int l = (int)strlen(nm);
    e.lfrom = e.lrec[i].at + 1;
    if (e.lrec[i].dir || l >= 40 + 5) continue;
    bool json = ends(nm, l, ".json"), jsonl = ends(nm, l, ".jsonl");
    if (jsonl && l < (int)sizeof e.lfound && !e.lfound[0] && !(e.state == kRec && !strcmp(nm, leaf(e.jpath)))) memcpy(e.lfound, nm, (size_t)l + 1);
    if (nm[0] == '.') continue;
    if ((json || jsonl) && !strncmp(nm, "take-", 5)) {
      int v = atoi(nm + 5);
      if (v > e.lhi) e.lhi = v;
    }
    if (json && e.ln < kMaxTakes) memcpy(e.lnew[e.ln], nm, (size_t)l - 5), e.lnew[e.ln++][l - 5] = 0;
  }
  if (got < kMax) list_end();
  return true;
}

// ---- fetches: one request at a time
void fetch_start(const uint8_t* ids, int n, bool for_arm) {
  Engine& e = *E;
  memcpy(e.fetch_q, ids, (size_t)n);
  e.fetch_n = n, e.fetch_i = 0, e.fetch_for_arm = for_arm;
  e.fetch_want = ids[0], e.fetch_ms = e.ms, e.fetch_tries = 1;
  request(ids[0]);
}
void fetch_next() {
  Engine& e = *E;
  if (++e.fetch_i < e.fetch_n) {
    e.fetch_want = e.fetch_q[e.fetch_i], e.fetch_ms = e.ms, e.fetch_tries = 1;
    request((uint8_t)e.fetch_want);
    return;
  }
  e.fetch_want = -1;
  if (!e.fetch_for_arm || e.state != kArming) return;
  e.state = kArmed;
  char p[96];
  config_text(config_problems(e.cfg, false), p, sizeof p);
  if (p[0]) set_msg("armed: check the MIDI CONFIG");
  else set_msg("%s", e.take.kit.n ? "armed: PLAY records" : "armed (no start snapshot)");
}

// ---- Sidecar's own: the send FX as the mod says them (64), the machines and SRC A's 14 bits
void snapshot(Take& t) {
  const Fx& f = E->fx;
  t.has_fx = f.known;
  memcpy(t.fx_send, f.send, sizeof f.send), memcpy(t.fx_knob, f.knob, sizeof f.knob), t.fx_route = f.route;
}
void undo_end(const char* why);
void undo_take_over();
bool undo_watch(bool playing_too = false) {   // an edit now ends UNDO REPLAY
  Engine& e = *E;
  return e.undo && (e.state == kOff || e.state == kReplayReady || (playing_too && e.state == kReplaying));
}
void fx_now(const Fx& n) {
  Engine& e = *E;
  Fx& w = e.fx;
  if (w.known) {
    bool edit = false;
    double f = now_frame();
    auto put = [&](uint8_t& was, uint8_t v, uint8_t kind, int index) {
      if (was == v) return;
      was = v, edit = true;
      if (e.state == kRec) e.rec.sidecar(kind, (uint16_t)index, v, f, e.ms);
    };
    for (int k = 0; k < kTracks * 2; ++k) put(w.send[k / 2][k % 2], n.send[k / 2][k % 2], kScSend, k);
    for (int k = 0; k < 12; ++k) put(w.knob[k / 6][k % 6], n.knob[k / 6][k % 6], kScKnob, k);
    put(w.route, n.route, kScRoute, 0);
    if (edit && undo_watch()) undo_end("the send FX changed");
  }
  w = n;
}
void tell_fx() {
  const Fx& f = E->fx;
  uint8_t m[3 + 24 + 12 + 1] = {kSong, 1, kSongFx};
  memcpy(m + 3, f.send, 24), memcpy(m + 27, f.knob, 12), m[39] = f.route;
  tell(m, sizeof m);
}
void poll(bool record) {
  Engine& e = *E;
  double f = now_frame();
  for (int t = 0; t < kTracks; ++t) {
    int vb = ui::remote_track_machine(t);
    if (vb != e.mach[t]) {
      if (record && e.mach[t] != -2 && vb >= 0) e.rec.machine(t, vb, f, e.ms);
      e.mach[t] = (int16_t)vb;
    }
    // GRANULAR SRC, WAVETABLE TBL, MULTISAMPLE INST and CHOP at 14 bits (the bank), DSP SAMPLE's SMP (P11) too: from the
    // box's own value; their 7-bit CC / NRPN on the track's channel are dropped
    int m = vb >= 0 && vb != 0x7F ? vb & 0x78 : -1;
    bool smp = m == kDspSample, banked = smp || m == kGranMachine || m == kWaveMachine || m == kMultiMachine || m == kChopMachine;
    e.rec.banked = (uint16_t)(banked ? e.rec.banked | 1u << t : e.rec.banked & ~(1u << t));
    e.rec.banked_smp = (uint16_t)(smp ? e.rec.banked_smp | 1u << t : e.rec.banked_smp & ~(1u << t));
    int s14 = banked ? voice::held(t, smp ? 10 : 0) : -1;
    if (e.src[t] == -2) e.src[t] = (int16_t)s14;
    else if (s14 >= 0 && s14 != e.src[t]) {
      if (record) e.rec.src(t, s14, f, e.ms, smp ? 10 : 0);
      e.src[t] = (int16_t)s14;
    }
  }
}

// ---- the port the replay, the restore and the undo talk through
struct EnginePort : Port {
  void send(const uint8_t* m, int n) override {
    Engine& e = *E;
    if ((m[0] & 0xF0) == 0xC0) e.pc_ms = e.ms;
    if (e.trace && e.state == kReplaying && n <= 3)
      log("song: out t %u: %02x %02x %02x", (unsigned)(e.rclk.at(now_frame()) + (uint32_t)e.rep.offset), m[0], n > 1 ? m[1] : 0, n > 2 ? m[2] : 0);
    out(m, n);
  }
  void request(uint8_t id) override { song::request(id); }
  bool backup(const Take& p0, const Take* const* more, int n, bool partial) override;
  bool relink(int k, const Buf& kit) override;
  bool playing() override { return E->transport != 0; }
  void sidecar(const Ev& ev) override {
    Fx& f = E->fx;                         // (as the mod will say it back: not an edit then)
    if (ev.a == kScSend && ev.b < 24) f.send[ev.b / 2][ev.b % 2] = (uint8_t)ev.v;
    else if (ev.a == kScKnob && ev.b < 12) f.knob[ev.b / 6][ev.b % 6] = (uint8_t)ev.v;
    else if (ev.a == kScRoute) f.route = (uint8_t)ev.v;
    else return;
    uint8_t m[6] = {kSong, 1, kSongFxOne, ev.a, (uint8_t)ev.b, (uint8_t)(ev.v & 127)};
    tell(m, sizeof m);
  }
  void sidecar_start(const Take& t) override {
    Fx& f = E->fx;
    memcpy(f.send, t.fx_send, sizeof f.send), memcpy(f.knob, t.fx_knob, sizeof f.knob), f.route = t.fx_route, f.known = true;
    tell_fx();
  }
};
EnginePort* port;                         // (made in begin(): a static with a destructor would want __cxa_atexit)

// ---- the writer
bool write_begin(const Take* t, const char* path, int kind) {
  Engine& e = *E;
  if (e.writing) return false;
  sniprintf(e.wpath, sizeof e.wpath, "%s", path);
  sniprintf(e.wtmp, sizeof e.wtmp, "%s.tmp", path);
  e.gen.begin(t, false);
  e.gen.per = kEvents;
  e.writing = e.wmore = e.wok = true, e.wfull = false, e.write_kind = kind;
  e.wbuf.clear();
  e.ws = Engine::kWsStale;
  return true;
}
// The song into <name>.json.tmp a piece a job, then that renamed (never over a file: only a recovered take's older one is
// removed first), then its journal removed: whatever cuts it, one of the two is on the card whole
bool write_step() {
  Engine& e = *E;
  if (!e.writing) return false;
  switch (e.ws) {
    case Engine::kWsStale:                 // (a piece a power cut left)
      if (e.write_kind == 1 && (e.jfinal || e.jbuf.n || e.jout.n) && e.jfails < 3) return false;   // its last lines first
      if (!job(e.wrq, EXB_JOB_DELETE, e.wtmp)) return false;
      e.ws = Engine::kWsPiece;
      return true;
    case Engine::kWsPiece:
      if (!e.wfull) {
        if (e.wmore && e.wbuf.n < kWrite - 16384) return e.wmore = e.gen.next(e.wbuf), true;
        e.wfull = true;
      }
      if (e.wbuf.n) {
        if (!async(e.wrq, [&] { return exb_file_append(e.wtmp, e.wbuf.p, e.wbuf.n); })) return false;
        if (e.wrq.code != EXB_DONE_OK) e.wok = false;
      }
      e.wbuf.clear(), e.wfull = false;
      if (e.wmore && e.wok) return true;
      e.ws = !e.wok ? Engine::kWsDropTmp : e.write_kind == 3 ? Engine::kWsRemove : Engine::kWsRename;
      return true;
    case Engine::kWsRemove:
      if (!job(e.wrq, EXB_JOB_DELETE, e.wpath)) return false;
      e.ws = Engine::kWsRename;
      return true;
    case Engine::kWsRename:
      if (!job(e.wrq, EXB_JOB_MOVE, e.wtmp, e.wpath)) return false;
      e.wok = e.wrq.code == EXB_DONE_OK;
      e.ws = e.wok ? Engine::kWsJournal : Engine::kWsDropTmp;
      return true;
    case Engine::kWsDropTmp:
      if (!job(e.wrq, EXB_JOB_DELETE, e.wtmp)) return false;
      e.ws = Engine::kWsJournal;
      return true;
    case Engine::kWsJournal:
      if (e.write_kind == 1) {
        if (e.jrq.h) return false;
        e.jfinal = e.jready = false, e.jbuf.clear(), e.jout.clear();
        if (e.wok && e.jpath[0] && !job(e.wrq, EXB_JOB_DELETE, e.jpath)) return false;
        e.jpath[0] = 0;
      }
      e.ws = Engine::kWsSource;
      return true;
    default: break;
  }
  int kind = e.write_kind;
  if (e.wok && kind == 3 && !job(e.wrq, EXB_JOB_DELETE, e.wsrc)) return false;
  if (!e.wok && kind == 3) e.recover_due = false;   // (it stays: not looked at again until the next visit)
  e.writing = false;
  if (e.wok) set_msg("saved %s", leaf(e.wpath));
  else set_msg("could not write %s", leaf(e.wpath));
  if (kind == 1 && e.state == kSaving) e.state = kOff;
  e.list_due = true;
  return true;
}

// ---- UNDO REPLAY's backup: a set's files, one after the other
Take& entry(int s, int k) { return k ? E->rst[s].extra[k - 1] : E->rst[s].backup; }
void backup_path(char* o, int cap, int slot, int k) {
  if (k) sniprintf(o, (size_t)cap, "%s/.backup-%d-%d.json", E->bdir, slot, k);
  else sniprintf(o, (size_t)cap, "%s/.backup-%d.json", E->bdir, slot);
}
void index_parse() {                       // "next N", "counts C1 .. C8"
  Engine& e = *E;
  e.bseq = 1;
  for (int& c : e.slotn) c = 0;
  if (e.brq.code != EXB_DONE_OK || e.brq.n > 200) return;
  char* t = (char*)e.bbuf.p;
  t[e.brq.n] = 0;
  if (!strncmp(t, "next ", 5) && atoi(t + 5) > 0) e.bseq = (uint32_t)atoi(t + 5);
  const char* c = strchr(t, '\n');
  for (int k = 1; c && k <= kBackupSlots; ++k) {
    while (*c && (*c < '0' || *c > '9')) ++c;
    if (!*c) break;
    e.slotn[k] = atoi(c);
    while (*c >= '0' && *c <= '9') ++c;
  }
}
// The confirm's set (Restore writes nothing before backup_done). p0 and more are rst[ri]'s own, so only what a file has
// beside the dumps is put in here.
bool EnginePort::backup(const Take& p0, const Take* const*, int n, bool partial) {
  Engine& e = *E;
  int s = e.ri;
  e.bs = 0, e.bset = s, e.brelink = false;
  e.setn[s] = 1 + n, e.setmk[s] = e.mutes >= 0, e.setpart[s] = partial;
  folder(e.bdir, sizeof e.bdir);
  for (int k = 0; k <= n; ++k) {
    Take& t = entry(s, k);
    sniprintf(t.project, sizeof t.project, "%s", project);
    t.cfg = e.cfg;
  }
  Take& t = entry(s, 0);
  (void)p0;
  t.tempo = e.tempo, t.mutes = e.mutes >= 0 ? (uint32_t)e.mutes : 0;
  snapshot(t);
  return true;
}
// The take's pattern X linked its start pattern to another kit: that kit into entry k, on the card before kit X is written
bool EnginePort::relink(int k, const Buf& kit) {
  Engine& e = *E;
  if (e.bnew) undo_take_over();
  int s = e.cur;
  if (k < 0 || k >= e.setn[s] || e.bs >= 0) return false;
  Buf& b = entry(s, k).kit2;
  b.clear();
  b.add(kit.p, kit.n);
  e.bs = 4, e.bset = s, e.bk = k, e.bend = k + 1, e.brelink = true, e.btext = false;
  return true;
}
void backup_end(bool ok) {
  Engine& e = *E;
  int s = e.bset;
  e.bs = -1;
  if (e.brelink) {
    if (!ok) entry(s, e.bk).kit2.clear();  // (that kit stays as it is on the Rytm; the card keeps the file before)
    return e.rst[s].relink_done(ok, e.ms, *port);
  }
  if (ok) {
    e.bnew = true;
    set_msg("backup written: .backup-%d (%d file%s)", e.setslot[s], e.setn[s], e.setn[s] > 1 ? "s" : "");
  }
  e.rst[s].backup_done(ok, e.ms, *port);
}
bool backup_step() {
  Engine& e = *E;
  if (e.bs < 0) {
    if (e.brq.done) e.brq = Req();         // (cancelled: its last job's end)
    return false;
  }
  const int s = e.bset;
  char p[96];
  switch (e.bs) {
    case 0:                                // (a job of a set cancelled before this one)
      if (e.brq.h && !e.brq.done) return false;
      e.brq = Req(), e.bs = 1;
      return true;
    case 1:
      sniprintf(p, sizeof p, "%s/.backups.txt", e.bdir);
      if (!e.bseq) {
        if (!async(e.brq, [&] { return exb_file_read(p, 0, e.bbuf.p, 256); })) return false;
        index_parse();
      }
      e.setslot[s] = (int)((e.bseq - 1) % kBackupSlots) + 1;
      if (e.undo && e.setslot[s] == e.setslot[1 - s]) ++e.bseq, e.setslot[s] = (int)((e.bseq - 1) % kBackupSlots) + 1;
      e.bk = e.setn[s];
      e.bs = 2;
      return true;
    case 2: {                              // the slot's older, longer set: its extra files; then who is next, before any file
      int slot = e.setslot[s];
      if (e.bk < e.slotn[slot]) {
        backup_path(p, sizeof p, slot, e.bk);
        if (!job(e.brq, EXB_JOB_DELETE, p)) return false;
        return ++e.bk, true;
      }
      e.slotn[slot] = e.setn[s], ++e.bseq;
      for (int k = 0; k < e.setn[s]; ++k)
        sniprintf(entry(s, k).name, sizeof entry(s, k).name, "backup %u: %d of %d", (unsigned)(e.bseq - 1), k + 1, e.setn[s]);
      e.bbuf.clear();
      e.bbuf.addf("next %u\ncounts", (unsigned)e.bseq);
      for (int k = 1; k <= kBackupSlots; ++k) e.bbuf.addf(" %d", e.slotn[k]);
      e.bbuf.addc('\n');
      e.bs = 3;
      return true;
    }
    case 3:
      sniprintf(p, sizeof p, "%s/.backups.txt", e.bdir);
      if (!async(e.brq, [&] { return exb_file_write(p, e.bbuf.p, e.bbuf.n); })) return false;
      if (e.brq.code != EXB_DONE_OK) return backup_end(false), true;
      e.bk = 0, e.bend = e.setn[s], e.btext = false, e.bs = 4;
      return true;
    default:
      if (!e.btext) {
        e.bgen.begin(&entry(s, e.bk), false);
        e.bbuf.clear();
        return e.btext = true;
      }
      if (e.bgen.stage != 3) {
        e.bgen.next(e.bbuf);
        return true;
      }
      backup_path(p, sizeof p, e.setslot[s], e.bk);
      if (!async(e.brq, [&] { return exb_file_write(p, e.bbuf.p, e.bbuf.n); })) return false;
      e.btext = false;
      if (e.brq.code != EXB_DONE_OK) return backup_end(false), true;
      if (++e.bk < e.bend) return true;
      if (e.brelink) --e.bk;
      return backup_end(true), true;
  }
}

// ---- the journal: its header (the start's dumps) from PLAY on, then the events every bar or 64 of them
bool journal_fill() {
  Engine& e = *E;
  if (!e.jpath[0] || e.jbuf.n > kJournal - 16384 || (e.jended && e.jfinal)) return false;
  if (e.jheader) {
    if (!e.jgen.next(e.jbuf)) e.jheader = false, e.jready = true;
    return true;
  }
  int n = e.take.n;
  if (e.jfinal) {
    e.jrun = n;
  } else if (e.jwritten >= e.jrun) {
    if (!e.rec.on) return false;
    uint32_t bar = e.rec.clk.at(now_frame()) / kBar;
    if (n - e.jwritten < 64 && bar == e.jbar) return false;
    e.jbar = bar;
    e.jrun = n - 1;                        // (the newest may still be thinned)
    if (e.jwritten >= e.jrun) return false;
  }
  char b[160];
  for (int i = 0; i < kEvents && e.jwritten < e.jrun; ++i, ++e.jwritten) {
    int k = event_json(e.take.ev[e.jwritten], b, sizeof b);
    e.jbuf.add(b, k), e.jbuf.addc('\n');
  }
  if (e.jwritten < e.jrun) return true;
  if (e.jfinal) e.jbuf.addf("{\"end\":%u}\n", (unsigned)e.take.end), e.jended = true;
  return e.jready = true;
}
// A job at a time. One that failed left the file as it was: the same lines again a second later
void journal_step() {
  Engine& e = *E;
  if (!e.jout.n) {
    if (!e.jbuf.n || !e.jready || !e.jpath[0]) return;
    Buf t = e.jout;
    e.jout = e.jbuf, e.jbuf = t;
    e.jready = false;
  }
  if (e.jretry && (int32_t)(e.ms - e.jretry) < 0) return;
  if (!async(e.jrq, [&] { return exb_file_append(e.jpath, e.jout.p, e.jout.n); })) return;
  if (e.jrq.code != EXB_DONE_OK) {
    if (++e.jfails == 1) set_msg("cannot write the journal %s", leaf(e.jpath));
    e.jretry = (e.ms + 1000) | 1;
    return;
  }
  e.jout.clear();
  e.jretry = 0, e.jfails = 0;
  if (e.jended && !e.jbuf.n) e.jfinal = false;
}

// ---- the reader: a take, or a journal a power cut left
bool read_begin(const char* path, bool recover) {
  Engine& e = *E;
  if (e.rs) return false;
  sniprintf(e.rpath, sizeof e.rpath, "%s", path);
  e.rtext.clear();
  e.rs = Engine::kRsHead, e.read_recover = recover, e.rfirst = true, e.reof = false;
  e.roff = 0, e.rat = e.rn = 0;
  e.scan = Scan(), e.scan.big = -1;
  return true;
}
constexpr uint8_t kNot64 = 0xFF;
constexpr struct Table64 {
  uint8_t v[256];
  constexpr Table64() : v() {
    for (int i = 0; i < 256; ++i) v[i] = kNot64;
    for (int i = 0; i < 26; ++i) v['A' + i] = (uint8_t)i, v['a' + i] = (uint8_t)(26 + i);
    for (int i = 0; i < 10; ++i) v['0' + i] = (uint8_t)(52 + i);
    v['+'] = 62, v['/'] = 63;
  }
} k64;
// A header's characters into the text, a string of more than kLongAt of them (a dump) decoded into a Buf of its own with
// "#<n>" standing for it (json.cpp read_b64). How many of p[0..n) it took; end: the header is whole
constexpr int kLongAt = 512;
int scan(const char* p, int n) {
  Engine& e = *E;
  Scan& s = e.scan;
  int i = 0;
  while (i < n && !s.end) {
    if (s.big >= 0) {
      Buf* b = s.big < kLongs ? &e.longs[s.big] : nullptr;
      for (; i < n && p[i] != '"'; ++i) {
        if (p[i] == '=' || s.bad) continue;
        uint8_t v = k64.v[(uint8_t)p[i]];
        if (v == kNot64) { s.bad = true; continue; }
        s.acc = s.acc << 6 | v, s.bits += 6;
        if (s.bits < 8) continue;
        s.bits -= 8;
        if (b && b->n < b->cap) b->p[b->n++] = (uint8_t)(s.acc >> s.bits);
        else if (b) s.bad = true;
      }
      if (i == n) break;
      e.rtext.addc('#'), e.rtext.addc(b && !s.bad ? (char)('0' + s.big) : '!');
      s.big = -1, s.run = 0;               // (its closing quote below)
    }
    char c = p[i++];
    if (!e.rtext.addc(c)) { s.bad = s.end = true; break; }
    if (s.str) {
      if (s.esc) s.esc = false;
      else if (c == '\\') s.esc = true, s.run = -(1 << 30);   // (no dump: not measured)
      else if (c == '"') {
        s.str = false;
        s.events = s.depth == 1 && s.run == 6 && !memcmp(e.rtext.p + e.rtext.n - 7, "events", 6);
      } else if (++s.run == kLongAt) {     // a dump: what is here of it goes the same way
        s.big = s.slots < kLongs ? s.slots++ : kLongs;
        s.acc = 0, s.bits = 0, s.bad = false;
        if (s.big < kLongs) e.longs[s.big].clear();
        e.rtext.n -= kLongAt;
        char had[kLongAt];
        memcpy(had, e.rtext.p + e.rtext.n, kLongAt);
        scan(had, kLongAt);
      }
      continue;
    }
    if (c == '"') s.str = true, s.run = 0;
    else if (c == '{' || c == '[') {
      ++s.depth;
      if (c == '[' && s.events) s.end = true;
      s.events = false;
    } else if (c == '}' || c == ']') s.end = --s.depth <= 0;
    else if (c == ',') s.events = false;
  }
  return i;
}
void read_end(bool ok, const char* why) {
  Engine& e = *E;
  e.rs = Engine::kRsNone;
  if (e.read_recover) return;
  e.take_valid = ok, ++e.take_gen;
  if (e.state == kLoading) e.state = kOff;
  if (!ok) return set_msg("cannot read the take: %s", why);
  set_msg("loaded %s", e.take.name);
  for (int i = 0; i < e.ntakes; ++i)
    if (!strcmp(e.takes[i], e.take.name)) e.take_i = i;
}
// The text's window moved past `used` and filled again; false: nothing more to come, or the reader waits
bool top_up(int used) {
  Engine& e = *E;
  if (e.rat >= e.rn) return false;
  e.rtext.n -= used;
  memmove(e.rtext.p, e.rtext.p + used, (size_t)e.rtext.n);
  int k = e.rn - e.rat, room = e.rtext.cap - 1 - e.rtext.n;
  if (k > room) k = room;
  if (k <= 0) return false;
  e.rtext.add(e.raw + e.rat, k);
  e.rat += k;
  return true;
}
bool read_step() {
  Engine& e = *E;
  if (!e.rs) return false;
  if (e.rs == Engine::kRsBad) {
    if (!job(e.rrq, EXB_JOB_MOVE, e.rpath, e.rbad)) return false;
    if (e.rrq.code != EXB_DONE_OK) e.recover_due = false;   // (it stays: not looked at again until the next visit)
    e.rs = Engine::kRsNone;
    return true;
  }
  if (e.rat >= e.rn && !e.reof) {
    if (!async(e.rrq, [&] { return exb_file_read(e.rpath, e.roff, e.raw, kRaw); })) return false;
    if (e.rrq.code != EXB_DONE_OK) {
      if (e.read_recover) e.recover_due = false;
      if (e.rfirst && !e.read_recover) {   // not there: the take before stays
        e.rs = Engine::kRsNone, e.take_i = e.rtake_i;
        if (e.state == kLoading) e.state = kOff;
        set_msg("cannot read %s", leaf(e.rpath));
        return true;
      }
      return read_end(false, "a card error"), true;
    }
    if (e.rfirst && !e.read_recover) e.take_valid = false, ++e.take_gen;
    e.rfirst = false, e.rat = 0, e.rn = e.rrq.n, e.roff += (uint64_t)e.rn, e.reof = e.rn < kRaw;
    return true;
  }
  switch (e.rs) {
    case Engine::kRsHead: {
      int k = e.rn - e.rat < 4096 ? e.rn - e.rat : 4096;
      e.rat += scan((const char*)e.raw + e.rat, k);
      if (!e.scan.end && !(e.reof && e.rat >= e.rn)) return true;
      if (!e.read_recover) return e.rs = Engine::kRsBegin, true;
      if (!e.scan.end || !recover_head((const char*)e.rtext.p, e.rtext.n, &e.scratch)) {
        set_msg("cannot recover %s", leaf(e.rpath));
        sniprintf(e.rbad, sizeof e.rbad, "%s.bad", e.rpath);
        e.rs = Engine::kRsBad;
        return true;
      }
      e.rtext.clear(), e.rd.pos = 0, e.rlast = 0;
      e.rs = Engine::kRsLines;
      return true;
    }
    case Engine::kRsBegin:                 // (what follows "events":[ in view too)
      top_up(0);
      e.rd.begin((const char*)e.rtext.p, e.rtext.n, &e.take);
      e.rs = Engine::kRsEvents;
      if (!e.rd.step(0)) read_end(e.rd.ok, e.rd.err);
      return true;
    case Engine::kRsEvents: {
      int left = e.rtext.n - e.rd.pos;
      bool all = e.reof && e.rat >= e.rn;
      if (!all && (left < 8192 || e.rd.stage == 2)) {
        int used = e.rd.pos;
        if (!top_up(used)) return read_end(false, "text after the events"), true;
        e.rd.base += used, e.rd.pos = 0, e.rd.n = e.rtext.n;
        return true;
      }
      if (!e.rd.step(kEvents)) read_end(e.rd.ok, e.rd.err);
      return true;
    }
    default: {
      for (int k = 0; k < kEvents; ++k) {
        const char* p = (const char*)e.rtext.p + e.rd.pos;
        int left = e.rtext.n - e.rd.pos, l = 0;
        while (l < left && p[l] != '\n') ++l;
        if (l == left) {
          if (!(e.reof && e.rat >= e.rn) && left < 4096) {
            int used = e.rd.pos;
            e.rd.pos = 0;
            if (top_up(used) || e.rat >= e.rn) return true;
          }
          break;                           // the end, or a cut last line: dropped
        }
        e.rd.pos += l + 1;
        if (!recover_line(p, l, &e.scratch, &e.rlast)) { l = -1; }
        if (l < 0) break;
        if (k == kEvents - 1) return true;
      }
      recover_end(&e.scratch, e.rlast);
      e.rs = Engine::kRsNone;
      char p[96];
      sniprintf(p, sizeof p, "%s", e.rpath);
      p[strlen(p) - 1] = 0;                // .jsonl -> .json
      log("song: recovered %d events from %s", e.scratch.n, e.rpath);
      sniprintf(e.wsrc, sizeof e.wsrc, "%s", e.rpath);
      if (!write_begin(&e.scratch, p, 3)) e.recover_due = true;
      return true;
    }
  }
}
void load_take(int i) {
  Engine& e = *E;
  if (i < 0 || i >= e.ntakes || e.state != kOff) return;
  char d[48], p[96];
  folder(d, sizeof d);
  sniprintf(p, sizeof p, "%s/%s.json", d, e.takes[i]);
  if (read_begin(p, false)) e.state = kLoading, e.rtake_i = e.take_i, e.take_i = i;
}

// ---- states
void arm() {
  Engine& e = *E;
  if (e.state != kOff) return set_msg("busy (%s): not armed", state_name(e.state));
  if (patwrite::busy()) return set_msg("a FILL is writing the pattern: not armed");
  e.list_due = e.arm_due = true;           // the folder's walk first: the new take's number
}
void arm_go() {
  Engine& e = *E;
  if (e.state != kOff) return;
  if (patwrite::busy()) return set_msg("a FILL is writing the pattern: not armed");
  if (e.undo) undo_end("armed");
  e.take.clear();
  e.take_valid = true, ++e.take_gen;
  sniprintf(e.take.project, sizeof e.take.project, "%s", project);
  sniprintf(e.take.name, sizeof e.take.name, "take-%03d", e.take_hi + 1);
  folder(e.tdir, sizeof e.tdir);
  e.rec.arm(&e.take);
  e.rec.pattern = e.pattern;
  if (e.mutes >= 0) e.rec.mutes = e.take.mutes = (uint32_t)e.mutes;
  if (e.tempo) e.rec.tempo(e.tempo / 120.0, now_frame(), e.ms);
  e.state = kArming;
  poll(false);
  static const uint8_t ids[4] = {kReqGlobal, kReqKit, kReqPattern, kReqSettings};
  fetch_start(ids, 4, true);
  set_msg("arming %s: reading the Rytm", e.take.name);
  ++e.show_req;
}
void disarm() {
  Engine& e = *E;
  e.arm_due = false;
  if (e.state != kArming && e.state != kArmed) return;
  e.state = kOff;
  e.fetch_want = -1;
  e.rec.armed = false;
  e.take_valid = false, ++e.take_gen;
  set_msg("disarmed");
}
void rec_start() {
  Engine& e = *E;
  e.take.cfg = e.cfg;
  snapshot(e.take);
  e.rec.play(now_frame(), e.ms);
  e.state = kRec, ++e.take_gen;
  sniprintf(e.jpath, sizeof e.jpath, "%s/%s.jsonl", e.tdir, e.take.name);
  e.jbuf.clear(), e.jout.clear();
  e.jgen.begin(&e.take, true);
  e.jheader = true, e.jready = e.jfinal = e.jended = false;
  e.jbar = e.jretry = 0, e.jfails = e.jwritten = e.jrun = 0;
  if (e.take_hi < atoi(e.take.name + 5)) e.take_hi = atoi(e.take.name + 5);
  set_msg("recording %s", e.take.name);
}
void rec_stop() {
  Engine& e = *E;
  e.rec.stop(now_frame(), e.ms);
  e.jfinal = true;
  e.state = kSaving, ++e.take_gen;
  char p[96];
  sniprintf(p, sizeof p, "%s/%s.json", e.tdir, e.take.name);
  if (!write_begin(&e.take, p, 1)) {       // (a recovered take is being written: the journal has this one)
    set_msg("%s stays a journal for now", e.take.name);
    e.state = kOff;
    e.recover_due = true;
  } else {
    log("song: %s stopped at bar %u, %d events", e.take.name, (unsigned)(e.take.end / kBar + 1), e.take.n);
  }
}
void replay_request() {
  Engine& e = *E;
  if (e.state != kOff || !e.take_valid || !e.take.n) return set_msg("no take to replay");
  if (e.transport != 0) return set_msg("stop the Rytm first: a replay starts stopped");
  e.state = kConfirm;
  ++e.show_req;
  set_msg("replay %s? it overwrites the working kit", e.take.name);
}
void confirm() {
  Engine& e = *E;
  if (e.state != kConfirm) return set_msg("nothing to confirm");
  e.state = kOff;
  if (patwrite::busy()) return set_msg("a FILL is writing the pattern: not replayed");
  if (e.transport != 0) return set_msg("stop the Rytm first");
  // (an earlier undo stays until this replay writes: a backup that fails leaves the Rytm, and that undo, as they were)
  e.state = kRestoring;
  e.bnew = false;
  e.ri = 1 - e.cur;
  Restore& r = e.rst[e.ri];
  r.begin(&e.take, e.settings, e.ms, *port, e.pattern);
  if (r.partial) set_msg("restoring: UNDO will cover the start only (the take plays %d patterns)", r.plays);
  else set_msg("restoring: backup of %d pattern%s first", r.nvisit + 1, r.nvisit ? "s" : "");
}
void cancel() {
  Engine& e = *E;
  if (e.state == kRestoring) {             // only before anything is written
    Restore& r = e.rst[e.ri];
    if (!r.cancel(*port)) return set_msg("writing to the Rytm: wait for the restore");
    e.state = kOff;
    e.bnew = false, e.bs = -1;
    set_msg("%s", r.msg);
  } else if (e.state == kConfirm || e.state == kReplayReady || e.state == kReplaying) {
    e.state = kOff;
    e.rep.stop();
    set_msg("replay off");
  } else {
    disarm();
  }
  e.ui_question = 0;
}

// ---- UNDO REPLAY
void undo_end(const char* why) {
  Engine& e = *E;
  if (!e.undo) return;
  e.undo = false;
  e.undo_was = true, e.undo_gone = e.ms;
  sniprintf(e.undo_why, sizeof e.undo_why, "%s", why);
  log("song: UNDO REPLAY no longer offered (%s)", why);
}
void undo_take_over() {                    // the confirm's set becomes the undo's: once its replay writes to the Rytm
  Engine& e = *E;
  if (!e.bnew) return;
  e.bnew = false;
  if (e.undo) undo_end("another replay");
  e.cur = e.ri;
  e.undo_settings = e.rst[e.cur].with_settings;
  e.undo_since = e.ms;
  if (e.rst[e.cur].backup.pattern < 0 && e.setn[e.cur] > 1)
    return log("song: no UNDO REPLAY for this replay: the pattern before it was not known");
  e.undo = true;
}
bool undo_ok() {
  Engine& e = *E;
  return e.undo && e.transport == 0 && (e.state == kOff || e.state == kReplayReady) && !fill::project_loading();
}
void undo() {
  Engine& e = *E;
  if (!e.undo) return e.undo_was && e.ms - e.undo_gone < kGraceMs ? set_msg("UNDO EXPIRED (%s)", e.undo_why) : set_msg("no replay to undo");
  if (fill::project_loading()) return set_msg("project %s still loading: not undone", project);
  if (e.state != kOff && e.state != kReplayReady) return set_msg("busy (%s): not undone", state_name(e.state));
  if (e.transport != 0) return set_msg("stop the Rytm first: not undone");
  if (patwrite::busy()) return set_msg("a FILL is writing the pattern: not undone");
  e.rep.stop();
  const Take* list[kUndoMax];
  int n = e.setn[e.cur];
  for (int k = 0; k < n; ++k) list[k] = &entry(e.cur, k);
  e.state = kUndoing;
  set_msg("undoing the replay (%d pattern%s)", n, n > 1 ? "s" : "");
  e.urun.begin(list, n, e.undo_settings, e.setmk[e.cur] ? (int32_t)list[0]->mutes : -1, e.ms, *port);
}
void undo_reached(int to) {                // a replay reached pattern `to`: one not backed up ends the undo
  Engine& e = *E;
  if (!e.undo) return;
  for (int k = 0; k < e.setn[e.cur]; ++k)
    if (entry(e.cur, k).pattern == to) return;
  bool part = e.setpart[e.cur];
  undo_end(part ? "the replay left its start: UNDO covered only that" : "the replay reached a pattern not backed up");
  if (part) set_msg("UNDO ended: the take plays more than %d patterns (its start only)", kUndoMax);
  else set_msg("UNDO ended: the replay reached %c%02d, not backed up", 'A' + to / 16, to % 16 + 1);
}

void status_out() {                        // to the mod, when it changed
  Engine& e = *E;
  bool replay = e.state >= kConfirm && e.state <= kReplaying;
  uint32_t bad = config_problems(e.cfg, replay);
  int flags = (undo_ok() ? 1 : 0) | (e.settings ? 2 : 0) | (e.take_valid ? 4 : 0) | (e.take_valid && e.take.recovered ? 8 : 0) |
              (e.cfg_valid ? 16 : 0);
  uint32_t key = (uint32_t)e.state | (uint32_t)flags << 4 | bad << 9 | (e.show_req & 63) << 14 | (e.msg_n & 0xFFF) << 20;
  if (key == e.said_key || e.ms - e.said_ms < 50) return;
  e.said_key = key, e.said_ms = e.ms;
  uint8_t m[8 + sizeof e.msg] = {kSong, 1, kSongState, (uint8_t)e.state, (uint8_t)flags, (uint8_t)bad, (uint8_t)(e.show_req & 127), (uint8_t)e.ntakes};
  int n = 8;
  for (const char* t = e.msg; *t; ++t) m[n++] = (uint8_t)*t & 127;
  tell(m, n);
}
}  // namespace

bool long_text(int k, Buf& b) {            // (json.cpp: the dump the header's "#k" stands for)
  Engine& e = *E;
  if (k < 0 || k >= e.scan.slots) return false;
  Buf t = b;
  b = e.longs[k], e.longs[k] = t;
  return true;
}
const char* state_name(int s) {
  static const char* const k[] = {"off", "arming", "armed", "recording", "saving", "confirm", "restoring", "replay ready",
                                  "replaying", "loading", "undoing"};
  return s >= 0 && s <= kUndoing ? k[s] : "?";
}
void folder(char* b, int cap) {
  char k[kKeyMax];
  project_key(project, k, sizeof k);
  sniprintf(b, (size_t)cap, "songs/%s", k);
}
const Take& current() { return E->take; }

// ---- what the box says
void stepped(uint32_t ms) { E->ms = ms; }
void transport(int st, bool fresh) {
  Engine& e = *E;
  if (st == 1 && fresh && e.transport == 1) transport(0, false);   // (a start over: the stop before it)
  int was = e.transport;
  double f = now_frame();
  e.transport = st;
  if (st == 1 && was == 0) {
    if (e.state == kArmed || e.state == kArming) rec_start();
    else if (e.state == kReplayReady) {
      e.rclk.start(f);
      e.rep.begin(&e.take);
      e.rep.send_stop = !e.cfg_valid || e.cfg.transport_receive;
      e.rep.start(*port);
      e.state = kReplaying;
      set_msg("replaying %s", e.take.name);
    }
  } else if (st == 1 && was == 2) {
    e.rec.cont(f, e.ms);
    if (e.state == kReplaying) e.rclk.cont(f);
  } else if (st == 2 && was == 1) {
    e.rec.pause(f, e.ms);
    if (e.state == kReplaying) e.rclk.pause(f);
  } else if (st == 0) {
    if (e.state == kRec) rec_stop();
    else if (e.state == kReplaying) {
      e.rep.stop();
      e.state = kOff;
      set_msg("replay done: %u sent, %u not replayable", (unsigned)e.rep.sent, (unsigned)e.rep.skipped);
    }
  }
}
void mark(int64_t s16, int64_t f) {        // sixteenth s16 since the start is at frame f: what a 2C tick says upstream
  Engine& e = *E;
  if (s16 < 0) return;
  if (e.rec.on) {
    e.rec.tick((int)s16, 1 << 30, 2, (double)f);
    e.rec.clk.t = (uint32_t)(s16 * kPpq);  // (counted from the start: a mark that did not come loses nothing)
  }
  if (e.state == kReplaying) {
    e.rclk.tick((int)s16, 1 << 30, 2, (double)f);
    e.rclk.t = (uint32_t)(s16 * kPpq);
  }
}
void tempo(uint32_t tenths) {
  Engine& e = *E;
  if (!tenths || tenths * 12 == e.tempo) return;
  e.tempo = tenths * 12;
  e.rec.tempo(tenths / 10.0, now_frame(), e.ms);
  e.rclk.tempo(tenths / 10.0);
}
void state(const uint8_t* a, int n) {      // a 2D's body
  Engine& e = *E;
  double f = now_frame();
  switch (n ? a[0] : 0) {
    case 2:
      if (n < 3 || a[1] > 127) return;
      if (a[1] != e.pattern && e.pattern >= 0 && e.state == kOff && e.ms - e.pc_ms > 1000 && undo_watch())
        undo_end("the pattern changed");   // (the user's: not the report of a PC of Sidecar's within the second)
      e.pattern = a[1];
      return e.rec.pattern_state(a[1], a[2] >= 0x7F ? -1 : a[2], f, e.ms);
    case 3: {                              // 03 <to> <item> <the old pattern's sixteenth>
      if (n < 6) return;
      int from = e.pattern, pos = a[4] << 7 | a[5];
      e.pattern = a[1];
      auto at = [&](const Clock& c) {      // it falls on a sixteenth, the nearest to now
        int64_t t = ((int64_t)c.at(f) + kPpq / 2) / kPpq * kPpq - (int64_t)pos * kPpq;
        return (uint32_t)(t < 0 ? 0 : t);
      };
      e.rec.switched(from < 0 ? a[1] : from, a[1], f, e.ms);
      e.rec.clk.switched = false;
      if (e.rec.on && e.rec.sw_pending >= 0) e.take.ev[e.rec.sw_pending].t = at(e.rec.clk);
      e.rec.sw_pending = -1;
      if (e.state == kReplaying) {
        e.rep.switched(a[1], at(e.rclk), *port);
        undo_reached(a[1]);
      }
      return;
    }
    case 5:
      if (n < 3) return;
      e.mutes = (a[1] | a[2] << 7) & 0xFFF;
      return e.rec.mute_mask((uint32_t)e.mutes, f, e.ms);
    case 0x0C:
      if (n >= 2) e.rec.fill(a[1] != 0, f, e.ms);
      return;
    default: return;
  }
}
void midi(int st, int d1, int d2) {        // a channel message of the Rytm's
  Engine& e = *E;
  if ((st & 0xF0) == 0xB0 && undo_watch(true)) undo_end("the Rytm was edited");
  if ((st & 0xF0) == 0xC0 && e.transport == 1 && !e.rec.on && e.state != kReplaying) e.cfg.auto_ch = (uint8_t)((st & 15) + 1);   // the PC at PLAY
  if (e.state == kArmed || e.state == kArming || e.state == kRec) e.rec.channel((uint8_t)st, (uint8_t)d1, (uint8_t)d2, now_frame(), e.ms);
}
void sysex(const uint8_t* m, int n) {      // a stock dump
  Engine& e = *E;
  Restore& r = e.rst[e.ri];
  if (n < 15 || n > kDump - 1 || m[1] != 0 || (e.fetch_want < 0 && !r.busy() && !e.urun.busy())) return;
  int want = r.busy() ? r.want : e.urun.busy() ? e.urun.want : e.fetch_want;
  uint8_t id;
  if (want < 0 || m[6] != (uint8_t)(want - 0x10) || !dump_ok(m, n, &id)) return;
  if (r.busy()) return r.dump_in(id, m, n, e.ms, *port);
  if (e.urun.busy()) return e.urun.dump_in(id, m, n, e.ms, *port);
  if (!e.fetch_for_arm && id != kReqGlobal - 0x10) {   // song=state: the working buffer's payload, fingerprinted
    uint32_t h = 2166136261u;
    for (int i = 10; i < n - 5; ++i) h = (h ^ m[i]) * 16777619u;
    log("song: state %s %08x (%d B)", id == kReqKit - 0x10 ? "kit" : "pattern", (unsigned)h, n);
  } else if (id == kReqGlobal - 0x10) {
    uint8_t u[kGlobalBytes + 8];
    int k = unpack7(m + 10, n - 15, u, sizeof u);
    MidiConfig c = e.cfg;
    if (parse_global(u, k, &c)) e.cfg = c, e.cfg_valid = true;
    if (e.fetch_for_arm && e.state == kArming) e.take.global.clear(), e.take.global.add(m, n);
  } else if (e.state == kArming) {
    Buf& b = id == kReqKit - 0x10 ? e.take.kit : id == kReqPattern - 0x10 ? e.take.pat : e.take.settings;
    b.clear();
    b.add(m, n);
  }
  fetch_next();
}
void project_changed() {                   // a name, or a load: its takes, its journals
  Engine& e = *E;
  ++e.project_gen;
  e.list_due = e.recover_due = true;
  e.take_hi = 0, e.bseq = 0;
  undo_end("another project");
}
bool recording() { return E->state == kRec || E->state == kSaving; }
void list_again() { E->list_due = true; }  // (another service put takes into the folder)
void message(const uint8_t* b, int n) {    // the 64's body
  Engine& e = *E;
  if (n >= 1 && b[0] == kSongProject) {
    char was[sizeof project];
    memcpy(was, project, sizeof was);
    int k = n - 1 < (int)sizeof project - 1 ? n - 1 : (int)sizeof project - 1;
    memcpy(project, b + 1, (size_t)k), project[k] = 0;
    if (strcmp(was, project)) project_changed();
  } else if (n == 1 + 24 + 12 + 1 && b[0] == kSongFx) {
    Fx f;
    f.known = true, memcpy(f.send, b + 1, 24), memcpy(f.knob, b + 25, 12), f.route = b[37];
    fx_now(f);
  } else if (n == 1 && b[0] == kSongState) {
    e.said_key = 0, e.said_ms = e.ms - 1000;
  }
}
void done(int h, int code, int n) {
  Engine& e = *E;
  for (Req* r : {&e.jrq, &e.wrq, &e.brq, &e.rrq, &e.lrq})
    if (r->h && r->h == h) r->done = true, r->code = code, r->n = n;
}
void link_lost() {                         // the box starts over: it plays nothing, and knows nothing of what was asked
  Engine& e = *E;
  if (e.transport) transport(0, false);
  e.out_at = e.out_n = 0, e.out_ms = 0;
  e.pattern = -1, e.mutes = -1, e.fx.known = false;
  e.said_key = 0;
}

void tick(uint32_t ms) {
  Engine& e = *E;
  e.ms = ms;
  if (e.project_n != project_id()) e.project_n = project_id(), project_changed();
  flush();
  Restore& r = e.rst[e.ri];
  if (e.fetch_want >= 0 && ms - e.fetch_ms > (e.fetch_tries > 1 ? 2 * kDumpTimeoutMs : kDumpTimeoutMs)) {
    if (e.fetch_tries < kDumpTries) {
      ++e.fetch_tries, e.fetch_ms = ms;
      request((uint8_t)e.fetch_want);
    } else {
      log("song: no answer to the dump request %02x", (unsigned)e.fetch_want);
      fetch_next();
    }
  }
  if (ms - e.poll_ms >= 10 && e.state >= kArming && e.state <= kRec) e.poll_ms = ms, poll(e.state == kRec);
  if (r.busy()) r.tick(ms, *port);
  if (r.wrote && e.bnew) undo_take_over();
  if (e.state == kRestoring && !r.busy()) {
    e.bnew = false, e.bs = -1;
    if (r.st == Restore::kDone) {
      e.state = kReplayReady;
      set_msg("%s: PLAY replays", r.msg);
    } else {
      e.state = kOff;
      set_msg("%s%s", r.msg, e.undo && r.wrote ? " (UNDO offered)" : "");
    }
  }
  if (e.urun.busy()) e.urun.tick(ms, *port);
  if (e.state == kUndoing && !e.urun.busy()) {
    e.state = kOff;
    bool ok = e.urun.st == UndoRun::kDone;
    if (ok) undo_end("undone");
    set_msg("%s%s", e.urun.msg, !ok && e.undo ? " (UNDO kept)" : "");
  }
  if (e.undo) {                            // the wait runs while the Rytm is stopped and the replay off or ready
    if ((e.state != kOff && e.state != kReplayReady) || e.transport != 0) e.undo_since = ms;
    else if (ms - e.undo_since >= kUndoMs) undo_end("30 s stopped");
  }
  if (e.state == kReplaying) e.rep.advance(e.rclk.at(now_frame()), *port);
  if (e.state == kReplaying && e.rep.ended) {   // the take's end (its STOP)
    e.rep.stop();
    e.state = kOff;
    if (e.rep.send_stop) set_msg("replay at its end: STOP sent (%u events)", (unsigned)e.rep.sent);
    else set_msg("replay at its end: stop the Rytm (TRANSP RCV off)");
  }
  // FILL keeps out of the way of the song's own dumps
  rytm_dump::set_hold(e.state == kArmed || e.state == kRec ? 1
                      : e.state == kArming || e.state == kRestoring || e.state == kReplaying || e.state == kUndoing ? 2 : 0);
  status_out();
}
bool idle() {
  Engine& e = *E;
  journal_step();
  return e.more = journal_fill() || backup_step() || write_step() || read_step() || list_step();
}
uint32_t wake_us() {
  Engine& e = *E;
  if (e.more || e.out_n || e.state == kReplaying) return 1000;
  bool wait = e.state != kOff || e.undo || e.fetch_want >= 0 || e.jpath[0] || e.jout.n || e.writing || e.rs || e.listing || e.list_due || e.recover_due ||
              e.bs >= 0;
  return wait ? 10000 : 0;
}

bool command(const char* p, char* o, int cap) {
  if (strncmp(p, "song", 4) || (p[4] && p[4] != '=')) return false;
  Engine& e = *E;
  const char* v = p[4] ? p + 5 : "";
  if (!strcmp(v, "arm")) arm();
  else if (!strcmp(v, "disarm")) disarm();
  else if (!strcmp(v, "replay")) replay_request();
  else if (!strcmp(v, "confirm")) confirm();
  else if (!strcmp(v, "cancel") || !strcmp(v, "stop")) cancel();
  else if (!strcmp(v, "mark")) e.rec.mark(now_frame(), e.ms);
  else if (!strcmp(v, "undo")) undo();
  else if (!strcmp(v, "show")) ++e.show_req;
  else if (!strcmp(v, "check") || !strcmp(v, "state")) {
    static const uint8_t cfg[1] = {kReqGlobal}, now[2] = {kReqKit, kReqPattern};
    if (e.fetch_want < 0) v[0] == 'c' ? fetch_start(cfg, 1, false) : fetch_start(now, 2, false);
  } else if (!strncmp(v, "log:", 4)) e.trace = !strcmp(v + 4, "on");
  else if (!strcmp(v, "list")) e.list_due = true;
  else if (!strcmp(v, "next")) load_take(e.take_i < 0 ? e.ntakes - 1 : e.take_i + 1);
  else if (!strcmp(v, "prev")) load_take(e.take_i < 0 ? e.ntakes - 1 : e.take_i - 1);
  else if (!strncmp(v, "load:", 5)) {
    int i = -1;
    for (int k = 0; k < e.ntakes; ++k)
      if (!strcmp(e.takes[k], v + 5)) i = k;
    if (i < 0) return sniprintf(o, (size_t)cap, "song: no take %s", v + 5), true;
    load_take(i);
  } else if (!strncmp(v, "settings:", 9)) e.settings = !strcmp(v + 9, "on");
  else if (v[0])
    return sniprintf(o, (size_t)cap, "song=arm|disarm|replay|confirm|cancel|mark|undo|check|list|load:NAME|next|prev|settings:on|off|show, not \"%s\"", v), true;
  bool replay = e.state >= kConfirm && e.state <= kReplaying;
  uint32_t t = e.state == kRec ? e.rec.clk.at(now_frame()) : e.state == kReplaying ? e.rclk.at(now_frame()) + (uint32_t)e.rep.offset : 0;
  char bad[96];
  config_text(config_problems(e.cfg, replay), bad, sizeof bad);
  sniprintf(o, (size_t)cap, "song: %s, take %s (%d events, bar %u), %d takes, config %s, replay %u sent %u skipped %u pcs %u reanchors; %s",
            state_name(e.state), e.take_valid ? e.take.name : "-", e.take_valid ? e.take.n : 0, (unsigned)(t / kBar + 1), e.ntakes,
            bad[0] ? bad : "ok", (unsigned)e.rep.sent, (unsigned)e.rep.skipped, (unsigned)e.rep.pcs, (unsigned)e.rep.reanchors, e.msg);
  return true;
}

// ---- the SONG page (upstream's ui/page_song.cpp)
Status status() {
  Engine& e = *E;
  Status s = {};
  s.state = e.state;
  s.t_now = e.state == kRec ? e.rec.clk.at(now_frame()) : e.state == kReplaying ? e.rclk.at(now_frame()) + (uint32_t)e.rep.offset : 0;
  s.length = e.take_valid ? (e.state == kRec ? s.t_now : e.take.end) : 0;
  s.events = e.take_valid ? (uint32_t)e.take.n : 0;
  s.tempo = e.tempo;
  s.pattern = e.pattern;
  s.take_i = e.take_i, s.takes = e.ntakes;
  bool replay = e.state >= kConfirm && e.state <= kReplaying;
  s.problems = config_problems(replay && e.take_valid && !e.cfg_valid ? e.take.cfg : e.cfg, replay);
  s.cfg_valid = e.cfg_valid, s.settings = e.settings, s.recovered = e.take_valid && e.take.recovered;
  s.cfg_wrong = (int8_t)(e.cfg_valid ? config_wrong(e.cfg) : -1);
  s.undo = undo_ok();
  s.undo_t5 = s.undo || (e.undo_was && e.ms - e.undo_gone < kGraceMs);
  sniprintf(s.name, sizeof s.name, "%s", e.take_valid ? e.take.name : "");
  sniprintf(s.project, sizeof s.project, "%s", project);
  sniprintf(s.msg, sizeof s.msg, "%s", e.msg);
  return s;
}
const Take* shown(uint32_t* gen) { return *gen = E->take_gen, E->take_valid ? &E->take : nullptr; }
uint32_t show_requests() { return E->show_req; }
void show() {                              // (as upstream: a page not in its list yet is put there by song=show)
  if (!page_shown()) ++E->show_req;
}
bool page_shown() { return E->state != kOff || E->take_valid || E->ntakes > 0 || E->show_req > 0; }
int ui_question() { return E->ui_question; }
// T1 ARM / DISARM, T2 REPLAY, T3 MARK, T4 the MIDI CONFIG's how-to, T5 UNDO REPLAY; YES / NO answer the question
bool ui_key(int code) {
  Engine& e = *E;
  switch (code) {
    case 0x44:                             // YES
      if (e.state == kConfirm) return confirm(), true;
      if (e.ui_question != 2) return false;
      return e.ui_question = 0, true;
    case 0x45:                             // NO
      if (e.ui_question == 2) return e.ui_question = 0, true;
      if (e.state == kConfirm) return cancel(), true;
      return false;
    case 0:
      if (e.state == kOff) arm();
      else if (e.state == kArming || e.state == kArmed) disarm();
      return true;
    case 1:
      if (e.state == kOff) replay_request();
      else if (e.state == kReplayReady || e.state == kReplaying || e.state == kConfirm) cancel();
      return true;
    case 2: return e.rec.mark(now_frame(), e.ms), true;
    case 3: return e.ui_question = e.ui_question == 2 ? 0 : 2, true;
    case 4:
      if (undo_ok()) undo();
      else if (!e.undo && e.undo_was && e.ms - e.undo_gone < kGraceMs)   // a late press: said
        set_msg(strcmp(e.undo_why, "undone") ? "UNDO EXPIRED (%s)" : "the replay is undone already", e.undo_why);
      return true;
    default: return code >= 0 && code < 16;
  }
}

// ---- the memory: the instance's, given out once
void begin(void* mem) {
  uint8_t* p = (uint8_t*)mem;
  auto take = [&](size_t n) {
    uint8_t* q = p;
    p += (n + 63) & ~(size_t)63;
    return q;
  };
  auto buf = [&](Buf& b, int cap) { b.p = take((size_t)cap), b.cap = cap; };
  E = new (take(sizeof(Engine))) Engine;
  port = new (take(sizeof(EnginePort))) EnginePort;
  Engine& e = *E;
  for (Take* t : {&e.take, &e.scratch}) {
    t->ev = (Ev*)take(sizeof(Ev) * kMaxEvents), t->cap = kMaxEvents;
    for (Buf* b : {&t->kit, &t->pat, &t->settings, &t->global, &t->kit2}) buf(*b, kDump);
    t->clear();
  }
  for (Restore& r : e.rst) {
    buf(r.backup.settings, kDump);
    for (int k = 0; k < kUndoMax; ++k) {
      Take& t = k ? r.extra[k - 1] : r.backup;
      for (Buf* b : {&t.kit, &t.pat, &t.kit2}) buf(*b, kDump);
      t.clear();
    }
    for (Buf* b : {&r.relinked, &r.vkit, &r.vpat}) buf(*b, kDump);
  }
  buf(e.urun.vkit, kDump), buf(e.urun.vpat, kDump);
  for (Buf& b : e.longs) buf(b, kDump);
  buf(e.jbuf, kJournal), buf(e.jout, kJournal), buf(e.wbuf, kWrite), buf(e.bbuf, kFile), buf(e.rtext, kText);
  e.raw = take(kRaw), e.out = take(kOut);
  static_assert(sizeof(Engine) + 2 * sizeof(Ev) * kMaxEvents + (10 + 2 * (1 + 3 * kUndoMax + 3) + 2 + kLongs) * (kDump + 64) +
                        2 * kJournal + kWrite + kFile + kText + kRaw + kOut + 1024 <= kBytes, "song::kBytes");
  config_default(&e.cfg);
  for (int t = 0; t < kTracks; ++t) e.mach[t] = e.src[t] = -2;
  e.project_n = project_id(), project_changed();
  exb_web_folder("songs", 0, 1);           // the takes, for the mod's page to download
}
}  // namespace song
}  // namespace core
