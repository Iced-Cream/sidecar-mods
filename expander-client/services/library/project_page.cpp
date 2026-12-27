// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/project_page.cpp - see project_page.h.
#include "project_page.h"

#include <string.h>

// Upstream's file, with the port's jobs behind it (shim/bundle/feed.h)
#define CORE_POLY 1
#include "../../upstream/core/ui/page_project.cpp"
#include "lib/pools.h"
#include "sidecar_project.h"
#include "status_page.h"

namespace {
using core::bundle::feed::Feed;
constexpr char kFolder[] = "/shared/Bundles", kEnding[] = ".sidecar.zip";
constexpr int kPiece = 16;
constexpr uint32_t kEvery = 100000;          // us between two looks at the job

::bundle::Bundles* job;
recorder::Recorder* named;                   // it has the time, for a bundle's name
bool playing_;
Feed now_, next_;                            // what the page may have; made anew beside it
uint32_t published_;
bool put_away;                               // the end of a job was seen: not shown again
char refused[40];                            // why the last thing asked for was not done, for the footer
bool touched;                                // the touchscreen shows it
char no_[64];                                // the same for the touchscreen, all of it
uint32_t refusals;
bool showing();

// ---- the bundles on the card
struct exb_file piece[kPiece];
uint32_t times[core::bundle::feed::kBundles];
int listing;                                 // the job, 0 none
bool wanted, more;                           // to be read from the start; from piece[]'s end on
uint32_t from_;

void add(const struct exb_file& f) {         // the newest first, as upstream
  using core::bundle::BundleRow;
  Feed& x = now_;
  char part[sizeof kEnding + 5];
  sniprintf(part, sizeof part, "%s.part", kEnding);
  const bool cut = txt::ends_nocase(f.name, part);
  if (f.dir || f.name[0] == '.' || (!cut && !txt::ends_nocase(f.name, kEnding)) || sizeof kFolder + strlen(f.name) >= card::kPath) return;
  int at = x.nbund;
  while (at && (f.time > times[at - 1] || (f.time == times[at - 1] && strcmp(f.name, x.bund[at - 1].name) > 0))) --at;
  if (at == core::bundle::feed::kBundles) return;
  if (x.nbund < core::bundle::feed::kBundles) ++x.nbund;
  for (int i = x.nbund - 1; i > at; --i) x.bund[i] = x.bund[i - 1], times[i] = times[i - 1];
  BundleRow& r = x.bund[at];
  sniprintf(r.name, sizeof r.name, "%s", f.name), sniprintf(r.path, sizeof r.path, "%s/%s", kFolder + 7, f.name);
  r.size = f.size, r.incomplete = cut, times[at] = f.time;
}
void read_on() {
  if (listing > 0 || (!wanted && !more)) return;
  if (wanted) from_ = 0, now_.nbund = 0;
  const int h = exb_file_list(kFolder, from_, piece, kPiece);
  if (h > 0) listing = h, wanted = more = false;     // (else: too many jobs, asked for again)
}

// ---- the job, and the loaded project: the files its lists name are counted a bite a step
uint64_t looked;                             // when the job last was, 0: look now
uint32_t files, files_at;
uint64_t bytes, bytes_at;
int row;
bool counting;                               // from the page's opening and each job's end on, till all rows are seen
void count() {
  constexpr int kAll = ::pools::kLists * ::pools::kCodes, kBite = 128;
  if (!row) files_at = 0, bytes_at = 0;
  for (int k = 0; k < kBite && row < kAll; ++k, ++row) {
    const core::pools::Entry& e = core::pools::at(row / ::pools::kCodes, row % ::pools::kCodes);   // (lists_page.cpp's: with its size)
    if (core::pools::has_file(e)) ++files_at, bytes_at += e.ref.size;
  }
  if (row == kAll) files = files_at, bytes = bytes_at, row = 0, counting = false, looked = 0;
}
uint8_t phase_of(int p) {
  using namespace core::bundle;
  static const uint8_t k[] = {kIdle, kCollect, kHash, kWriting, kVerify, kPlan, kReady, kStage, kCommit, kLink, kDone, kFailed, kCancelled};
  return k[p];
}
void look() {
  Feed& x = next_;
  const ::bundle::Bundles::Shown s = job->shown();
  x.st.phase = phase_of(s.phase), x.st.job = s.import ? core::bundle::kImport : core::bundle::kExport;
  if (x.st.phase < core::bundle::kDone) put_away = false;
  if (put_away) x.st.phase = core::bundle::kIdle;
  x.st.done = s.done, x.st.total = s.total;
  sniprintf(x.st.key, sizeof x.st.key, "%s", s.name), sniprintf(x.st.msg, sizeof x.st.msg, "%s", s.msg);
  sniprintf(x.st.waiting, sizeof x.st.waiting, "%s", s.waits[0] ? "READING" : "");
  x.have_plan = s.import && s.phase >= ::bundle::Bundles::pReady;
  if (x.st.phase == core::bundle::kReady) {
    core::bundle::PlanInfo& p = x.plan;
    p = {};
    sniprintf(p.name, sizeof p.name, "%s", s.name), sniprintf(p.from, sizeof p.from, "%s", s.from);
    p.new_bytes = s.new_bytes, p.reused_bytes = s.old_bytes;
    for (int i = 0; i < user::kAll; ++i)
      if (s.slots >> i & 1) p.mach[p.nmach++] = {(uint8_t)(i + 1), s.absent >> i & 1 ? core::bundle::kPkgInstall : core::bundle::kPkgReuse};
  }
  struct exb_project p;
  x.nproj = exb_project(&p) == 0 && p.name[0];
  if (x.nproj) {
    core::bundle::ProjectRow& r = x.proj[0];
    r = {};
    sniprintf(r.rytm, sizeof r.rytm, "%s", p.name);
    for (size_t n = strlen(r.rytm); n && r.rytm[n - 1] == ' ';) r.rytm[--n] = 0;
    sniprintf(r.key, sizeof r.key, "%s", r.rytm);
    r.current = true, r.used = 1, r.files = files, r.bytes = bytes;
  }
  x.card_free = (uint64_t)status_page::board().card_free_mb << 20;
  x.reading = wanted || more || listing > 0;
  // (the rows of bundles are now_'s own)
  const bool same = !memcmp(&x.st, &now_.st, sizeof x.st) && !memcmp(&x.plan, &now_.plan, sizeof x.plan) && !memcmp(x.proj, now_.proj, sizeof x.proj) &&
                    x.nproj == now_.nproj && x.reading == now_.reading && x.have_plan == now_.have_plan && x.card_free == now_.card_free;
  if (same) return;
  if (x.st.phase != now_.st.phase) counting = true;
  now_.st = x.st, now_.plan = x.plan, now_.proj[0] = x.proj[0], now_.nproj = x.nproj, now_.reading = x.reading, now_.have_plan = x.have_plan, now_.card_free = x.card_free;
  ++published_, pages::changed();
}
void ask(::bundle::Bundles::What w, const char* path = "") {
  const char* no = job->ask_now(w, path, named->local(), playing_);
  refused[0] = 0;
  if (no) sniprintf(no_, sizeof no_, "%s", no), ++refusals, ++published_;
  if (no) {
    const char* end = txt::find(no, ':');            // (what comes after it is longer than the screen)
    txt::copy(refused, sizeof refused, no, end ? (size_t)(end - no) : strlen(no));
    core::ui::upper(refused);
    sniprintf(core::ui::P.note, sizeof core::ui::P.note, "%.25s", refused);
  }
  look();
}
}  // namespace

namespace core {
namespace bundle {
const char* phase_name(int p) {
  static const char* const n[] = {"IDLE", "FLUSH", "COLLECT", "HASH", "WRITE", "SERVE", "VERIFY", "PLAN", "READY",
                                  "BACKUP", "STAGE", "COMMIT", "LINK", "DELETE", "DONE", "FAILED", "CANCELLED"};
  return p >= 0 && p <= kCancelled ? n[p] : "?";
}
namespace feed {
bool copy(Feed* out) { return *out = now_, true; }
uint32_t published() { return published_; }
bool available() { return job != nullptr; }
bool post(const char* line) {
  using ::bundle::Bundles;
  if (txt::starts(line, "bundle=list")) wanted = true, more = false, now_.reading = true, ++published_;
  else if (txt::starts(line, "bundle=export:")) ask(Bundles::kExport);
  else if (txt::starts(line, "bundle=verify:")) {
    char path[card::kPath];
    sniprintf(path, sizeof path, "/shared%s", line + 14);
    ask(Bundles::kVerify, path);
  } else if (txt::starts(line, "bundle=import")) ask(Bundles::kImport);
  else if (txt::starts(line, "bundle=cancel")) ask(Bundles::kCancel);
  else if (txt::starts(line, "bundle=finish")) put_away = true, look();
  return true;
}
}  // namespace feed
}  // namespace bundle

namespace ui {
namespace {
// READY: upstream's says a new project's name, and which plugins come with the bundle. Here it fills the loaded project in
void ready_draw(Canvas& c) {
  const bundle::PlanInfo& p = F.plan;
  char b[48], n[16], r[16];
  sniprintf(b, sizeof b, "IMPORT INTO %s?", p.name), upper(b), line(c, 0, b);
  sniprintf(b, sizeof b, "FROM %s", p.from), upper(b), line(c, 1, b);
  size_text(p.new_bytes, n, sizeof n), size_text(p.reused_bytes, r, sizeof r);
  sniprintf(b, sizeof b, "NEW %s  ON CARD %s", n, r), line(c, 2, b);
  int absent = 0;
  for (int i = 0; i < p.nmach; ++i) absent += p.mach[i].action == bundle::kPkgInstall;
  if (absent) sniprintf(b, sizeof b, "PLUGINS TO INSTALL: %d", absent), line(c, 3, b);
  line(c, 4, refused[0] ? refused : "ITS LISTS ARE REPLACED", refused[0] != 0);
  footer(c, "YES: IMPORT   NO: BACK");
}
// DONE: loading the project again now would take the import back
void imported_draw(Canvas& c) {
  char b[48];
  sniprintf(b, sizeof b, "IMPORTED INTO %s", F.st.key), upper(b), line(c, 0, b);
  line(c, 2, "SAVE THE PROJECT ON THE");
  line(c, 3, "RYTM TO KEEP IT");
  footer(c, "YES / NO: BACK");
}
void port_draw(Canvas& c, int page, int npages, uint32_t ms) {
  refresh();
  const bool ready = F.st.phase == bundle::kReady && F.have_plan, in = F.st.phase == bundle::kDone && F.st.job == bundle::kImport;
  if (!ready && !in) return project_draw(c, page, npages, ms);
  c.clear();
  header(c, "PROJECT", page, npages, "CARD");
  if (ready) ready_draw(c);
  else imported_draw(c);
}
bool port_key(int code) {
  refused[0] = 0;
  return code == 2 && F.st.phase == bundle::kReady ? true : project_key(code);   // (T3 leaves the bundle's plugins out: there are none)
}
const ExtraPage kPort = {"PROJECT", project_shown, port_draw, project_enc, port_key, 0x81, false, project_encs, project_trigs, project_leds,
                         false, nullptr, nullptr, true};
}  // namespace
}  // namespace ui
}  // namespace core

namespace project_page {
void begin(::bundle::Bundles* b, recorder::Recorder* r) {
  job = b, named = r;
  memset(&now_, 0, sizeof now_), memset(&next_, 0, sizeof next_);
  published_ = 0, looked = 0, put_away = counting = wanted = more = playing_ = false, listing = row = 0, files = 0, bytes = 0, refused[0] = no_[0] = 0, touched = false;
  core::ui::project_page_reset();
}
bool done(const struct exb_event& e) {
  if (listing <= 0 || e.a != (uint32_t)listing) return false;
  listing = 0;
  if (wanted) return true;                           // (asked for again meanwhile)
  const int n = e.b ? 0 : (int)e.n;                  // (no such folder: no bundles)
  for (int i = 0; i < n; ++i) add(piece[i]);
  more = n == kPiece;
  if (more) from_ = piece[n - 1].at + 1;
  return look(), true;
}
void step(uint64_t now, bool playing) {
  if (!job) return;
  playing_ = playing;
  read_on();
  if (!showing()) return;
  if (counting) count();
  if (!looked || now - looked >= kEvery) looked = now, look();
}
bool busy() { return counting && showing(); }
const pages::Page kPage = {&core::ui::kPort, 12, 200000, [] { counting = true, row = 0; }, nullptr, nullptr};

// ---- the touchscreen's page (touch.h): upstream's pi/engine/bundle_pi.cpp ui_fill
void touch_shows(bool on) {
  if (on && !touched) counting = true, row = 0;
  touched = on;
}
uint32_t gen() { return published_; }
void view(sidecar_project_view_t* v) {
  const Feed& f = now_;
  memset(v, 0, sizeof *v);
  if (!job) return;
  v->valid = 1, v->gen = published_, v->reading = f.reading, v->card_free = f.card_free;
  v->nproj = f.nproj;
  for (int i = 0; i < v->nproj; ++i) {
    const core::bundle::ProjectRow& r = f.proj[i];
    spj_project_t& p = v->proj[i];
    sniprintf(p.key, sizeof p.key, "%s", r.key), sniprintf(p.rytm, sizeof p.rytm, "%s", r.rytm);
    p.files = r.files, p.used = r.used, p.bytes = r.bytes, p.current = r.current;
  }
  static_assert(core::bundle::feed::kBundles <= SPJ_BUNDLES && core::bundle::feed::kProjects <= SPJ_PROJECTS, "it has room");
  v->nbund = f.nbund;
  for (int i = 0; i < v->nbund; ++i) {
    const core::bundle::BundleRow& r = f.bund[i];
    spj_bundle_t& b = v->bund[i];
    sniprintf(b.name, sizeof b.name, "%s", r.name), sniprintf(b.path, sizeof b.path, "%s", r.path);
    b.size = r.size, b.incomplete = r.incomplete;
  }
  v->eject_n = refusals;                     // (the line it has for an answer: there is no drive to eject here)
  sniprintf(v->eject_msg, sizeof v->eject_msg, "%s", no_);
  const core::bundle::Status& s = f.st;
  static_assert((int)core::bundle::kCancelled == SPJ_CANCELLED && (int)core::bundle::kImport == SPJ_JOB_IMPORT, "upstream's numbers");
  v->job = s.job, v->phase = s.phase, v->done = s.done, v->total = s.total, v->seq = published_;
  sniprintf(v->key, sizeof v->key, "%s", s.key), sniprintf(v->msg, sizeof v->msg, "%s", s.msg), sniprintf(v->waiting, sizeof v->waiting, "%s", s.waiting);
  v->have_plan = f.have_plan;
  const core::bundle::PlanInfo& p = f.plan;
  sniprintf(v->plan_name, sizeof v->plan_name, "%s", p.name), sniprintf(v->plan_from, sizeof v->plan_from, "%s", p.from);
  sniprintf(v->plan_step, sizeof v->plan_step, "save this project to keep what the bundle filled in");
  v->plan_new = p.new_bytes, v->plan_reused = p.reused_bytes;
  v->nmach = p.nmach < SPJ_MACH ? p.nmach : SPJ_MACH;
  for (int i = 0; i < v->nmach; ++i) {
    v->mach[i].slot = p.mach[i].slot, v->mach[i].action = p.mach[i].action == core::bundle::kPkgReuse ? SPJ_PKG_REUSE : SPJ_PKG_LEFTOUT;
    sniprintf(v->mach[i].name, sizeof v->mach[i].name, p.mach[i].slot <= 5 ? "U%d" : "UFX%d", p.mach[i].slot <= 5 ? p.mach[i].slot : p.mach[i].slot - 5);
  }
}
}  // namespace project_page
namespace {
bool showing() { return touched || pages::shown() == &project_page::kPage; }
}  // namespace
