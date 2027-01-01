// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/recorder.cpp - see recorder.h.
#include "recorder.h"

#include "../../upstream/core/rec/rec_wav.h"
#include "../common/requests.h"
#include "status_page.h"

extern "C" int sniprintf(char* out, size_t cap, const char* f, ...);

namespace recorder {
namespace {
using namespace recmsg;
constexpr int kFromMod = 0x3FFF;
constexpr uint64_t kPush = 500000;        // between two parts of the page's status
constexpr uint64_t kAgain = 500000;       // armed and no word from RECORDER: told again
constexpr uint64_t kGone = 2000000;       // a take or a playback and no word: it is not there any more
constexpr uint32_t kSoon = 10000, kLook = 250000;
constexpr uint32_t kFadeFrames = 480;

int number(const char* s) {               // upstream's: digits as far as they go
  int v = 0;
  for (; *s >= '0' && *s <= '9' && v < 100000000; ++s) v = v * 10 + (*s - '0');
  return v;
}
const char* after(const char* s, const char* with) { return txt::starts(s, with) ? s + strlen(with) : nullptr; }
void put32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24); }
}  // namespace

const char* card_words(int code) {
  switch (code) {
    case EXB_DONE_NO_ROOM: return "the card is full";
    case EXB_DONE_LONG: return "4 GB file limit";
    case EXB_DONE_ENDED: return "ended by the Expander";
    case EXB_DONE_DENIED: case EXB_DONE_BUSY: case EXB_DONE_BAD: return "cannot create a file";
    default: return "write failed (card full?)";
  }
}

void Recorder::init() {
  void (*const c)(void*, const char*, bool) = came;
  void (*const m)(void*, txt::Out*) = more;
  void* const x = ctx;
  memset(static_cast<void*>(this), 0, sizeof *this);
  came = c, more = m, ctx = x;
  list.init();
  mask = 1u << rec::kMaster, bits = 24, level = 100, want_nn = -1;   // upstream's
}
int Recorder::recorder() const {
  int first, count;
  return exb_part(req::kRecorder, 0, &first, &count) == 0 && count > 0 ? first : -1;
}
uint32_t Recorder::local() const { return clock_at ? (uint32_t)(clock + (int64_t)((exb_now() - clock_at) / 1000000)) : 0; }
bool Recorder::stereo_file(int id) const {
  return rec::source(id).width == 2 || (id >= rec::kVoice && id < rec::kVoice + rec::kVoices && stereo >> (id - rec::kVoice) & 1);
}
void Recorder::file_of(char* out, unsigned cap, int id) const {
  memcpy(out, "/shared", 7);
  rec::file_path(out + 7, cap - 7, take, id, fxin);
}
void Recorder::files(const char* path) {
  if (!txt::starts_nocase(path, TAKES_FOLDER) || removing[0]) return;
  const char *rest = path + sizeof TAKES_FOLDER - 1, *slash = *rest == '/' ? txt::find(rest + 1, '/') : nullptr;
  char t[takes::kName];
  if (slash) txt::copy(t, sizeof t, rest + 1, (size_t)(slash - rest - 1));
  if (!slash || list.find(t) < 0) return list.scan();   // a take, or a file of one that is new
  if (txt::same(t, sel) && !pstream && !go) select(sel, chs ? ch[ch_i].nn : -1);   // its files changed: read again
}

// ---- the take

bool Recorder::begin(bool arm_it, bool again, const char** why) {
  if (recorder() < 0) return *why = "off: the Rytm's Sidecar has not started the recorder", false;
  if (!mask) return *why = "no channel selected", false;
  if (busy()) return *why = "a take is running", false;
  if (list.failed) return list.scan(), *why = "cannot read /Recordings (no take: a name could repeat)", false;
  if (list.full) return *why = "more than 1024 takes in /Recordings: delete some", false;
  arm = arm_it, want = !arm_it ? kNow : again ? kArmAgain : kArm;
  changed = true;
  if (state == kArmed) return send = !wait_list, true;   // armed already: now, or it stays armed
  state = kArmed, ++seq, take_mask = mask, stereo = voices, fxin = fx_now;
  error[0] = 0;
  if (!again) frames = drops = silence = 0;   // (take: the last one, until this has its name)
  wait_list = !list.ready, send = !wait_list;
  return true;
}
void Recorder::send_take(uint64_t now) {
  uint8_t m[10] = {'R', 'C', seq, want, stereo, 0};
  put32(m + 6, take_mask);
  if (recorder() < 0) return (void)(send = false);      // (nobody to tell; step() sees to the rest)
  if (tell(m, sizeof m)) send = false, heard_at = now;
}
void Recorder::open_files() {
  char slug[rec::kSlugMax + 1];
  if (prefix[0]) {
    txt::copy(slug, sizeof slug, prefix);
  } else {
    struct exb_project p;
    slug[0] = 0;
    if (exb_project(&p) == 0) rec::slug(p.name, slug, sizeof slug);
    if (!slug[0]) txt::copy(slug, sizeof slug, "sidecar");
  }
  list.next(take, sizeof take, slug, local());
  made = 0;
  for (int i = 0; i < recmsg::kSources; ++i) {
    if (!(take_mask >> i & 1)) continue;
    char path[128];
    file_of(path, sizeof path, i);
    const int h = exb_stream_open(path, 1, stereo_file(i) ? 2 : 1, bits);
    if (h <= 0) return fail("cannot create a file");
    stream[i] = h, ++streams;
  }
  char line[160];
  txt::Out o(line, sizeof line);
  o.raw("rec: ").raw(take).raw(" started: ").num((uint32_t)streams).raw(" files, ").num(bits).raw("-bit").raw(arm ? ", armed by PLAY" : "");
  exb_log(line);
}
void Recorder::fail(const char* why) {
  if (state != kRecording) return;        // (the first error stays)
  txt::copy(error, sizeof error, why);
  arm = false, want = kDrop, send = true;
  close_files();
}
void Recorder::stop() {
  arm = false, changed = true;
  if (state == kArmed) state = kIdle, wait_list = false, want = kDrop, send = true;
  else if (state == kRecording) want = kEnd, send = true;
}
void Recorder::close_files() {
  state = kFinishing, changed = true;
  // (A stream closed before its file is there loses what it holds: that one is closed when it opens, stream_done())
  for (int i = 0; i < recmsg::kSources; ++i)
    if (stream[i] > 0 && made >> i & 1) exb_stream_close(stream[i]);
  if (!streams) closed_all();
}
void Recorder::closed_all() {
  char line[160];
  txt::Out o(line, sizeof line);
  o.raw("rec: ").raw(take).raw(" stopped: ").num(frames).raw(" frames (").num(frames / recwav::kRate).raw(" s), dropped ").num(drops).raw(" blocks");
  if (error[0]) o.raw(", error: ").raw(error);
  exb_log(line);
  state = kIdle, changed = true;
  list.hold(false);
  if (frames) {
    if (error[0]) list.scan();            // (what the card has of it)
    else list.add(take);
    for (int i = 0; i < recmsg::kSources; ++i) {
      char path[128];
      file_of(path, sizeof path, i);
      if (take_mask >> i & 1) came(ctx, path, true);
    }
    select(take, -1);                     // a take that ended is the one to play
  } else {
    list.scan();                          // what is there of it
  }
  const char* why = "";
  if (!arm) want = kDrop, send = true;
  else if (!begin(true, true, &why)) arm = false, txt::copy(error, sizeof error, why);
}

void Recorder::heard(const recmsg::State& s, uint64_t now) {
  if (s.play_seq == pseq && pstream && play_open && !pclosing) {
    pstate = s.play, play_heard = now, changed = true;
    pos = s.pos;
    if (s.play == kOver) {
      if (s.fault & kUnder) ++underruns, resume = false, txt::copy(play_error, sizeof play_error, "card too slow: faded out");
      from = resume ? s.pos : 0, go = resume, resume = false;
      if (!go) pos = 0;
      drop_stream();
    } else if (s.play == kPaused) {
      halting = false, paused = true, from = s.pos;
      if (from + kFadeFrames >= len) from = pos = 0, paused = false, drop_stream();   // (at the end: that is a stop)
    }
  }
  const bool on = s.phase == kTakes || s.phase == kEnding;
  if (s.seq != seq || state == kIdle) {
    if ((on || s.phase == kWaits) && state == kIdle) want = kDrop, send = true;
    return;
  }
  heard_at = now;
  if (state == kArmed && (on || s.phase == kEnded)) {
    state = kRecording;
    list.hold(true);
    halt(false);                          // never both
    frames = drops = silence = 0;
    if (s.phase != kEnded) open_files();
  }
  if (state != kRecording) return;
  changed = true;
  frames = s.frames, drops = s.drops, silence = s.silence;
  if (s.phase == kEnded) {
    if (s.fault & kLate) return fail("the files did not open in time");
    return close_files();
  }
  if (s.streams) return;
  uint8_t m[4 + 2 * recmsg::kSources] = {'R', 'H', seq, 0};
  int n = 0;
  for (const int h : stream)
    if (h > 0) m[4 + 2 * n] = (uint8_t)h, m[5 + 2 * n] = (uint8_t)(h >> 8), ++n;
  m[3] = (uint8_t)n;
  tell(m, 4 + 2 * n);                     // (lost: it asks again)
}

bool Recorder::msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (n < 2 || d[0] != 'R') return false;
  if (who == kFromMod) {
    if (d[1] == 'V' && n >= 5) voices = (uint8_t)(d[2] | d[3] << 7), fx_now = d[4] != 0;
    return d[1] == 'V';
  }
  if (who != recorder()) return true;
  if (d[1] == 'S' && n >= sizeof(recmsg::State)) {
    recmsg::State s;
    memcpy(&s, d, sizeof s);
    heard(s, exb_now());
  } else if (d[1] == 'K' && n >= 4 && d[2] + d[3] <= recmsg::kSources && n >= 4u + 2u * d[3]) {
    for (int i = 0; i < d[3]; ++i) {
      const uint16_t v = (uint16_t)(d[4 + 2 * i] | d[5 + 2 * i] << 8);
      if (v > peak[d[2] + i]) peak[d[2] + i] = v;
      if (v > touch_peak[d[2] + i]) touch_peak[d[2] + i] = v;
    }
    changed = true;
  }
  return true;
}

bool Recorder::stream_done(const struct exb_event& e) {
  const int code = (int)(e.b & 0xFF);
  if (pstream && e.a == (uint32_t)pstream) {
    changed = true;
    if (e.b & EXB_DONE_OPEN) {
      if (code) return play_failed("cannot open the file"), true;
      if (pclosing) return true;
      play_open = true;
      uint8_t m[16] = {'R', 'P', ++pseq, width, (uint8_t)pstream, (uint8_t)(pstream >> 8), (uint8_t)level, 0};
      put32(m + 8, from), put32(m + 12, len);
      if (!go || !tell(m, sizeof m)) return drop_stream(), true;
      go = false, pstate = kCue, pos = from, play_heard = exb_now();
    } else if (!(e.b & EXB_DONE_END)) {   // (all read: RECORDER still has some to play, and says when it is over)
      if (!pclosing) play_failed(code == EXB_DONE_ENDED ? "ended by the Expander" : "read failed");
      pstream = 0, play_open = pclosing = halting = false;
    }
    return true;
  }
  for (int& h : stream) {
    if (h <= 0 || e.a != (uint32_t)h) continue;
    if (e.b == EXB_DONE_OPEN) {
      made |= 1u << (&h - stream);
      if (state == kFinishing) exb_stream_close(h);
      return true;
    }
    if (!(e.b & (EXB_DONE_OPEN | EXB_DONE_END))) h = 0, --streams;
    if (code || !h) {
      if (state == kRecording) fail(card_words(code));
      else if (code && !error[0]) txt::copy(error, sizeof error, card_words(code)), arm = false;
      else if (!h && !streams && state == kFinishing) return closed_all(), true;
    }
    if (!h && !streams && state == kFinishing) closed_all();
    return true;
  }
  return false;
}
bool Recorder::done(const struct exb_event& e) {
  if (list.done(e)) return true;
  if (remove_job > 0 && e.a == (uint32_t)remove_job) {
    remove_job = 0;
    char path[128];
    sniprintf(path, sizeof path, TAKES_FOLDER "/%s", removing);
    if (e.b) {
      sniprintf(error, sizeof error, "%s", e.b == EXB_DONE_DENIED ? "del: a computer put files in that take" : "del: could not delete a file");
      exb_log(error);
    }
    removing[0] = 0, changed = true;
    came(ctx, path, false);
    list.scan();
    return true;
  }
  if (load_job > 0 && e.a == (uint32_t)load_job) {
    load_job = 0;
    if (load_stale) load_stale = false;   // (asked for again)
    else if (load == kFolder) folder_in(e.b ? 0 : (int)e.n);
    else if (load == kHead) head_in(e.b ? 0 : (int)e.n);
    changed = true;
    return true;
  }
  return stream_done(e);
}

// ---- the playback

void Recorder::path_of_channel(char* out, unsigned cap) const { sniprintf(out, cap, TAKES_FOLDER "/%s/%s", sel, ch[ch_i].file); }
void Recorder::drop_stream() {
  pstate = kNothing;
  halting = false;
  if (pstream && !pclosing) pclosing = true, exb_stream_close(pstream);
}
void Recorder::play_failed(const char* why) {
  txt::copy(play_error, sizeof play_error, why);
  const uint8_t m[4] = {'R', 'Q', pseq, kStop};
  if (play_open) tell(m, sizeof m);
  go = resume = paused = false, from = pos = 0, changed = true;
  drop_stream();
}
void Recorder::halt(bool pause) {
  go = resume = false, changed = true;
  if (!pause) paused = false, from = 0;
  if (!pstream || pclosing) return (void)(pos = from);
  if (!play_open) return pos = from, drop_stream();
  const uint8_t m[4] = {'R', 'Q', pseq, pause ? kPause : kStop};
  if (!tell(m, sizeof m)) return drop_stream();
  halting = true;
}
void Recorder::select(const char* t, int nn) {
  halt(false);
  if (t != sel) txt::copy(sel, sizeof sel, t);
  want_nn = nn, chs = ch_i = 0, len = pos = 0, width = pbits = 0;
  load = sel[0] ? kFolder : kLoaded;
  load_stale = load_job > 0;
  changed = true;
}
void Recorder::channel(int i) {
  if (!chs) return;
  i = i < 0 ? 0 : i >= chs ? chs - 1 : i;
  if (i == ch_i) return;
  const bool on = play_state() == kPlaying, was_paused = paused;
  const uint32_t at = go ? from : pos;
  ch_i = i, load = kHead, load_stale = load_job > 0;
  if (!on && !was_paused) return (void)(changed = true);
  halt(false);
  if (on && halting) return (void)(resume = true);   // from the frame its fade ends on
  drop_stream();                          // (paused: it is silent already)
  from = pos = at, go = on, paused = was_paused;
}
bool Recorder::play(const char** why) {
  if (busy()) return *why = "a take is recording", false;
  if (recorder() < 0) return *why = "off: the Rytm's Sidecar has not started the recorder", false;
  if (!list.ready || list.busy()) return *why = "the takes are being read: try again", false;
  if (!list.n) return *why = "no take in /Recordings", false;
  if (removing[0] && txt::same(sel, removing)) return *why = "no such take", false;
  if (load == kLoaded && !chs) return sniprintf(why_, sizeof why_, "no WAV in %s", sel), *why = why_, false;
  play_error[0] = 0, changed = true;
  if (play_state() == kPlaying) return true;
  if (paused && pstream && play_open && !pclosing) {
    const uint8_t m[4] = {'R', 'Q', pseq, kGoOn};
    if (tell(m, sizeof m)) return paused = false, play_heard = exb_now(), true;
  }
  paused = false, go = true;
  return true;
}
int Recorder::play_state() const {
  if (!list.n) return recorder::kNone;
  if (halting) return resume ? recorder::kPlaying : recorder::kStopping;
  return go || (pstream && play_open && !paused && !pclosing) ? recorder::kPlaying : recorder::kStopped;
}
void Recorder::folder_in(int n) {
  chs = ch_i = 0;
  for (int i = 0; i < n && chs < kChannels; ++i) {   // rec_play.cpp load_channels
    const struct exb_file& f = entries[i];
    const int l = (int)strlen(f.name);
    if (f.dir || l < 8 || l >= takes::kName || f.name[0] < '0' || f.name[0] > '9' || f.name[1] < '0' || f.name[1] > '9' || f.name[2] != '_') continue;
    if (!rec::is_wav_name(f.name) || f.size < recwav::kHeader) continue;
    Channel c;
    txt::copy(c.file, sizeof c.file, f.name);
    txt::copy(c.name, sizeof c.name, f.name + 3, (size_t)l - 7);
    c.nn = (f.name[0] - '0') * 10 + f.name[1] - '0', c.size = f.size;
    int at = chs++;
    while (at > 0 && ch[at - 1].nn > c.nn) ch[at] = ch[at - 1], --at;
    ch[at] = c;
  }
  for (int i = 0; i < chs; ++i)
    if (ch[i].nn == want_nn) ch_i = i;
  load = chs ? kHead : kLoaded;
  if (chs || !go) return;
  char w[sizeof play_error];
  sniprintf(w, sizeof w, "no WAV in %s", sel);
  play_failed(w);
}
void Recorder::head_in(int n) {
  load = kLoaded, len = 0, width = pbits = 0;
  const uint32_t align = n == (int)sizeof head ? recwav::ours(head) : 0;
  if (!align) {
    char w[sizeof play_error];
    sniprintf(w, sizeof w, "not one of ours: %s", ch[ch_i].file);
    if (go) play_failed(w);
    return;
  }
  uint64_t data = recwav::get32(head + recwav::kHeader - 4);
  const uint64_t have = ch[ch_i].size - recwav::kHeader;
  if (data > have) data = have;           // cut short: what the file holds
  width = (uint8_t)recwav::get16(head + 22), pbits = (uint8_t)recwav::get16(head + 34), len = (uint32_t)(data / align);
  if (from >= len) from = 0;
}
void Recorder::play_step(uint64_t now) {
  if (list_gen != list.gen && list.ready) {   // the takes were read: the one chosen, else the newest
    list_gen = list.gen, changed = true;
    if (!sel[0] || list.find(sel) < 0) select(list.n ? list.at_place(0) : "", -1);
  }
  if (load != kLoaded && load_job <= 0) {
    char path[160];
    if (load == kFolder) sniprintf(path, sizeof path, TAKES_FOLDER "/%s", sel);
    else path_of_channel(path, sizeof path);
    load_job = load == kFolder ? exb_file_list(path, 0, entries, 64) : exb_file_read(path, 0, head, sizeof head);
    if (load_job <= 0) load_job = 0;      // (again soon)
  }
  if (go && load == kLoaded && !pstream && !busy()) {
    if (!len) return play_failed("nothing in that file");
    char path[160];
    path_of_channel(path, sizeof path);
    pstream = exb_stream_open(path, 0, width, 24);
    play_open = pclosing = false;
    if (pstream <= 0) pstream = 0, play_failed("cannot open the file");
  }
  if (pstream && play_open && !pclosing && !(paused && !halting) && now - play_heard > kGone) play_failed("the recorder is not there any more");
}

// ---- the console

bool Recorder::remove(const char* t, const char** why) {
  if (busy()) return *why = "a take is recording: stop first", false;
  if (!list.ready || removing[0]) return *why = "busy: try again", false;
  if (list.find(t) < 0) return *why = "no such take", false;
  txt::copy(removing, sizeof removing, t);
  if (txt::same(sel, t)) halt(false), pstream && !pclosing ? drop_stream() : void();
  return true;
}
bool Recorder::play_command(const char* v, const char** why) {
  const char* a;
  if (txt::same(v, "start")) return play(why);
  if (txt::same(v, "stop")) return halt(false), true;
  if (txt::same(v, "pause")) return play_state() == kPlaying ? halt(true) : void(), true;
  if (txt::same(v, "scan")) return list.scan(), true;
  if ((a = after(v, "level:"))) {
    level = number(a) > 127 ? 127 : number(a), changed = true;
    const uint8_t m[3] = {'R', 'L', (uint8_t)level};
    tell(m, sizeof m);
    return true;
  }
  if ((a = after(v, "ch:"))) return channel(number(a)), true;
  if ((a = after(v, "take:"))) {
    if (!list.n) return true;
    const int i = number(a) >= list.n ? list.n - 1 : number(a);
    if (!txt::same(list.at_place(i), sel)) select(list.at_place(i), -1);
    return true;
  }
  int nn = -1;
  char t[takes::kName];
  if ((a = after(v, "toggle:"))) {
    if (txt::same(a, sel) && play_state() == kPlaying) return halt(true), true;
    if (txt::same(a, sel) && paused) return play(why);
    txt::copy(t, sizeof t, a);
  } else if ((a = after(v, "start:"))) {
    const char* slash = txt::find(a, '/');
    if (!slash || slash == a || slash - a >= (int)sizeof t) return *why = "play=start:TAKE/NN", false;
    txt::copy(t, sizeof t, a, (size_t)(slash - a));
    nn = number(slash + 1);
  } else {
    return *why = "play=start|stop|pause|scan|take:N|ch:N|level:0..127|start:TAKE/NN|toggle:TAKE", false;
  }
  if (busy()) return *why = "a take is recording", false;
  if (!list.ready || list.busy()) return *why = "the takes are being read: try again", false;
  if (list.find(t) < 0 || txt::same(t, removing)) return *why = "no such take", false;
  if (recorder() < 0) return *why = "off: the Rytm's Sidecar has not started the recorder", false;
  select(t, nn);
  play_error[0] = 0, go = true;
  return true;
}
int Recorder::command(const char* line, txt::Out* o) {
  const char* why = nullptr;
  bool ok = true;
  if (txt::starts(line, "play") && (!line[4] || line[4] == '=')) {
    if (line[4]) ok = play_command(line + 5, &why);
    if (!ok) return o->raw("play: ").raw(why), -1;
    return say_play(o), 1;
  }
  if (!txt::starts(line, "rec") || (line[3] && line[3] != '=')) return 0;
  const char *v = line[3] ? line + 4 : nullptr, *a;
  if (!v) {
  } else if (txt::same(v, "start") || txt::same(v, "arm")) {
    halt(false);
    ok = begin(txt::same(v, "arm"), false, &why);
  } else if (txt::same(v, "stop")) {
    stop();
  } else if ((a = after(v, "ch:"))) {
    uint32_t m = mask;
    ok = rec::parse_list(a, &m, why_, sizeof why_), why = why_;
    if (ok) ok = choose(m, &why);
  } else if ((a = after(v, "bits:"))) {
    if (state != kIdle) ok = false, why = "busy: stop first";
    else if (number(a) != 16 && number(a) != 24) ok = false, why = "bits: 16 or 24";
    else bits = (uint8_t)number(a);
  } else if ((a = after(v, "name:"))) {
    ok = !*a || rec::valid_prefix(a);
    if (ok) txt::copy(prefix, sizeof prefix, a);
    else why = "name: 1..24 of A-Z a-z 0-9 _ - (or none: the project's name)";
  } else if ((a = after(v, "del:"))) {
    ok = remove(a, &why);
  } else if ((a = after(v, "vol:"))) {
    ok = txt::same_nocase(a, "SD"), why = "vol: the SD card only";
  } else {
    ok = false, why = "rec=start|stop|arm|ch:LIST|bits:16|24|name:PREFIX|del:TAKE";
  }
  changed = true;
  if (!ok) return o->raw("rec: ").raw(why), -1;
  return say(o), 1;
}
bool Recorder::choose(uint32_t sources, const char** why) {
  if (state != kIdle) return *why = "busy: stop first", false;
  return mask = sources, changed = true;
}
bool Recorder::meters() const {
  const uint8_t m[2] = {'R', 'M'};
  return tell(m, sizeof m);
}
void Recorder::touch_peaks(uint16_t out[recmsg::kSources]) { memcpy(out, touch_peak, sizeof touch_peak), memset(touch_peak, 0, sizeof touch_peak); }
Shown Recorder::shown() const {
  const int at = sel[0] ? list.find(sel) : 0;
  Shown s = {state, (uint8_t)play_state(), ready, fx_now, frames, take, error, sel, chs ? ch[ch_i].name : "", play_error,
             ch_i, chs, at < 0 ? 0 : at, list.n, level, pos, len,
             arm, paused, bits, rec::bytes_per_second(mask, bits, state == kIdle ? voices : stereo) >> 10, drops};
  return s;
}
void Recorder::say(txt::Out* o) const {   // rec_pi.cpp Say
  static const char* const kState[] = {"idle", "armed", "recording", "finishing"};
  char ids[80];
  rec::list_ids(mask, ids, sizeof ids);
  o->raw("rec: ").raw(kState[state]).raw(arm ? " (PLAY/STOP)" : "").raw(", ").num(bits).raw("-bit, name ").raw(prefix[0] ? prefix : "the project's");
  o->raw(", channels ").raw(ids[0] ? ids : "none").raw(" (").num(rec::files(mask)).raw(" files, ").num(rec::bytes_per_second(mask, bits, voices) >> 10);
  o->raw(" KB/s), take ").raw(take[0] ? take : "-").ch(' ').num(frames / recwav::kRate).raw(" s, dropped ").num(drops);
  if (error[0]) o->raw(", error: ").raw(error);
}
void Recorder::say_play(txt::Out* o) const {
  static const char* const kState[] = {"no take", "stopped", "playing", "stopping"};
  o->raw("play: ").raw(kState[play_state()]).raw(": take ").raw(sel[0] ? sel : "-").raw(" (").num(sel[0] ? (uint32_t)list.find(sel) + 1 : 0).ch('/').num((uint32_t)list.n);
  o->raw("), channel ").raw(chs ? ch[ch_i].name : "-").raw(" (").num(chs ? (uint32_t)ch_i + 1 : 0).ch('/').num((uint32_t)chs).raw("), ");
  o->num(pos / recwav::kRate).raw(" / ").num(len / recwav::kRate).raw(" s, level ").num((uint32_t)level).raw(", underruns ").num(underruns);
  if (play_error[0]) o->raw(", error: ").raw(play_error);
}

// ---- the page

bool Recorder::mine(const web::Msg& m) { return m.n >= 10 && !memcmp(m.text, "POST /time", 10) && (m.n == 10 || m.text[10] == '\n' || m.text[10] == '?'); }
void Recorder::ask(web::Page* web, const web::Msg& m) {   // "epoch=1700000000&tz=60": seconds since 1970, minutes east
  int64_t epoch = 0, tz = 0;
  for (int i = 10; i < m.n;) {
    int end = ++i;
    while (end < m.n && m.text[end] != '&' && m.text[end] != '\n') ++end;
    char v[24];
    txt::copy(v, sizeof v, m.text + i, (size_t)(end - i));
    if (txt::starts(v, "epoch=")) {
      for (const char* p = v + 6; *p >= '0' && *p <= '9'; ++p) epoch = epoch * 10 + (*p - '0');
    } else if (txt::starts(v, "tz=")) {
      tz = v[3] == '-' ? -number(v + 4) : number(v + 3);
    }
    i = end;
  }
  if (epoch < 1600000000 || epoch > 4000000000 || tz < -1440 || tz > 1440) return (void)web->result(m, 400, "epoch and tz");
  clock = epoch + tz * 60, clock_at = exb_now();
  web->answer(m, "{\"ok\":true}", 11);
}
void Recorder::write_status() {
  txt::Out o(text, sizeof text);
  char ids[80];
  rec::list_ids(mask, ids, sizeof ids);
  const uint32_t need = rec::bytes_per_second(mask, bits, state == kIdle ? voices : stereo) >> 10;
  const uint32_t frame = rec::samples_per_frame(take_mask, stereo) * bits / 8u;
  o.raw("{\"rec\":{\"state\":").num(state).raw(",\"arm\":").num(arm).raw(",\"ready\":").num(ready).raw(",\"bits\":").num(bits);
  o.raw(",\"prefix\":").json(prefix).raw(",\"take\":").json(take).raw(",\"ch\":[").raw(ids).raw("],\"frames\":").num(frames);
  o.raw(",\"bytes\":").num64((uint64_t)frames * frame >> 10).raw(",\"drops\":").num(drops).raw(",\"silence\":").num(silence);
  o.raw(",\"outShort\":0,\"needKBps\":").num(need).raw(",\"ringMs\":1000,\"error\":").json(error);
  const struct exb_board card = status_page::board();
  o.raw(",\"vol\":\"SD\",\"volOk\":1,\"freeKnown\":").num(card.card_mb != 0).raw(",\"totalMB\":").num(card.card_mb).raw(",\"freeMB\":").num(card.card_free_mb).raw(",\"speedKBps\":").num((uint32_t)kSpeed).raw(",\"speedMeasured\":0,\"loadPct\":").num(need * 100 / (uint32_t)kSpeed);
  o.raw(",\"warnPct\":").num((uint32_t)kWarn).raw(",\"peak\":[");
  for (int i = 0; i < recmsg::kSources; ++i) {
    if (i) o.ch(',');
    o.num(state == kIdle ? 0 : peak[i]), peak[i] = 0;
  }
  const int at = sel[0] ? list.find(sel) : 0;
  o.raw("]},\"play\":{\"state\":").num((uint32_t)play_state()).raw(",\"take\":").json(sel).raw(",\"ch\":").json(chs ? ch[ch_i].name : "");
  o.raw(",\"takeI\":").num(at < 0 ? 0 : (uint32_t)at).raw(",\"takes\":").num((uint32_t)list.n).raw(",\"chI\":").num((uint32_t)ch_i).raw(",\"chs\":").num((uint32_t)chs);
  o.raw(",\"posMs\":").num(pos / 48).raw(",\"lenMs\":").num(len / 48).raw(",\"level\":").num((uint32_t)level).raw(",\"underruns\":").num(underruns);
  o.raw(",\"error\":").json(play_error).ch('}');
  more(ctx, &o);
  o.ch('}');
}

// ---- the step

void Recorder::step(uint64_t now, web::Page* web) {
  list.step();
  const bool there = recorder() >= 0;
  if (there != ready) ready = there, changed = true;
  if (wait_list && !list.busy()) {
    wait_list = false;
    if (list.ready && !list.full) send = true;
    else state = kIdle, arm = false, changed = true, txt::copy(error, sizeof error, "cannot read /Recordings");
  }
  if (state == kArmed && !wait_list && !send && now - heard_at > kAgain) send = there, heard_at = now;
  if (state == kRecording && now - heard_at > kGone) fail(there ? "no audio from the Rytm" : "the recorder is not there any more");
  if (send) send_take(now);
  if (removing[0] && !remove_job && !(pstream && txt::same(sel, removing))) {
    char path[128];
    sniprintf(path, sizeof path, TAKES_FOLDER "/%s", removing);
    remove_job = exb_job(EXB_JOB_DELETE, path, nullptr);
    if (remove_job <= 0) remove_job = 0;
  }
  play_step(now);
  if ((changed || !told) && now - told_at >= (told ? kPush : 0) && !web->busy()) {
    write_status();
    web->push(0, "status", text, (int)strlen(text));
    told = true, changed = false, told_at = now;
  }
}
uint32_t Recorder::due(uint64_t now) const {
  if (list.work() || !told) return list.work() ? 0 : 2000;
  uint32_t at = ~0u;
  const auto by = [&at](uint32_t t) { at = t < at ? t : at; };
  if (send) by(2000);
  if ((load != kLoaded && !load_job) || (go && load == kLoaded && !pstream) || (removing[0] && !remove_job)) by(kSoon);
  if (state == kArmed || state == kRecording || (pstream && !paused)) by(kLook);
  if (changed) by(now - told_at >= kPush ? 2000 : (uint32_t)(kPush - (now - told_at)));
  return at;
}

}  // namespace recorder
