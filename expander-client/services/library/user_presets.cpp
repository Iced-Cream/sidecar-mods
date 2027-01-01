// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/user_presets.cpp - see user_presets.h.
#include "user_presets.h"

#include "row_slots.h"
#include "voices.h"

namespace user {
namespace {
constexpr uint64_t kAgainUs = 20000, kSettleUs = 500000, kCheckUs = 1000000, kSaveUs = 2000000;
constexpr const char* kFolderName = "/shared/PRESETS";

int text_to(uint8_t* to, const char* s, int most) {
  int n = 0;
  for (; n < most && s[n]; ++n) to[1 + n] = (uint8_t)s[n];
  return to[0] = (uint8_t)n, 1 + n;
}
uint32_t mix(uint32_t h, const void* d, size_t n) {
  for (size_t k = 0; k < n; ++k) h = (h ^ ((const uint8_t*)d)[k]) * 16777619u;
  return h;
}
}  // namespace

void Presets::init(const Slots* s) {
  memset(static_cast<void*>(this), 0, sizeof *this);
  slots = s;
  rmp_preset_names_init(&nm);
  for (List& x : l) rmp_preset_index_init(&x.ix);
}
void Presets::hello() { n_loads = n_asks = 0, save.on = false; }
void Presets::changed(const char* p, uint64_t now) {
  const size_t k = strlen(kFolderName);
  if (strncmp(p, kFolderName, k < strlen(p) ? k : strlen(p))) return;   // (a folder above it too)
  scan_at = now + kSettleUs;
  for (List& x : l) x.todo = x.on;
}

// ---- who has which list
int Presets::list_of(const char* id) const {
  for (int k = 0; k < kLists; ++k)
    if (l[k].on && txt::same(l[k].id, id)) return k;
  return -1;
}
int Presets::slot_list(int s) const { return slots->offer[s].state == Slots::kPlays ? list_of(slots->id(s)) : -1; }
int Presets::voice(uint16_t who) {
  for (int k = 0; k < kVoices; ++k)
    if (v[k].on && v[k].inst == who) return k;
  return -1;
}
// (not there, or no room: it asks again as its page opens)
static void say_play(const uint8_t* d, int n) {
  int play, count;
  if (exb_part(req::kPlay, -1, &play, &count) == 0) exb_send(play, EXB_EV_MSG, 0, 0, d, n, 0);
}
bool Presets::msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (n >= 4 && d[0] == 'U' && d[1] == 'Q') {
    if (d[2] >= kU || d[3] >= kMost) return true;
    for (int i = 0; i < n_asks; ++i)
      if (ask[i].slot == d[2] && ask[i].who == who) return ask[i].from = d[3], true;
    if (n_asks < kAskNames) ask[n_asks++] = {d[2], d[3], who};
    return true;
  }
  if (who == rows::kFromMod) return false;
  if (n < 2 || d[0] != 'R') return false;
  if (d[1] == 'I' && n == 2) {
    struct exb_view about;                             // (the id and the files' ending are in the plugin itself)
    memset(&about, 0, sizeof about);
    if (exb_view(who, 0x1000, &about) || about.lines < 8) return false;
    const char *id = about.text[2], *ext = about.text[7];
    if (!*id || strlen(id) >= kId || strlen(ext) >= sizeof l[0].ext) return true;
    int k = list_of(id), at = voice(who);
    for (int i = 0; i < kLists && k < 0; ++i) {        // a place no voice has
      bool used = l[i].on && (st != kIdle && at_list == i);
      for (const Voice& y : v) used |= l[i].on && y.on && y.list == i;
      if (used) continue;
      k = i, l[k].on = l[k].todo = true, l[k].rev = l[k].n = 0, l[k].print = 0;
      txt::copy(l[k].id, kId, id), txt::copy(l[k].ext, sizeof l[k].ext, ext);
      rmp_preset_index_init(&l[k].ix);
    }
    for (int i = 0; i < kVoices && at < 0; ++i)
      if (!v[i].on) at = i;
    const int t = at < 0 || k < 0 ? -1 : voices::Voices::track_of(who);
    if (t >= 0) v[at] = {who, (uint8_t)t, (uint8_t)k, true, true};
    return true;
  }
  const int k = voice(who);
  if (k < 0) return false;                             // (RECORDER's messages begin with an R too)
  if (d[1] == 'L' && n >= 5) {
    int i = 0;
    while (i < n_loads && !(load[i].inst == who && load[i].which == d[2])) ++i;
    if (i == n_loads && n_loads == kLoads) return true;  // (it asks again)
    if (i == 0 && n_loads && st >= kLoadEntry && st <= kLoadSend) {   // it is on its way
      if (load[0].rev == d[3] && load[0].entry == d[4]) return true;
      i = n_loads < kLoads ? n_loads : 0;
    }
    load[i] = {who, d[2], d[3], d[4], v[k].list}, n_loads += i == n_loads;
    return true;
  }
  if (d[1] == 'W' && n >= 6) {
    uint8_t m[7 + 32] = {'U', 'W', 0, 0, d[2], d[3], 0};
    uint32_t at = 6;
    for (int p = 0; p < 16 && at < n; ++p)
      if (d[4 + (p >> 3)] >> (p & 7) & 1) m[7 + 2 * m[6]] = (uint8_t)p, m[8 + 2 * m[6]] = d[at++] & 127, ++m[6];
    for (int s = 0; s < kU; ++s)
      if (slot_list(s) == v[k].list) return m[2] = v[k].track, m[3] = (uint8_t)s, exb_tell(m, 7 + 2 * m[6]), true;
    return true;
  }
  if (d[1] == 'V' && n >= 18) {
    if (!save.on || save.n || save.list != v[k].list) return true;
    txt::Out o(save.text, sizeof save.text);
    for (int p = 0; p < 16; ++p)
      if (d[2 + p] < 128) o.ch('P').num((uint32_t)p + 1).ch(' ').num(d[2 + p]).ch('\n');
    return save.n = o.n, true;
  }
  return false;
}

// ---- the card, a job at a time
bool Presets::ran(int h, int s, uint64_t now) {
  if (h > 0) return job = h, st = (uint8_t)s, got = false, true;
  return retry_at = now + kAgainUs, false;
}
bool Presets::done(const struct exb_event& e) {
  if (job <= 0 || e.a != (uint32_t)job) return false;
  job = 0, got = true, code = (int)(e.b & 0xFF), len = (int)e.n;
  return true;
}
void Presets::folder_of(const List& x, txt::Out* o) const { o->raw(kFolderName).ch('/').raw(x.id); }

// A list's folder: its entries, then every file for its size, its time and a generic one's values
void Presets::scan_step(uint64_t now) {
  List& x = l[at_list];
  txt::Out o(path, sizeof path);
  folder_of(x, &o);
  if (st == kIdle) {
    rmp_preset_scan_begin(&nm, &x.ix, at_list), from = 0;
    return (void)ran(exb_file_list(path, 0, page, 16), kFolder, now);
  }
  if (st == kFolder) {
    if (got) {
      const int n = code ? 0 : len < 16 ? len : 16;
      for (int i = 0; i < n; ++i)
        if (!page[i].dir && page[i].name[0] != '.') rmp_preset_add(&nm, &x.ix, page[i].name, (uint16_t)page[i].at, x.ext);
      if (n) from = page[n - 1].at + 1;
      if (n == 16) return (void)ran(exb_file_list(path, from, page, 16), kFolder, now);   // (not taken: these again)
      rmp_preset_scan_end(&nm, &x.ix);
      entry = pages = 0, print = mix(mix(2166136261u, &x.ix.print, 4), &x.ix.n, 1);
    }
    if (entry >= x.ix.n) return scanned();
    for (here = 0; here < pages; ++here)               // (most folders are in the names' order)
      if (page[here].at == x.ix.dir[entry]) break;
    if (here == pages) return (void)(pages = 0, ran(exb_file_list(path, x.ix.dir[entry], page, 16), kEntry, now));
    st = kEntry, code = 0;
  }
  if (st == kEntry) {
    if (!pages) here = 0, pages = code || len < 1 ? 0 : len < 16 ? len : 16;
    const bool there = pages && page[here].at == x.ix.dir[entry];
    uint8_t* w = x.what[entry];
    memset(w, 255, sizeof x.what[0]), w[0] = x.ix.kind[entry];
    const struct exb_file& f = page[here];
    const bool reads = there && w[0] == RMP_PRESET_GENERIC && !f.dir && f.size;
    if (reads && !ran(exb_file_read(o.ch('/').raw(f.name).b, 0, buf, f.size < kFile ? (int)f.size : kFile), kText, now)) return;
    if (there) print = mix(mix(print, &f.size, 8), &f.time, 4);
    if (reads) return;
  } else if (!code && len > 0) {
    int16_t values[16];
    rmp_preset_parse((const char*)buf, (uint32_t)len, values, page[here].size > kFile);
    for (int p = 0; p < 16; ++p) x.what[entry][1 + p] = values[p] < 0 || values[p] > 127 ? 255 : (uint8_t)values[p];
  }
  ++entry, st = kFolder, got = false;                  // the next one
}
void Presets::scanned() {
  List& x = l[at_list];
  print = mix(print, x.what, sizeof x.what[0] * x.ix.n);
  st = kIdle;
  if (x.rev && x.print == print) return;
  x.print = print, x.n = x.ix.n, x.rev = (uint8_t)(x.rev == 255 ? 1 : x.rev + 1);
  for (Voice& y : v) y.tell |= y.on && y.list == at_list;
  for (int s = 0; s < kU; ++s)
    if (slot_list(s) == at_list) news |= (uint8_t)(1u << s), play_news |= (uint8_t)(1u << s);
}
// A native preset for a voice. The list may have changed since: then the voice has another by now, and asks anew
void Presets::load_step(uint64_t now) {
  const Load& q = load[0];
  const List& x = l[q.list];
  const auto over = [this] { memmove(load, load + 1, sizeof load[0] * (size_t)--n_loads), st = kIdle; };
  const auto say = [&](int ok) {
    const uint8_t m[6] = {'R', 'N', q.which, q.rev, q.entry, (uint8_t)ok};
    return exb_send(q.inst, EXB_EV_MSG, 0, 0, m, sizeof m, 0) >= 0;
  };
  txt::Out o(path, sizeof path);
  folder_of(x, &o);
  if (st == kIdle) {
    if (!x.on || q.rev != x.rev || q.entry >= x.n || x.todo) return over();
    return (void)ran(exb_file_list(path, x.ix.dir[q.entry], page, 1), kLoadEntry, now);
  }
  if (st == kLoadEntry) {
    if (code || len != 1 || page[0].dir || !page[0].size || page[0].size > kFile) return say(0), over();   // whole or not at all
    o.ch('/').raw(page[0].name);
    return (void)(ran(exb_file_read(path, 0, buf + 6, (int)page[0].size), kLoadText, now) || (got = true));
  }
  if (st == kLoadText) {
    if (code || len != (int)page[0].size) return say(0), over();
    if (!say(1)) return (void)(retry_at = now + kAgainUs);
    st = kLoadSend, sent = 0;
  }
  while (sent < len) {
    const int n = len - sent < kPiece ? len - sent : kPiece;
    uint8_t* m = buf + sent;                            // (the head stands over bytes that are sent)
    m[0] = 'R', m[1] = 'P', m[2] = (uint8_t)sent, m[3] = (uint8_t)(sent >> 8), m[4] = (uint8_t)len, m[5] = (uint8_t)(len >> 8);
    if (exb_send(q.inst, EXB_EV_MSG, 0, 0, m, 6 + n, 0) < 0) return (void)(retry_at = now + kAgainUs);
    sent += n;
  }
  over();
}

void Presets::tell() {
  static uint8_t m[4 + kMost * 17];
  for (Voice& y : v) {
    const List& x = l[y.list];
    if (!y.on || !y.tell || !x.rev) continue;
    m[0] = 'R', m[1] = 'I', m[2] = x.rev, m[3] = x.n;
    memcpy(m + 4, x.what, 17u * x.n);
    if (exb_send(y.inst, EXB_EV_MSG, 0, 0, m, 4 + 17 * x.n, 0) < 0) return;
    y.tell = false;
  }
  for (int s = 0; s < kU; ++s) {
    const int k = (news | play_news) >> s & 1 ? slot_list(s) : -1;
    const uint8_t w[7] = {'U', 'F', (uint8_t)s, k < 0 ? (uint8_t)0 : l[k].rev, k < 0 ? (uint8_t)0 : l[k].n, 0, 0};
    if (k >= 0 && play_news >> s & 1) say_play(w, sizeof w);
    play_news &= (uint8_t)~(1u << s);
    if (k >= 0 && news >> s & 1 && exb_tell(w, sizeof w)) return;
    news &= (uint8_t)~(1u << s);
  }
  for (int i = 0; i < n_asks; ++i) {
    const int s = ask[i].slot, k = slot_list(s);
    if (k >= 0 && (!l[k].rev || l[k].todo)) continue;
    if (k >= 0 && !rmp_preset_names_ok(&nm, &l[k].ix, k)) { l[k].todo = true; continue; }   // (the names are another list's)
    uint8_t f[7 + kNamesAnswer * RMP_PRESET_NAME] = {'U', 'F', (uint8_t)s, k < 0 ? (uint8_t)1 : l[k].rev, k < 0 ? (uint8_t)0 : l[k].n, ask[i].from};
    int n = 7;
    for (int e = ask[i].from; k >= 0 && e < l[k].n && f[6] < kNamesAnswer; ++e, ++f[6]) n += text_to(f + n, nm.name[e], RMP_PRESET_NAME - 1);
    if (ask[i].who == rows::kFromMod ? exb_tell(f, n) : exb_send(ask[i].who, EXB_EV_MSG, 0, 0, f, n, 0)) return;
    ask[i--] = ask[--n_asks];
  }
}
void Presets::step(uint64_t now) {
  if (now - checked >= kCheckUs) {                     // another request's grant brings no event
    checked = now;
    for (Voice& y : v)
      if (y.on && !voices::Voices::on_track(y.track, y.inst)) y.on = false;
  }
  tell();
  if (save.on && !save.n && now >= save.until) save.on = false, exb_log("LIBRARY: no voice plays that plugin: the preset is not saved");
  if (now < retry_at || job > 0 || !card) return;
  if (st == kSave) {
    txt::Out o(path, sizeof path);
    exb_log(o.raw("U").num((uint32_t)save.slot + 1).raw(" preset ").raw(save.name).raw(code ? " not written" : " saved").b);
    st = kIdle, save.on = false, l[save.list].todo = true, scan_at = now;
  }
  if (st >= kLoadEntry) return load_step(now);
  if (st != kIdle) return scan_step(now);
  if (save.on && save.n) {
    txt::Out o(path, sizeof path);
    folder_of(l[save.list], &o);
    o.ch('/').raw(save.name).raw(".txt");
    return (void)ran(exb_file_write(path, save.text, save.n), kSave, now);
  }
  if (n_loads) return load_step(now);
  for (int k = 0; k < kLists && now >= scan_at; ++k)
    if (l[k].on && l[k].todo) return at_list = (uint8_t)k, scan_step(now), (void)(l[k].todo = st == kIdle);
}
uint32_t Presets::due(uint64_t now) const {
  uint64_t t = ~0ull;
  const auto at = [&t](uint64_t x) { t = x < t ? x : t; };
  bool voices = false, telling = news || n_asks, todo = false;
  for (const Voice& y : v) voices |= y.on, telling |= y.on && y.tell;
  for (const List& x : l) todo |= x.on && x.todo;
  if (voices) at(checked + kCheckUs);
  if (telling && job <= 0) at(now + kAgainUs);
  if (save.on && !save.n) at(save.until);
  if (job <= 0 && card) {
    if (st != kIdle || n_loads || (save.on && save.n)) at(retry_at);
    else if (todo) at(scan_at > retry_at ? scan_at : retry_at);
  }
  return t == ~0ull ? ~0u : t <= now ? 0 : t - now > 0xFFFFFFFEull ? 0xFFFFFFFEu : (uint32_t)(t - now);
}

int Presets::command(const char* c, uint64_t now, txt::Out* o) {
  if (txt::same(c, "um=presets")) {
    for (List& x : l) x.todo = x.on;
    return scan_at = now, o->raw("presets: rescanning"), 1;
  }
  if (!txt::starts(c, "um=save:")) return 0;
  const int s = c[8] >= '1' && c[8] < '1' + kU && c[9] == ':' ? c[8] - '1' : -1;
  char name[RMP_PRESET_NAME];
  int n = 0;
  for (const char* p = s < 0 ? "" : c + 10; *p && n < RMP_PRESET_NAME - 1; ++p) {
    const bool good = (*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == ' ' || *p == '-' || *p == '_';
    name[n++] = good ? *p : '_';
  }
  while (n && name[n - 1] == ' ') --n;
  name[n] = 0;
  if (!n || name[0] == ' ') return o->raw("usage: um=save:<1..5>:<name> (letters, digits, - _ and spaces)"), -1;
  const int k = slot_list(s);
  if (k < 0) return o->ch('U').num((uint32_t)s + 1).raw(" plays no plugin with presets"), -1;
  if (save.on) return o->raw("a preset is being saved: again in a moment"), -1;
  save.on = true, save.list = (uint8_t)k, save.slot = (uint8_t)s, save.n = 0, save.until = now + kSaveUs;
  memcpy(save.name, name, sizeof name);
  static const uint8_t m[2] = {'R', 'S'};
  for (const Voice& y : v)
    if (y.on && y.list == k) exb_send(y.inst, EXB_EV_MSG, 0, 0, m, sizeof m, 0);
  return o->ch('U').num((uint32_t)s + 1).raw(" preset ").raw(name).raw(": saving"), 1;
}

}  // namespace user
