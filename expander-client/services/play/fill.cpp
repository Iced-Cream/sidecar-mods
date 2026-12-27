// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/fill.cpp - FILL (upstream docs/FILL.md): values put on a track's trigs as the Rytm's own p-locks, by reading
// its pattern as a stock dump, changing it and writing it back. The patch (core/seq/lockfill) and the writer with its
// guards (core/seq/patwrite) are upstream's; this is what core/ui/page_fill.cpp (sidecar-firmware ace19d7) does around
// them, for a sender that says itself what the target and the values are (65): a job's patch, its result as text, the one
// undo. The page is fill_page.cpp's; the writer, the project's number and the way to the box are here for both.
#include "exb.h"
#include "hooks.h"
#include "page.h"
#include "play.h"
#include "pool/pool.h"
#include "seq/lockfill.h"
#include "seq/patwrite.h"
#include "seq/rytm_dump.h"

extern "C" void* memcpy(void*, const void*, size_t);

// The writer's buffers (upstream takes them from the heap the first time): the blob's own, since a control instance
// may only allocate in make(). They are never given back.
namespace {
alignas(16) uint8_t arena[4 * core::rytm_dump::kAnswer + 4 * core::rytm_dump::kRecord + 8 * 16];   // (and the last record's)
size_t arena_used;
}  // namespace
void* operator new[](size_t n) {
  n = (n + 15) & ~(size_t)15;
  if (n > sizeof arena - arena_used) return nullptr;
  void* p = arena + arena_used;
  return arena_used += n, p;
}

namespace core {
namespace lf = lockfill;

// ---- the project: its records leave as it changes and come back with the new one's (EXB_EV_PROJECT)
namespace {
uint32_t project_n = 1;
bool leaving;
}  // namespace
uint32_t project_id() {
  uint8_t b;
  bool away = exb_rec_get(0, 0, &b, 0) == -2;
  if (away && !leaving) ++project_n;
  leaving = away;
  return project_n;
}

namespace fill {
namespace {
constexpr int kSetMax = 1024;            // values FROM .. TO, as upstream
constexpr uint32_t kSendMs = 60;         // a message the box's port has no room for is tried this long; the writer's
                                         // verify comes 120 ms after a write
struct Request {
  uint8_t job;
  int track;
  lf::Target g;
  lf::Options o;
};
Request R;                               // the job under way
uint16_t set[kSetMax], seq_v[lf::kSteps];
int nset;
uint32_t seen;                           // patwrite::jobs() when it started
int written;                             // the trigs it wrote
lf::Saved pending, pafter;               // the target before and after its patch
lf::Saved undo, after;                   // ... of the last fill or clear, and how it left the target
int undo_pattern;
uint32_t undo_project, job_project;
char text[28];

// The message on its way to the box (upstream's writer sends a dump in pieces)
uint8_t out[rytm_dump::kAnswer];
int nout;
bool out_ready;
uint32_t out_ms, out_switch, out_dirty, out_project;

void say(uint8_t job, int state, const char* t) {
  uint8_t m[4 + 1 + sizeof text] = {kFillJob, 1, job, (uint8_t)state, (uint8_t)undo.valid};
  int n = 5;
  for (; *t && n < (int)sizeof m; ++t) m[n++] = (uint8_t)*t;
  tell(m, n);
}

// ---- the patches, on the pattern as read
int patch_values(uint8_t* rec, void*) {
  uint8_t steps[lf::kSteps];
  int n = lf::steps_for(rec, R.track, R.g, R.o, steps);
  if (!n) return lf::kNoTrigs;
  if (R.job == kValues && !nset) return lf::kNoValues;
  lf::save(rec, R.track, R.g, &pending);
  int r;
  if (R.job == kValues) {
    lf::sequence(set, nset, n, R.o, seq_v);
    r = lf::fill(rec, R.track, R.g, steps, seq_v, n);
  } else {
    r = lf::clear(rec, R.track, R.g, steps, n);
  }
  lf::save(rec, R.track, R.g, &pafter);
  written = n;
  return r;
}
int patch_undo(uint8_t* rec, void*) {
  if (patwrite::read_pattern() != undo_pattern || project_id() != undo_project) return lf::kChanged;
  lf::Saved now;
  lf::save(rec, undo.track, undo.g, &now);
  if (!lf::equal(now, after)) return lf::kChanged;   // edited since: not put back over that
  return lf::restore(rec, undo);
}

void refuse(uint8_t job, const char* t) { say(job, kNot, t); }

void start(const Request& r) {
  if (R.job || patwrite::busy()) return refuse(r.job, patwrite::why_text(patwrite::kWhyRunning));
  if (r.job == kUndo) {
    if (!undo.valid) return refuse(r.job, "NOTHING TO UNDO");
    int ap = rytm_dump::active_pattern();
    if (ap >= 0 && ap != undo_pattern) return undo = lf::Saved(), refuse(r.job, "UNDO EXPIRED (PATTERN)");
    if (project_id() != undo_project) return undo = lf::Saved(), refuse(r.job, "UNDO EXPIRED (PROJECT)");
  }
  project_id();
  if (leaving) return refuse(r.job, patwrite::why_text(patwrite::kWhyProject));
  R = r, written = 0, job_project = project_id();
  seen = patwrite::jobs();
  if (!patwrite::start(r.job == kUndo ? patch_undo : patch_values, nullptr)) {
    R.job = 0;
    return refuse(r.job, patwrite::why_text(patwrite::why()));
  }
  say(r.job, kRunning, r.job == kValues ? "FILLING.." : r.job == kClear ? "CLEARING.." : "UNDOING..");
}

void ended() {
  const uint8_t job = R.job;
  R.job = 0;
  if (patwrite::state() != patwrite::kDone) {
    int w = patwrite::why(), pr = patwrite::patch_result();
    if (job == kUndo && w == patwrite::kWhyPatch && pr == lf::kChanged) undo = lf::Saved();
    return say(job, kNot, w == patwrite::kWhyPatch ? lf::result_text(pr) : patwrite::why_text(w));
  }
  if (job == kUndo) return undo = lf::Saved(), say(job, kIsDone, "UNDONE");
  if (!patwrite::changed()) return say(job, kIsDone, job == kValues ? "NO CHANGE" : "NOTHING TO CLEAR");
  undo = pending, after = pafter, undo_pattern = patwrite::read_pattern(), undo_project = job_project;
  sniprintf(text, sizeof text, "%s %d: FN+NO UNDO", job == kValues ? "FILLED" : "CLEARED", written);
  say(job, kIsDone, text);
}

void send() {
  // Never over what changed while it waited: the writer finds its write not taken then, and says so
  if (rytm_dump::switch_count() != out_switch || rytm_dump::dirty_count() != out_dirty || project_id() != out_project ||
      now_ms() - out_ms > kSendMs || exb_box_midi(out, nout) == 0)
    out_ready = false, nout = 0;
}
}  // namespace

// <job> <track> <where> <type> <fine> <order> <trigs> <every> <offset> <seed, two bytes> <values: coarse, fine> ...
void request(const uint8_t* b, int n) {
  if (n < 1 || b[0] < kValues || b[0] > kUndo) return;
  Request r = {};
  r.job = b[0];
  if (r.job != kUndo) {
    if (n < 11 || (n - 11) % 2 || (n - 11) / 2 > kSetMax || b[1] >= lf::kTracks || b[2] > lf::kVelocity || b[3] > 15 || b[4] > 1 ||
        b[5] >= lf::kOrders || b[6] >= lf::kTrigsModes || b[7] < 1 || b[7] > 16 || b[8] >= b[7])
      return refuse(r.job, "NOT WRITTEN");
    r.track = b[1], r.g = {b[2], b[3], b[4] != 0};
    r.o.order = b[5], r.o.trigs = b[6], r.o.every = b[7], r.o.offset = b[8], r.o.seed = (uint16_t)(b[9] << 7 | b[10]);
    if (!R.job) {
      nset = (n - 11) / 2;
      for (int i = 0; i < nset; ++i) set[i] = lf::value(b[11 + 2 * i], b[12 + 2 * i]);
    }
  }
  start(r);
}

static void poll() {                       // whose job it was sees its end before another can begin
  if (R.job && !patwrite::busy() && patwrite::jobs() != seen) ended();
  page::fill_poll();
}
void answer(const uint8_t* m, int n) {
  rytm_dump::message(m, n);              // the page counts on the last pattern read
  patwrite::message(m, n);
  poll();
}

bool project_loading() { return project_id(), leaving; }

void project() {                         // the new project's records are in: what began while they were away was the old one's
  ++project_n, leaving = false;
}

void link_lost() {                       // the box starts over: what it says next names its pattern
  rytm_dump::forget_pattern();
  out_ready = false, nout = 0;
}

void tick(uint32_t ms) {
  rytm_dump::tick(ms);                    // (asks only while the touchscreen shows the pattern)
  patwrite::tick(ms);
  if (out_ready) send();
  poll();
}

uint32_t wake_us() { return out_ready ? 1000 : patwrite::busy() ? 10000 : 0; }

void reset() {
  R = Request(), undo = lf::Saved(), nout = 0, out_ready = leaving = false;
  patwrite::reset(), rytm_dump::reset();
}
}  // namespace fill

// A stock message for the box, whole or in pieces
void to_box(const uint8_t* m, int n) {
  using namespace fill;
  if (m[0] == 0xF0) nout = 0, out_ready = false;
  if (n > (int)sizeof out - nout) return;
  memcpy(out + nout, m, (size_t)n), nout += n;
  if (out[nout - 1] != 0xF7) return;
  out_ready = true, out_ms = now_ms();
  out_switch = rytm_dump::switch_count(), out_dirty = rytm_dump::dirty_count(), out_project = project_id();
  send();
}
}  // namespace core
