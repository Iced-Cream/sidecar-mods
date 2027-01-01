// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/presets.cpp - see presets.h.
#include "presets.h"

#include <string.h>

#include "juno_patches.h"
#include "voices.h"

namespace presets {
namespace {
constexpr uint32_t kCheckUs = 1000000, kSendUs = 2000, kAgainUs = 20000;
constexpr int kTries = 100;
constexpr uint64_t kAnswerUs = 300000;            // a voice that plays answers what within a few blocks
constexpr int kJunoByte[6] = {5, 6, 7, 11, 12, 14};   // CUT RES ENV ATK DEC REL (upstream's)
constexpr int kRowsBite = 12, kMaxRows = 200, kViewName = 39, kTitle = 47;
const char* const kWords[kKinds] = {"juno", "fm"};
const char* const kUsage = "usage: preset=juno|fm:add|set:<gen>:<folder>:<row>[:<at>]";

int number(const char* p, const char** end) {     // -1: none (upstream's num)
  int x = -1;
  for (*end = p; **end >= '0' && **end <= '9' && x < 100000; ++*end) x = (x < 0 ? 0 : x * 10) + (**end - '0');
  return x;
}
txt::Out& signed_num(txt::Out& o, int x) { return x < 0 ? o.ch('-').num((uint32_t)-x) : o.num((uint32_t)x); }
void plain(txt::Out& o, const char* s) {          // a JSON string, printable (upstream's lists.cpp)
  o.ch('"');
  for (; *s; ++s) {
    if (*s == '"' || *s == '\\') o.ch('\\');
    o.ch(*s >= 0x20 && *s <= 0x7E ? *s : '_');
  }
  o.ch('"');
}
void cut(txt::Out& o, const char* s) {            // ... a name of the card's, cut to what upstream's page is sent
  char t[kViewName + 1];
  txt::copy(t, sizeof t, s);
  o.json(t);
}
}  // namespace

void Presets::init(const int* adopt_job) {
  memset(static_cast<void*>(this), 0, sizeof *this);
  out = txt::Out(text, sizeof text);
  lists.init();
  loading = true;
  card.init();
  was.init(&lists, adopt_job);
  at = -1;
}
void Presets::reload() {
  was.stop();
  lists.reload();
  loading = true;
  save.on = false;
}

// ---- the voices
int Presets::voice(uint16_t who, int kind) {
  int fr = -1;
  for (int k = 0; k < kVoices; ++k) {
    if (v[k].on && v[k].inst == who) return v[k].kind = (uint8_t)kind, k;
    if (!v[k].on && fr < 0) fr = k;
  }
  const int t = fr < 0 ? -1 : voices::Voices::track_of(who);
  if (t < 0) return -1;
  v[fr] = Voice{};
  v[fr].inst = who, v[fr].req = (uint8_t)t, v[fr].kind = (uint8_t)kind, v[fr].on = true;
  return fr;
}
void Presets::voices_check() {                    // another request's grant brings no event
  for (Voice& x : v)
    if (x.on && !voices::Voices::on_track(x.req, x.inst)) x = Voice{};
}
bool Presets::msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (who == rows::kFromMod || n < 3 || (d[0] != 'J' && d[0] != 'F') || (d[1] != 'W' && d[1] != 'V')) return false;
  const int kind = d[0] == 'J' ? kJuno : kFm, k = voice(who, kind);
  if (k < 0) return true;
  Voice& x = v[k];
  if (d[1] == 'W') {
    if (n >= 7) x.wants = true, x.row = d[2], x.news = x.told = x.polled = false;
    return true;
  }
  if (kind == kJuno && n < 9) return true;
  x.polled = false, x.plays = true, x.pat = d[2] & 127;
  if (kind == kJuno) memcpy(x.knob, d + 3, 6);
  else if (n >= 10) memcpy(x.knob, d + 3, 7);
  for (Voice& y : v)                              // (the machine that played there before does not any more)
    if (&y != &x && y.on && y.req == x.req) y.plays = false;
  if (save.on && save.track == x.req && save.kind == kind) saved(k);
  return true;
}
bool Presets::send(const Voice& x) {              // the piece of its list that holds its row
  const Lists::List& y = lists.l[x.kind];
  const int size = x.kind == kJuno ? kJunoPiece : kFmPiece, bytes = bytes_of(x.kind);
  const int row = y.n ? (x.row < y.n ? x.row : y.n - 1) : 0, first = row / size * size;
  const int count = y.n - first < size ? y.n - first : size, body = kHead + bits(count);
  memset(piece, 0, (size_t)(body + count * bytes));
  piece[0] = (uint8_t)"JF"[x.kind], piece[1] = 'L', memcpy(piece + 2, &y.rev, 4);
  piece[6] = (uint8_t)y.n, piece[7] = (uint8_t)first, piece[8] = (uint8_t)count;
  for (int i = 0; i < count; ++i) {
    const Row& r = y.row[first + i];
    if (!r.used || !r.have) continue;
    piece[kHead + i / 8] |= (uint8_t)(1 << (i % 8));
    memcpy(piece + body + i * bytes, r.b, (size_t)bytes);
  }
  return exb_send(x.inst, EXB_EV_MSG, 0, 0, piece, body + count * bytes, 0) == 0;
}
void Presets::tell() {
  int n = 0;
  for (Voice& x : v) {
    if (x.on && x.wants && n < kPieces) x.wants = false, ++n, send(x);   // (lost: it asks again)
    if (!x.on || !x.news || x.told) continue;
    const uint8_t m[3] = {(uint8_t)"JF"[x.kind], 'U', x.hand};
    if (exb_send(x.inst, EXB_EV_MSG, 0, 0, m, sizeof m, 0) == 0) x.news = false, x.told = true;
  }
}
void Presets::poll(Voice* x, uint64_t now) {
  if (x->polled) {
    if (now - x->polled_at >= kAnswerUs) x->plays = false;
    return;
  }
  const uint8_t m[2] = {(uint8_t)"JF"[x->kind], 'Q'};
  if (exb_send(x->inst, EXB_EV_MSG, 0, 0, m, sizeof m, 0) == 0) x->polled = true, x->polled_at = now;
}
const uint8_t* Presets::factory(int patch, const char** name) { return *name = juno::kPatches[patch & 127].name, juno::kPatches[patch & 127].b; }
void Presets::ask_track(int track, uint64_t now) {
  for (Voice& x : v)
    if (x.on && x.req == track) x.plays = x.polled = false, poll(&x, now);
}
const uint8_t* Presets::patch(int kind, int pat, char name[kShown]) const {
  const Lists::List& y = lists.l[kind];
  if (kind == kJuno) {
    const char* s;
    const uint8_t* b = lists.pick(pat, &s);
    return txt::copy(name, kShown, s), b;
  }
  if (y.n && (pat < 0 || pat >= y.n || !y.row[pat].used || !y.row[pat].have)) return nullptr;
  const uint8_t* b = y.n ? y.row[pat].b : rom_voice(pat < 0 ? 0 : pat >= kRom ? kRom - 1 : pat);
  char s[kFmName];
  voice_name(b + 118, s);
  return txt::copy(name, kShown, s), b;
}
int Presets::playing(int track) const {
  for (int k = 0; k < kVoices; ++k)
    if (v[k].on && v[k].plays && v[k].req == track) return k;
  return -1;
}

// ---- the console's words, with upstream's answers
void Presets::say(uint16_t who, bool log, const char* t) {
  if (log) return exb_log(t);
  char m[2 + 160] = {'P', 'A'};
  txt::copy(m + 2, sizeof m - 2, t);
  if (who == rows::kFromMod) exb_tell(m, 2 + (int)strlen(m + 2));
  else exb_send(who, EXB_EV_MSG, 0, 0, m, 2 + (int)strlen(m + 2), 0);
}
void Presets::saved(int k) {                      // the voice said what it plays
  char t[160];
  txt::Out o(t, sizeof t);
  const Voice& x = v[k];
  save.on = false;
  if (!lists.ready() || lists.l[x.kind].locked) {
    o.raw(kWords[x.kind]).raw(": the project's list is loading: again in a moment");
  } else if (x.kind == kJuno) {
    const char* name;
    uint8_t b[kJunoBytes];
    memcpy(b, lists.pick(x.pat, &name), kJunoBytes);
    char own[kName];
    txt::copy(own, sizeof own, save.name[0] ? save.name : name);   // (the row may move)
    for (int i = 0; i < 6; ++i) b[kJunoByte[i]] = x.knob[i];
    lists.seed(kJuno);                            // (an empty list: a saved PAT keeps its preset)
    bool was = false;
    const int s = lists.put_juno(b, own, &was);
    if (s >= 0) o.raw("juno slot ").num((uint32_t)s).raw(" = voice ").num((uint32_t)save.track).raw("'s patch");
    else o.raw("juno: the list is full");
  } else if (lists.l[kFm].n) {
    o.raw("voice ").num((uint32_t)save.track).raw(" plays the project's FM list already (slot ").num(x.pat).ch(')');
  } else {
    const uint32_t r = x.pat >= kRom ? kRom - 1 : x.pat;
    lists.seed(kFm);
    o.raw("fm slot ").num(r).raw(" = ROM voice ").num(r).raw(" (the list holds the ROM's rows, PAT unchanged)");
  }
  say(save.who, save.log, t);
}
void Presets::edit(int kind, const char* a, uint16_t who, bool log, txt::Out* o, int* r) {
  const char* const what = kWords[kind];
  const char* e;
  if (!lists.ready()) return (void)o->raw(what).raw(": the project's list is loading: again in a moment");
  if (lists.l[kind].locked) return (void)o->raw(what).raw(": the project's list is not changed: ").raw(lists.l[kind].locked);
  if (txt::starts(a, "del:")) {
    const int s = number(a + 4, &e);
    const bool ok = !*e && lists.clear(kind, s);
    if (ok) o->raw(what).raw(" slot ").num((uint32_t)s).raw(" emptied");
    else signed_num(o->raw(what).raw(": no slot "), s);
  } else if (txt::starts(a, "ren:")) {
    const int s = number(a + 4, &e);
    const bool ok = *e == ':' && e[1] && lists.rename(kind, s, e + 1);
    if (ok) o->raw(what).raw(" slot ").num((uint32_t)s).raw(" renamed");
    else signed_num(o->raw(what).raw(": slot "), s).raw(" not renamed (empty, or no name)");
  } else if (txt::starts(a, "swap:")) {
    const int x = number(a + 5, &e), y = *e == ':' ? number(e + 1, &e) : -1;
    if (!*e && lists.swap(kind, x, y)) o->raw(what).raw(" slots ").num((uint32_t)x).raw(" and ").num((uint32_t)y).raw(" swapped");
    else o->raw("usage: ").raw(what).raw("=swap:<a>:<b>");
  } else if (txt::starts(a, "save:")) {
    const int t = number(a + 5, &e);
    if (t < 0 || t >= req::kTracks || (*e && *e != ':'))
      return (void)o->raw("usage: ").raw(what).raw("=save:<voice 0..11>").raw(kind == kJuno ? "[:<name>]" : "");
    if (save.on) return (void)o->raw(what).raw(": a voice is being saved: again in a moment");
    bool any = false;
    const uint64_t now = exb_now();
    for (Voice& x : v)
      if (x.on && x.req == t) poll(&x, now), any = any || x.kind == kind;
    if (!any) return (void)o->raw("voice ").num((uint32_t)t).raw(" does not play ").raw(kind == kJuno ? "JUNO" : "FM");
    save.on = true, save.log = log, save.kind = kind, save.track = t, save.who = who, save.until = now + kAnswerUs;
    txt::copy(save.name, sizeof save.name, *e ? e + 1 : "");
    *r = 2;
  } else {
    o->raw("usage: ").raw(what).raw("=ren:<slot>:<name> | ").raw(what).raw("=del:<slot> | ").raw(what).raw("=swap:<a>:<b> | ");
    o->raw(what).raw("=save:<voice>");
  }
}
void Presets::from_index(const char* a, txt::Out* o) {
  const int kind = txt::starts(a, "juno:") ? kJuno : txt::starts(a, "fm:") ? kFm : -1;
  if (kind < 0) return (void)o->raw(kUsage);
  const char* e = a + (kind == kJuno ? 5 : 3);
  const bool set = txt::starts(e, "set:");
  if (!set && !txt::starts(e, "add:")) return (void)o->raw(kUsage);
  const char* t;
  const int gen = number(e + 4, &t), f = *t == ':' ? number(t + 1, &t) : -1, r = *t == ':' ? number(t + 1, &t) : -1;
  const int to = *t == ':' ? number(t + 1, &t) : -1;
  if (*t || f < 0 || r < 0 || (set && to < 0)) return (void)o->raw("preset: needs gen, folder, row").raw(set ? " and at" : "");
  if ((uint32_t)gen != card.gen) return (void)o->raw("preset: the index changed, open the folder again");
  if (lists.l[kind].locked) return (void)o->raw(kWords[kind]).raw(": the project's list is not changed: ").raw(lists.l[kind].locked);
  bool there = false;
  const int s = add(kind, f, r, set ? to : -1, set, &there);
  if (s == kReading) return (void)o->raw("preset: reading the voice");
  record(kind, s, there, set);
  result_text(o);
}
int Presets::command(const char* c, uint16_t who, bool log, txt::Out* o) {
  int r = 1;
  if (txt::starts(c, "juno=")) edit(kJuno, c + 5, who, log, o, &r);
  else if (txt::starts(c, "fm=")) edit(kFm, c + 3, who, log, o, &r);
  else if (txt::starts(c, "preset=")) from_index(c + 7, o);
  else return 0;
  return r;
}

// ---- a row of the index into the project's list (upstream's add)
int Presets::add(int kind, int folder, int row, int to, bool force, bool* there) {
  if (!card.ready || (fetch.on && fetch.add) || !lists.ready()) return kBusy;
  const CardIndex::Item* i = card.item(folder, row);
  if (!i || card.f[folder].kind != kind || to >= kRows) return kNo;
  lists.seed(kind);
  const bool full = lists.l[kFm].n >= kRows;
  switch (i->type) {
    case CardIndex::kPatch:
    case CardIndex::kFactoryPatch: {
      const bool own = i->type == CardIndex::kPatch;
      const uint8_t* b = own ? card.bytes(*i) : juno::kPatches[i->data].b;
      const char* name = own ? card.name(*i) : juno::kPatches[i->data].name;
      if (force && to >= 0) return lists.set_juno(to, b, name), to;
      const int s = lists.put_juno(b, name, there);
      return s < 0 ? (int)kFull : s;
    }
    case CardIndex::kRomVoice: {
      const int s = lists.put_rom((int)i->data, force || full ? to : -1, there);
      return s < 0 ? (int)kFull : s;
    }
    case CardIndex::kVoice:
      if (!force && to < 0 && full && lists.used(kFm) == kRows) return kFull;
      if (fetch.on) return kBusy;                 // (a missing row's bytes, a moment)
      fetch = Fetch{};
      fetch.on = fetch.add = true, fetch.forced = force, fetch.folder = folder, fetch.voice = (int)i->data, fetch.row = row;
      fetch.at = force || full ? to : -1;
      return kReading;
    default: return kNo;
  }
}
int Presets::load(int folder, int row, txt::Out* o) {
  const int kind = card.f[folder].kind;
  const Lists::List& x = lists.l[kind];
  if (x.locked) return o->raw("the project's list is not changed: ").raw(x.locked), 1;
  bool there = false, spare = false;
  int s = add(kind, folder, row, -1, false, &there);
  if (s == kReading || s == kBusy) return s == kReading ? 0 : -1;
  if (s == kFull && kind == kJuno) {
    for (int k = x.n - 1; k >= 0 && !spare; --k)
      if (k < kFactory && x.row[k].used && !memcmp(x.row[k].b, juno::kPatches[k].b, kJunoBytes)) s = add(kind, folder, row, k, true, &there), spare = true;
  }
  record(kind, s, there, spare);
  return result_text(o), 1;
}
int Presets::load_end(txt::Out* o) { return fetch.on && fetch.add ? 0 : (result_text(o), 1); }
int Presets::list_add(int kind, int folder, int row, int to, bool* there) {
  const int s = add(kind, folder, row, to, false, there);
  if (s == kReading) return list_seq = res.seq, list_waits = true, s;
  return record(kind, s, *there, false), s;
}
bool Presets::list_added(int* slot, bool* there) {
  if (!list_waits || res.seq == list_seq) return false;
  return list_waits = false, *slot = res.slot, *there = res.there, true;
}
void Presets::record(int kind, int slot, bool there, bool forced) { res = {res.seq + 1, kind, slot, there, forced}; }
void Presets::result_text(txt::Out* o) const {
  if (!res.seq) return;
  if (res.slot >= 0) {
    const uint32_t s = (uint32_t)res.slot;
    o->raw(res.kind == kJuno ? "JUNO " : "FM ").num(s / 100).num(s / 10 % 10).num(s % 10);
    o->raw(res.there ? " IN THE LIST ALREADY" : res.forced ? " SET" : " ADDED");
  } else {
    o->raw(res.slot == kFull ? "LIST FULL" : res.slot == kBusy ? "PROJECT LOADING" : "NOT ADDED");
  }
}
void Presets::fetch_step(uint64_t now) {
  if (!fetch.on || fetch.job > 0 || now < fetch.retry_at) return;
  char p[121];
  const bool can = card.path(fetch.folder, p);
  if (can) fetch.job = exb_file_read(p, card.f[fetch.folder].offset + (uint32_t)kFmBytes * (uint32_t)fetch.voice, fetch.b, kFmBytes);
  if (fetch.job > 0) return;
  fetch.job = 0, fetch.retry_at = now + kAgainUs;   // (too many jobs)
  if (!can || ++fetch.tries == kTries) fetched(false);
}
// fetch.b has a voice, or the card did not give it. The index is still the same: it is not walked meanwhile (step)
void Presets::fetched(bool ok) {
  fetch.on = false;
  if (!fetch.add) {
    if (ok && lists.ready())
      for (int s = 0; s < lists.l[kFm].n; ++s) {
        const Row& r = lists.l[kFm].row[s];
        if (r.used && !r.have && r.voice == fetch.voice && !memcmp(r.md5, card.md5(fetch.folder), 16)) lists.found(s, fetch.b);
      }
    return;
  }
  bool there = false;
  int s = kNo;
  if (!lists.ready()) s = kBusy;
  else if (ok && !lists.l[kFm].locked) {
    s = lists.put_fm(card.md5(fetch.folder), fetch.voice, card.name(*card.item(fetch.folder, fetch.row)), fetch.b, fetch.at, &there);
    if (s < 0) s = kFull;
  }
  record(kFm, s, there, fetch.forced);
}
void Presets::missing() {                         // the next FM row without its bytes whose bank is on the card
  const Lists::List& x = lists.l[kFm];
  if (!card.ready || !lists.ready() || fetch.on) return;
  if (looked != card.gen) looked = card.gen, look = 0;
  for (; look < x.n; ++look) {
    const Row& r = x.row[look];
    if (!r.used || r.have) continue;
    const int f = card.bank_of(r.md5);
    if (f >= 0) {
      fetch = Fetch{};
      fetch.on = true, fetch.folder = f, fetch.voice = r.voice;
    }
    return (void)++look;                          // one a step; what is not on the card now waits for the next index
  }
}

// ---- the page
bool Presets::mine(const web::Msg& m) {
  char t[13];
  txt::copy(t, sizeof t, m.text, (size_t)(m.n < 12 ? m.n : 12));
  return txt::starts(t, "GET /presets") || txt::starts(t, "GET /lists");
}
void Presets::ask(web::Page* web, const web::Msg& m) {
  if (n_asks == kAsks) return (void)web->result(m, 503, "the Library is busy");
  char q[96];
  txt::copy(q, sizeof q, m.text, (size_t)m.n);
  Ask& a = asks[n_asks];
  a = {m, txt::starts(q, "GET /lists"), kJuno, -1, 0, 50};
  a.m.text = nullptr;                             // (the event's)
  const char* p = q + (a.lists ? 10 : 12);
  if (*p && *p != '?') return (void)web->result(m, 404, "not in the Library");
  while (*p) {                                    // (upstream: the first of a name counts, a number out of its range is its nearest)
    ++p;
    const char what = p[0];
    if (what && p[1] == '=') {
      const char* e = p + 2;
      const bool minus = *e == '-';
      int x = number(e + minus, &e);
      const bool is = x >= 0;
      if (minus) x = -x;
      if (what == 'k') a.kind = p[2] == 'f' && p[3] == 'm' && (!p[4] || p[4] == '&') ? kFm : kJuno;
      if (what == 'f' && is) a.folder = x < -1 ? -1 : x > kFolders ? kFolders : x;
      if (what == 'o' && is) a.first = x < 0 ? 0 : x > 100000 ? 100000 : x;
      if (what == 'n' && is) a.max = x < 1 ? 1 : x > kMaxRows ? kMaxRows : x;
    }
    while (*p && *p != '&') ++p;
  }
  ++n_asks;
  if (a.lists) {
    const uint64_t now = exb_now();
    for (Voice& x : v)
      if (x.on) poll(&x, now);                    // for the next question
  }
}
void Presets::closed(int page) {
  if (n_asks && asks[0].m.page == page) at = -1;
  int kept = 0;
  for (int i = 0; i < n_asks; ++i)
    if (asks[i].m.page != page) asks[kept++] = asks[i];
  n_asks = kept;
}
void Presets::answered(web::Page* web) {
  if (out.full) web->result(asks[0].m, 500, "too long to send");
  else web->answer(asks[0].m, text, out.n);
  at = -1, --n_asks;
  for (int i = 0; i < n_asks; ++i) asks[i] = asks[i + 1];
}
uint32_t Presets::state_of(const Ask& a) const {
  if (a.lists) return lists.l[kJuno].rev + lists.l[kFm].rev;
  return a.folder < 0 ? lists.l[a.kind].rev : card.ready ? card.gen : 0;
}
void Presets::write_lists(web::Page* web) {       // a bite: the head, then 127 places for JUNO's rows, 127 for FM's, the voices
  if (at < 0) {
    struct exb_project p;
    const bool named = exb_project(&p) == 0 && p.name[0];
    out = txt::Out(text, sizeof text);
    plain(out.raw("{\"project\":"), named ? p.name : "_default");
    out.raw(",\"card\":").raw(card.on ? "true" : "false").raw(",\"sram\":[0,0],\"pool\":[],\"npool\":0,\"juno\":{\"total\":");
    out.num((uint32_t)lists.l[kJuno].n).raw(",\"list\":[");
    at = 0;
    return;
  }
  for (int b = 0; b < kRowsBite && at < kKinds * kRows; ++b, ++at) {
    const int k = at / kRows, s = at % kRows;
    const Lists::List& x = lists.l[k];
    if (k == kFm && !s) {
      out.raw("]},\"fm\":{\"total\":").num((uint32_t)lists.rows(kFm)).raw(",\"rom\":").raw(x.n ? "false" : "true").raw(",\"list\":[");
    }
    if (s >= x.n) {
      at = (k + 1) * kRows - 1;
      continue;
    }
    const Row& r = x.row[s];
    plain(out.raw(s ? ",{\"slot\":" : "{\"slot\":").num((uint32_t)s).raw(",\"name\":"), r.used ? r.name : "");
    out.raw(",\"used\":").raw(r.used ? "true" : "false");
    if (k == kFm) out.raw(",\"found\":").raw(r.used && r.have ? "true" : "false");
    out.ch('}');
  }
  if (at < kKinds * kRows) return;
  out.raw("]},\"voices\":[");
  for (int t = 0; t < req::kTracks; ++t) {
    const int k = playing(t);
    out.raw(t ? ",{\"v\":" : "{\"v\":").num((uint32_t)t).raw(",\"m\":\"").raw(k < 0 ? "" : v[k].kind == kJuno ? "JUNO" : "FM");
    signed_num(out.raw("\",\"pat\":"), k < 0 ? -1 : v[k].pat).ch('}');
  }
  out.raw("]}");
  answered(web);
}
void Presets::write_presets(web::Page* web) {
  const Ask& a = asks[0];
  const CardIndex& c = card;
  const bool folder = a.folder >= 0, shown = !folder || (c.ready && a.folder < c.nf);
  const int kind = folder && shown ? c.f[a.folder].kind : a.kind, total = !shown ? 0 : folder ? c.f[a.folder].n : lists.rows(kind);
  const int left = total - a.first, n = left < 0 ? 0 : left < a.max ? left : a.max;
  if (at < 0) {
    out = txt::Out(text, sizeof text);
    out.raw("{\"ready\":").raw(shown ? "true" : "false").raw(",\"gen\":").num(c.gen).raw(",\"k\":\"").raw(kWords[a.kind]);
    signed_num(out.raw("\",\"f\":"), a.folder).raw(",\"o\":").num((uint32_t)a.first);
    at = 0;
    if (shown) {
      signed_num(out.raw(",\"total\":").num((uint32_t)total).raw(",\"up\":"), folder ? c.f[a.folder].up : -1).raw(",\"title\":");
      if (folder) {                               // its path, twenty characters a part
        int id[10], d = 0;
        for (int x = a.folder; x >= 0 && d < 10; x = c.f[x].up) id[d++] = x;
        char t[kTitle + 1], part[21];
        txt::Out o(t, sizeof t);
        while (d--) txt::copy(part, sizeof part, c.text + c.f[id[d]].text), o.raw(o.n ? "/" : "").raw(part);
        out.json(t);
      } else {
        out.raw(kind == kJuno ? "\"JUNO " : "\"FM ").raw(lists.built_in(kind) ? "BUILT-IN\"" : "LIST\"");
      }
      out.raw(",\"builtin\":").raw(!folder && lists.built_in(kind) ? "true" : "false").raw(",\"full\":").raw(c.full[kind] ? "true" : "false");
      out.raw(",\"rows\":[");
    }
    return;
  }
  if (shown) {
    for (int b = 0; b < kRowsBite && at < n; ++b, ++at) {
      const int r = a.first + at;
      char t[kShown];
      out.raw(at ? ",[" : "[");
      if (folder) {
        const CardIndex::Item& i = *c.item(a.folder, r);
        cut(out, c.name(i)), out.ch(',').num(i.type == CardIndex::kDir);
      } else {
        lists.row_name(kind, r, t), out.json(t).ch(',').num(lists.row_used(kind, r) ? 2 : 0);
      }
      out.ch(']');
    }
    if (at < n) return;
    out.raw("],\"kids\":[");
    for (int i = 0; i < n; ++i) {
      const CardIndex::Item* x = c.item(a.folder, a.first + i);
      signed_num(out.raw(i ? "," : ""), folder && x->type == CardIndex::kDir ? (int)x->data : -1);
    }
    out.ch(']');
  }
  out.raw(",\"counts\":[").num((uint32_t)lists.rows(kJuno)).ch(',').num((uint32_t)lists.rows(kFm));
  out.raw("],\"msg\":{\"seq\":").num(res.seq).raw(",\"text\":\"");
  result_text(&out);
  out.raw("\"}}");
  answered(web);
}

// ---- the touchscreen's page: upstream's pi/engine/preset_pi.cpp Fill and preset_index.cpp view()
void Presets::view(sidecar_preset_view_t* v, int kind, int folder, int first) const {
  const CardIndex& c = card;
  memset(v, 0, sizeof *v);
  v->kind = kind = kind ? kFm : kJuno, v->folder = folder, v->first = first, v->up = -1;
  v->count[0] = lists.rows(kJuno), v->count[1] = lists.rows(kFm);
  v->msg_seq = res.seq;
  txt::Out said(v->msg, sizeof v->msg);
  result_text(&said);
  if (first < 0 || (folder >= 0 && (!c.ready || folder >= c.nf))) return;
  v->ready = 1, v->igen = c.gen;
  if (folder < 0) {
    v->total = lists.rows(kind), v->built_in = lists.built_in(kind), v->full = c.full[kind];
    txt::Out(v->title, sizeof v->title).raw(kind == kJuno ? "JUNO " : "FM ").raw(v->built_in ? "BUILT-IN" : "LIST");
  } else {
    const CardIndex::Folder& f = c.f[folder];
    v->total = f.n, v->up = f.up, v->full = c.full[f.kind];
    int id[10], d = 0;
    for (int x = folder; x >= 0 && d < 10; x = c.f[x].up) id[d++] = x;
    char part[21];
    txt::Out o(v->title, sizeof v->title);
    while (d--) txt::copy(part, sizeof part, c.text + c.f[id[d]].text), o.raw(o.n ? "/" : "").raw(part);
  }
  for (int r = first; r < v->total && v->n < PRE_ROWS; ++r) {
    const int n = v->n++;
    v->kid[n] = -1;
    if (folder < 0) {
      static_assert(PRE_NAME == kShown, "upstream's");
      lists.row_name(kind, r, v->name[n]), v->flags[n] = lists.row_used(kind, r) ? 2 : 0;
      continue;
    }
    const CardIndex::Item& i = *c.item(folder, r);
    txt::copy(v->name[n], PRE_NAME, c.name(i));
    if (i.type == CardIndex::kDir) v->flags[n] = 1, v->kid[n] = (short)i.data;
  }
}

// ---- the rows' names for the mod and Play
int Presets::names(int k, int* row, uint8_t* m, int n, int cap) const {
  const Lists::List& x = lists.l[k];
  int s = *row;
  for (; s < x.n; ++s) {
    const Row& r = x.row[s];
    const int len = (int)strlen(r.name);
    if (!r.used) continue;
    if (n + 4 + len > cap) break;
    rows::put14(m + n, (uint32_t)s), m[n + 2] = pools::kBuiltin, m[n + 3] = (uint8_t)len;
    memcpy(m + n + 4, r.name, (size_t)len), n += 4 + len;
  }
  return *row = s < x.n ? s : -1, n;
}

// ---- the steps
bool Presets::done(const struct exb_event& e) {
  if (was.done(e) || card.done(e)) return true;
  if (fetch.job <= 0 || e.a != (uint32_t)fetch.job) return false;
  fetch.job = 0;
  return fetched(!e.b && e.n == kFmBytes), true;
}
void Presets::step(uint64_t now, web::Page* web) {
  lists.step(now);
  if (lists.importing() && was.st == old::Presets::kIdle) was.start();
  was.step(now);
  card.step(now, fetch.on || !lists.ready());
  missing();
  fetch_step(now);
  if (now - checked >= kCheckUs) checked = now, voices_check();
  if (lists.ready()) {
    const uint32_t c = lists.take_changed();
    changed |= c;
    for (Voice& x : v)
      if (x.on && c >> x.kind & 1) x.news = true, x.hand = !loading;
    loading = false;
    tell();
  } else {
    loading = true;
  }
  if (save.on && now >= save.until) {
    char t[64];
    txt::Out o(t, sizeof t);
    save.on = false;
    say(save.who, save.log, o.raw("voice ").num((uint32_t)save.track).raw(" does not play ").raw(save.kind == kJuno ? "JUNO" : "FM").b);
  }
  if (!n_asks || (at < 0 && web->busy())) return;   // (the text is the last answer's until that is sent)
  const uint32_t of = state_of(asks[0]);
  if (at < 0 || of != stamp) at = -1, stamp = of;
  if (asks[0].lists) write_lists(web);
  else write_presets(web);
}
uint32_t Presets::due(uint64_t now) const {
  uint32_t t = lists.due(now);
  const auto least = [&t](uint32_t x) { t = x < t ? x : t; };
  least(was.due(now)), least(card.due(now, fetch.on || !lists.ready()));
  if (fetch.on && fetch.job <= 0) least(fetch.retry_at > now ? (uint32_t)(fetch.retry_at - now) : 0);
  if (card.ready && lists.ready() && !fetch.on && (looked != card.gen || look < lists.l[kFm].n)) least(0);
  if (save.on) least(save.until > now ? (uint32_t)(save.until - now) : 0);
  if (n_asks) least(at < 0 ? kSendUs : 0);
  for (const Voice& x : v)
    if (x.on) least(!lists.ready() ? kCheckUs : x.wants ? 0 : x.news && !x.told ? kSendUs : kCheckUs);
  return t;
}

}  // namespace presets
