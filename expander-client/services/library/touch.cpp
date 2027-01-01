// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/touch.cpp - see touch.h.
#include "touch.h"

#include <string.h>

#include "../../upstream/core/rec/rec_wav.h"
#include "../common/display_feed.h"
#include "bundle/feed.h"
#include "chop_page.h"
#include "lists_page.h"
#include "project_page.h"
#include "rec_page.h"
#include "sedit_live.h"
#include "status_page.h"
#include "touch_look.h"

extern "C" int sniprintf(char* out, size_t cap, const char* f, ...);   // ../play/libc.cpp

namespace {
constexpr int kFromMod = 0x3FFF;
constexpr int kBytes = 1000;                 // to Display a step at most
constexpr uint32_t kErrorShows = 3000000;

touch::Parts x;
dpy::Wants wants;                            // serial 0: Display has not said yet
int display;                                 // its instance, -1 not known
int selected;                                // the Rytm's track, -1 not known

template <class T>
struct View {
  T v;
  dpy::Sender<T> feed;
  bool out, filling, shown;                  // out: on its way
  uint32_t gen;
  uint64_t at;                               // the last one was begun
  void begin() { memset(&v, 0, sizeof v), feed.reset(), feed.only(0, sizeof v), out = filling = shown = false, gen = 0, at = 0; }
  // `fill` makes it, in as many calls as it takes (true: whole); then what is another than Display's goes out
  template <class F>
  void step(uint64_t now, uint32_t every, int& budget, F fill) {
    const bool on = wants.wants(dpy::FeedOf<T>::value);
    if (on != shown) shown = on, at = 0;
    if (!on) return;
    if (!out && (filling || !at || now - at >= every)) {
      if (!filling) at = now;
      filling = !fill(&v);
      if (filling) return;
      v.gen = gen;
      if (feed.differs(v)) v.gen = ++gen, out = true;
    }
    if (out && feed.send(display, v, budget)) out = false;
  }
  uint32_t due(uint64_t now, uint32_t every) const {
    if (!shown) return ~0u;
    return out || filling || !at || now - at >= every ? 0 : (uint32_t)(every - (now - at));
  }
};
constexpr uint32_t kLists = 100000, kPresets = 100000, kChop = 50000, kRec = 66000, kLoop = 500000, kProject = 100000,
                   kVoice = 66000, kScope = 66000, kHealth = 1000000, kHome = 500000, kSedit = 50000;

View<sidecar_wg_view_t> machine;
View<sidecar_preset_view_t> preset;
View<sidecar_chop_view_t> chop;
View<sidecar_loop_view_t> loop;
View<sidecar_voice_view_t> voice;
View<sidecar_scope_view_t> scope;
View<sidecar_status_view_t> health;
View<sidecar_sedit_view_t> sedit;            // (always wanted: the page opens as there is an edit)
bool listens;                                 // SCOPE or VOICE shows

// ---- HOME and the settings pages' status: what Display does not know itself
dpy::Status home;
dpy::Sender<dpy::Status> home_feed;
bool home_out;
uint64_t home_at;
void home_step(uint64_t now, int& budget) {
  if (!home_out && (!home_at || now - home_at >= kHome)) {
    home_at = now, dpy::defaults(&home), status_page::home(&home);
    home_out = home_feed.differs(home);
  }
  if (home_out && home_feed.send(display, home, budget)) home_out = false;
}

// ---- PROJECT
sidecar_project_view_t project;
dpy::Sender<sidecar_project_view_t> project_feed;
bool project_out;
uint32_t project_gen;
bool project_shows;
void project_step(int& budget) {
  const bool on = wants.wants(dpy::kProject);
  if (on != project_shows) project_page::touch_shows(on), project_shows = on, project_gen = project_page::gen() - 1;
  if (!on) return;
  if (!project_out && project_gen != project_page::gen()) project_gen = project_page::gen(), project_page::view(&project), project_out = true;
  if (project_out && project_feed.send(display, project, budget)) project_out = false;
}

// ---- REC
sidecar_rec_view_t took;
dpy::Sender<sidecar_rec_view_t> rec_feed;
bool rec_out, rec_shows;
uint64_t rec_at, rec_error_at;               // rec_error_at: 0 none
char rec_error[64];

// The takes' lengths and sizes: the files are the index's, the length is in the header of a take's smallest one
struct Sizes {
  enum : uint8_t { kIdle, kFiles, kHeads };
  uint8_t st;
  int at, job;
  uint32_t list, index;                      // the list and the index they are of
  bool any;                                  // ... there are some
  struct { uint32_t kb, files, secs; uint64_t least; int file; } take[SRV_TAKES];
  uint8_t head[recwav::kHeader];
} sizes;
int take_of(const char* path) {              // whose file it is, among those the page lists; -1
  constexpr int kFolder = sizeof TAKES_FOLDER;   // (with the slash)
  if (!txt::starts(path, TAKES_FOLDER "/")) return -1;
  const char *t = path + kFolder, *end = txt::find(t, '/');
  if (!end || txt::find(end + 1, '/')) return -1;
  for (int k = 0; k < x.rec->list.n && k < SRV_TAKES; ++k) {
    const char* name = x.rec->list.at_place(k);
    if (!strncmp(name, t, (size_t)(end - t)) && !name[end - t]) return k;
  }
  return -1;
}
void sizes_step() {
  Sizes& s = sizes;
  if (s.job > 0 || !x.rec->list.ready || x.rec->list.busy()) return;
  if (s.st != Sizes::kFiles && (!s.any || s.list != x.rec->list.gen || s.index != x.idx->gen)) {
    s.list = x.rec->list.gen, s.index = x.idx->gen, s.any = true, s.st = Sizes::kFiles, s.at = 0;
    for (auto& t : s.take) t = {0, 0, 0, ~0ull, -1};
  }
  if (s.st == Sizes::kFiles) {
    constexpr int kBite = 256;
    for (const int to = s.at + kBite; s.at < to; ++s.at) {
      if (s.at >= x.idx->files) return s.st = Sizes::kHeads, void(s.at = 0);
      const card::File& f = x.idx->f[s.at];
      if (!(f.flags & card::kLive) || f.size == ~0ull) continue;
      const int k = take_of(f.path);
      if (k < 0) continue;
      auto& t = s.take[k];
      ++t.files, t.kb += (uint32_t)(f.size >> 10);
      if (f.size < t.least && f.size > recwav::kHeader) t.least = f.size, t.file = s.at;
    }
  } else if (s.st == Sizes::kHeads) {
    while (s.at < SRV_TAKES && s.take[s.at].file < 0) ++s.at;
    if (s.at == SRV_TAKES) return void(s.st = Sizes::kIdle);
    const int h = exb_file_read(x.idx->f[s.take[s.at].file].path, 0, s.head, sizeof s.head);
    if (h > 0) s.job = h;                    // (else: too many jobs, asked for again)
  }
}
void rec_name(char* to, const char* s) { sniprintf(to, sizeof took.name[0], "%s", s); }
void rec_fill(uint64_t now) {                // upstream's rec_pi.cpp UiFill
  static const char* const kIn[12] = {"MAIN L", "MAIN R", "BD", "SD", "RS/CP", "BT", "LT", "MT/HT", "CH/OH", "CY/CB", "IN L", "IN R"};
  static const char* const kVoice[8] = {"BD", "BT", "SD", "LT", "CH/OH", "MT/HT", "CY/CB", "RS/CP"};
  const recorder::Recorder& r = *x.rec;
  const recorder::Shown s = r.shown();
  sidecar_rec_view_t& v = took;
  memset(&v, 0, offsetof(sidecar_rec_view_t, takes));
  static_assert((int)recorder::kFinishing == SRV_SAVING && (int)recorder::kArmed == SRV_ARMED, "upstream's numbers");
  v.valid = s.ready, v.state = s.state, v.arm_mode = s.arm, v.bits = s.bits, v.rate = recwav::kRate, v.secs = s.frames / recwav::kRate;
  sniprintf(v.take, sizeof v.take, "%s", s.take);
  if (rec_error_at && now - rec_error_at > kErrorShows) rec_error_at = 0;
  sniprintf(v.error, sizeof v.error, "%s", s.error[0] ? s.error : rec_error_at ? rec_error : s.play_error);
  sniprintf(v.vol, sizeof v.vol, "SD");
  const struct exb_board b = status_page::board();
  v.free_mb = b.card_free_mb, v.total_mb = b.card_mb, v.free_unknown = !b.card_mb, v.need_kbps = s.need, v.speed_kbps = recorder::kSpeed, v.drops = s.drops;
  const uint32_t load = (s.need * 100 + recorder::kSpeed / 2) / recorder::kSpeed;
  v.warn_pct = s.need * 100 > (uint32_t)(recorder::kSpeed * recorder::kWarn) ? load : 0;
  v.mask = r.sources();
  rec_name(v.name[rec::kMaster], "MASTER");
  for (int i = 0; i < rec::kInChannels; ++i) rec_name(v.name[rec::kIn + i], i >= 10 && s.fx ? (i == 10 ? "FX L" : "FX R") : kIn[i]);
  for (int i = 0; i < rec::kVoices; ++i) rec_name(v.name[rec::kVoice + i], kVoice[i]);
  rec_name(v.name[rec::kFx], "FX 1"), rec_name(v.name[rec::kFx + 1], "FX 2");
  static_assert(SRV_CH == rec::kFx + 2, "the page has all but the pairs");
  uint16_t in[12];
  rec_page::touch_peaks(in);
  const auto full = [](uint32_t p, uint32_t of) { return (unsigned)((uint64_t)p * SRV_FS / of); };
  for (int i = 0; i < 12; ++i) v.peak[rec::kIn + i][0] = full(in[i], 32767);
  v.peak[rec::kMaster][0] = v.peak[rec::kIn][0], v.peak[rec::kMaster][1] = v.peak[rec::kIn + 1][0];
  uint16_t of_take[recmsg::kSources];
  x.rec->touch_peaks(of_take);
  for (int i = rec::kVoice; i < SRV_CH; ++i) v.peak[i][0] = v.peak[i][1] = full(of_take[i], 1000);
  v.pl_state = SRV_PL_NONE, v.pl_pos_ms = v.pl_len_ms = 0, memset(v.pl_take, 0, sizeof v.pl_take);
  if (s.paused || s.play >= recorder::kPlaying) {
    v.pl_state = s.paused ? SRV_PL_PAUSED : SRV_PL_PLAYING;
    sniprintf(v.pl_take, sizeof v.pl_take, "%s", s.sel);
    v.pl_pos_ms = s.pos / 48, v.pl_len_ms = s.len / 48;
  }
  const takes::Takes& l = r.list;
  const int had = v.ntakes = l.ready ? l.n < SRV_TAKES ? l.n : SRV_TAKES : -1;
  static uint32_t had_gen, had_sizes;        // the names are written only as they change
  static bool written;
  const uint32_t sized = sizes.any && sizes.st == Sizes::kIdle && sizes.list == l.gen ? sizes.index * 2 + 1 : 0;
  if (!written || had_gen != l.gen || had_sizes != sized) {
    written = true, had_gen = l.gen, had_sizes = sized, ++v.takes_gen;
    memset(v.takes, 0, sizeof v.takes);
    for (int k = 0; k < had; ++k) {
      sniprintf(v.takes[k].name, SRV_NAME, "%s", l.at_place(k));
      if (sized) v.takes[k].kb = sizes.take[k].kb, v.takes[k].files = (int)sizes.take[k].files, v.takes[k].secs = sizes.take[k].secs;
    }
  }
}
void rec_step(uint64_t now, int& budget) {
  const bool on = wants.wants(dpy::kRec);
  if (on != rec_shows) rec_shows = on, rec_at = 0;
  if (!on) return;
  rec_page::meters(now);
  sizes_step();
  if (!rec_out && (!rec_at || now - rec_at >= kRec)) rec_at = now, rec_fill(now), rec_out = true;
  if (rec_out && rec_feed.send(display, took, budget, true)) rec_out = false;
}
}  // namespace

namespace touch {
void begin(const Parts& p) {
  x = p, wants = dpy::Wants{}, display = selected = -1;
  machine.begin(), preset.begin(), chop.begin(), loop.begin(), voice.begin(), scope.begin(), health.begin(), sedit.begin(), listens = false;
  home_feed.reset(), home_feed.only(0, sizeof home), home_out = false, home_at = 0;
  project_feed.reset(), project_feed.only(0, sizeof project), project_out = project_shows = false;
  memset(&took, 0, sizeof took), rec_feed.reset(), rec_feed.only(0, sizeof took), rec_out = rec_shows = false, rec_at = rec_error_at = 0;
  sizes.st = Sizes::kIdle, sizes.job = 0, sizes.any = false;
  touch_lists::begin(p), touch_look::begin(), touch_voice::begin(p), touch_scope::begin(p);
}
bool msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (who == kFromMod && n >= 3 && d[0] == 'L' && d[1] == 'K') return selected = d[2] < req::kTracks ? d[2] : -1, touch_voice::select(selected), voice.at = 0, true;
  if (who == kFromMod && n >= 3 && d[0] == 'P' && d[1] == 'K') return touch_voice::word(d + 2, n - 2), voice.at = 0, true;
  if (touch_scope::msg(who, d, n)) return true;
  if (who != kFromMod) touch_look::hear(who, d, n);   // (and the Rytm's page too)
  if (n < 3 || d[0] != dpy::kWants || d[1] != 1) return false;
  dpy::Wants w;
  if (n != 2 + sizeof w) return true;
  memcpy(&w, d + 2, sizeof w);
  if (who != display || w.serial != wants.serial) {
    machine.feed.reset(), preset.feed.reset(), chop.feed.reset(), loop.feed.reset(), voice.feed.reset(), scope.feed.reset(), health.feed.reset(), sedit.feed.reset(), home_feed.reset(), project_feed.reset(), rec_feed.reset();
    machine.out = preset.out = chop.out = loop.out = voice.out = scope.out = health.out = sedit.out = home_out = rec_out = false, project_shows = project_out = false;
    machine.at = preset.at = chop.at = loop.at = voice.at = scope.at = health.at = sedit.at = home_at = rec_at = 0;
  }
  if (w.preset_kind != wants.preset_kind || w.preset_folder != wants.preset_folder || w.preset_first != wants.preset_first) preset.at = 0;
  if (w.chop_a != wants.chop_a || w.chop_b != wants.chop_b || w.chop_voice != wants.chop_voice) chop.at = 0;
  if (w.machine_voice != wants.machine_voice || w.machine_bank != wants.machine_bank || w.machine_list != wants.machine_list || w.machine_flags != wants.machine_flags)
    machine.at = 0;
  if (w.scope_source != wants.scope_source || w.scope_timebase != wants.scope_timebase) scope.at = 0;
  display = who, wants = w;
  return true;
}
bool line(char* l, uint32_t cap) {
  if (touch_lists::pick(l)) return false;
  if (touch_voice::line(l)) return voice.at = 0, false;
  if (txt::starts(l, "bundle=")) return core::bundle::feed::post(l), false;
  if (!txt::starts(l, "chop=")) return true;
  char* v = const_cast<char*>(txt::find(l, ':'));
  if (!v || txt::starts(l, "chop=replace:") || txt::starts(l, "chop=lat:") || v[1] < '0' || v[1] > '7' || (v[2] && v[2] != ':')) return true;
  const int voice = v[1] - '0', shown = chop.v.valid ? chop.v.track : -1;
  const int t = shown >= 0 && recmsg::kVoiceOfTrack[shown] == voice ? shown : chop_page::track_of(voice, -1);
  char rest[200];
  txt::copy(rest, sizeof rest, v + 2);
  txt::Out o(v + 1, (int)(cap - (uint32_t)(v + 1 - l)));
  o.num((uint32_t)(t < 0 ? voice : t)).raw(rest);
  return true;
}
int selected_track() { return selected; }
const sidecar_voice_view_t* web_voice() {    // (while the touchscreen shows it, the one it has)
  if (voice.shown && display >= 0) return voice.filling ? nullptr : &voice.v;
  return touch_voice::fill(&voice.v) ? &voice.v : nullptr;
}
void refused(const char* l, const char* why) {
  if (!txt::starts(l, "rec") && !txt::starts(l, "play")) return;
  const char* w = txt::find(why, ' ');       // ("rec: why")
  txt::copy(rec_error, sizeof rec_error, w ? w + 1 : why), rec_error_at = exb_now(), rec_at = 0;
}
bool done(const struct exb_event& e) {
  Sizes& s = sizes;
  if (s.job <= 0 || e.a != (uint32_t)s.job) return false;
  s.job = 0;
  if (s.st != Sizes::kHeads || s.at >= SRV_TAKES) return true;
  auto& t = s.take[s.at++];
  const uint32_t align = !e.b && e.n == sizeof s.head ? recwav::ours(s.head) : 0;
  if (align) t.secs = (uint32_t)((t.least - recwav::kHeader) / align / recwav::kRate);
  return true;
}
void step(uint64_t now, bool playing) {
  if (display < 0) return;
  int budget = kBytes;
  const bool lists = wants.wants(dpy::kMachine), pool = wants.machine_flags & 8;
  touch_lists::step(now, lists);
  machine.step(now, kLists, budget, [&](sidecar_wg_view_t* v) {
    return touch_lists::fill(v, {wants.machine_voice, selected, wants.machine_bank, wants.machine_list, (wants.machine_flags & 2) != 0,
                                 (wants.machine_flags & 4) != 0, pool}, playing);
  });
  preset.step(now, kPresets, budget, [](sidecar_preset_view_t* v) {
    return x.pre->view(v, wants.preset_kind, wants.preset_folder, wants.preset_first), true;
  });
  const bool cut = wants.wants(dpy::kChop);
  chop_page::show(cut ? chop_page::track_of(wants.chop_voice, selected) : -1);
  if (cut && chop_page::follow(now)) chop.at = 0;
  chop.step(now, kChop, budget, [](sidecar_chop_view_t* v) { return chop_page::view(v, wants.chop_a, wants.chop_b); });
  loop.step(now, kLoop, budget, [](sidecar_loop_view_t* v) { return v->valid = 1, v->playing = -1, true; });
  const bool heard = wants.wants(dpy::kVoice) || wants.wants(dpy::kScope);
  if (heard != listens) listens = heard, heard ? rec_page::opened() : touch_scope::leave();
  if (heard) rec_page::meters(now);
  voice.step(now, kVoice, budget, [&](sidecar_voice_view_t* v) {
    if (!touch_voice::fill(v)) return false;
    return touch_scope::voice(v, now), true;
  });
  scope.step(now, kScope, budget, [&](sidecar_scope_view_t* v) {
    return touch_scope::fill(v, (int8_t)wants.scope_source, wants.scope_timebase, selected, now), true;
  });
  sedit.step(now, kSedit, budget, [](sidecar_sedit_view_t* v) { return sedit_live::view(v), true; });
  rec_step(now, budget);
  project_step(budget);
  home_step(now, budget);
  health.step(now, kHealth, budget, [&](sidecar_status_view_t* v) { return status_page::health(v, home, *x.idx, playing), true; });
}
uint32_t due(uint64_t now) {
  if (display < 0) return ~0u;
  uint32_t at = ~0u;
  const auto by = [&](uint32_t t) { at = t < at ? t : at; };
  by(machine.due(now, kLists)), by(preset.due(now, kPresets)), by(chop.due(now, kChop)), by(loop.due(now, kLoop)), by(voice.due(now, kVoice)), by(scope.due(now, kScope)), by(health.due(now, kHealth)), by(sedit.due(now, kSedit));
  by(home_out || now - home_at >= kHome ? 0 : (uint32_t)(kHome - (now - home_at)));
  if (wants.wants(dpy::kRec)) by(rec_out || sizes.st != Sizes::kIdle ? 0 : now - rec_at >= kRec ? 0 : (uint32_t)(kRec - (now - rec_at)));
  if (wants.wants(dpy::kProject)) by(project_out ? 0 : kProject);
  return at;
}
}  // namespace touch
