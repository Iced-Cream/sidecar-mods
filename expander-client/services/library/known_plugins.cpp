// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/known_plugins.cpp - see known_plugins.h.
#include "known_plugins.h"

#include "old_text.h"

namespace user {
namespace {
constexpr char kFolder[] = "shared/plugins", kHead[] = "#sidecar plugin ";
constexpr uint64_t kAgainUs = 50000;
constexpr int kTries = 40;

void hex(txt::Out* o, const uint8_t* d, int n) {
  for (int i = 0; i < n; ++i) o->ch("0123456789abcdef"[d[i] >> 4]).ch("0123456789abcdef"[d[i] & 15]);
}
void note_name(txt::Out* o, const uint8_t* sha) { hex(&o->raw(kFolder).ch('/'), sha, 16), o->raw(".txt"); }
bool field(const char** p, char* out, int cap) {   // up to a tab or the end, printable and not empty
  int n = 0;
  for (; **p && **p != '\t'; ++*p) {
    if (n >= cap - 1 || **p < 0x20 || **p > 0x7E) return false;
    out[n++] = **p;
  }
  out[n] = 0;
  return n > 0;
}
bool tab(const char** p) { return **p == '\t' && (++*p, true); }
}  // namespace

bool version_of(const char** p, uint32_t* v) {
  uint32_t x = 0;
  for (int k = 0; k < 3; ++k) {
    uint32_t part;
    const char* s = *p;
    if (!old::number(p, 255, &part) || *p - s > 3 || (k < 2 && *(*p)++ != '.')) return false;
    x = x << 8 | part;
  }
  return *v = x, true;
}
void version_text(txt::Out* o, uint32_t v) { o->num(v >> 16).ch('.').num(v >> 8 & 255).ch('.').num(v & 255); }

bool plugin_of(const char* s, Plugin* p) {
  char kind[8], sha[65];
  uint32_t exb;
  memset(p, 0, sizeof *p);
  if (!field(&s, p->id, kId) || !rmp_id_ok(p->id) || !tab(&s) || !version_of(&s, &p->version) || !tab(&s) || !version_of(&s, &p->compat)) return false;
  if (!tab(&s) || !field(&s, kind, sizeof kind) || !tab(&s) || !field(&s, sha, sizeof sha) || strlen(sha) != 64 || !old::hex32(sha, p->sha)) return false;
  if (!tab(&s) || !old::number(&s, 65535, &exb) || !tab(&s) || !old::number(&s, 1u << 30, &p->size)) return false;
  if (!tab(&s) || !field(&s, p->label, kLabel) || !tab(&s) || !field(&s, p->name, kName) || *s) return false;
  p->exb = (uint16_t)exb, p->effect = txt::same(kind, "effect");
  return (p->effect || txt::same(kind, "machine")) && p->compat <= p->version;
}
void plugin_text(txt::Out* o, const Plugin& p) {
  version_text(&o->raw(p.id).ch('\t'), p.version), version_text(&o->ch('\t'), p.compat);
  hex(&o->raw(p.effect ? "\teffect\t" : "\tmachine\t"), p.sha, 32);
  o->ch('\t').num(p.exb).ch('\t').num(p.size).ch('\t').raw(p.label).ch('\t').raw(p.name);
}

void Known::init() { memset(static_cast<void*>(this), 0, sizeof *this); }
void Known::changed() {
  ++gen;
  for (int i = 0; i < n; ++i) {
    p[i].older = false;
    for (int k = 0; k < n; ++k) p[i].older |= p[k].version > p[i].version && p[k].effect == p[i].effect && txt::same(p[k].id, p[i].id);
  }
}
int Known::newest(const char* id, bool effect) const {
  for (int i = 0; i < n; ++i)
    if (!p[i].older && p[i].effect == effect && txt::same(p[i].id, id)) return i;
  return -1;
}
int Known::find(const char* id, uint32_t version, bool effect) const {
  for (int i = 0; i < n; ++i)
    if (p[i].version == version && p[i].effect == effect && txt::same(p[i].id, id)) return i;
  const int k = newest(id, effect);
  return k >= 0 && version >= p[k].compat && version <= p[k].version ? k : -1;
}
int Known::add(const Plugin& x) {
  int at = -1;
  for (int i = 0; i < n && at < 0; ++i)
    if (!memcmp(p[i].sha, x.sha, 32) || (p[i].version == x.version && p[i].effect == x.effect && txt::same(p[i].id, x.id))) at = i;
  const bool same = at >= 0 && !memcmp(p[at].sha, x.sha, 32);
  if (at < 0) {
    if (n == kKnown) return -1;
    at = n++;
  } else if (!same && !remove(p[at].sha)) {
    return -1;
  } else if (!same) {
    at = n++;
  }
  for (int i = 0; i < n_gone; ++i)                  // (removed and back before its note went)
    if (!memcmp(gone[i], x.sha, 16)) memcpy(gone[i], gone[--n_gone], 32), --i;
  p[at] = x, p[at].put = true;
  return changed(), same ? 1 : 0;
}
bool Known::remove(const uint8_t* sha) {
  for (int i = 0; i < n; ++i) {
    if (memcmp(p[i].sha, sha, 32)) continue;
    if (n_gone == 8) return false;
    memcpy(gone[n_gone++], sha, 32), p[i] = p[--n];
    if (st == kWrite) at = -1;                      // (whose note is being written is another's place now: written again)
    return changed(), true;
  }
  return false;
}

// ---- the notes, a job at a time: what is to go or to be written first, then the folder
bool Known::ran(int h, int s, uint64_t now) {
  if (h > 0) return job = h, st = (uint8_t)s, true;
  retry_at = now + kAgainUs;                        // (too many jobs)
  return false;
}
bool Known::done(const struct exb_event& e) {
  if (job <= 0 || e.a != (uint32_t)job) return false;
  job = 0, code = (int)e.b, len = (int)e.n;
  return true;
}
void Known::taken() {                               // a note that was read
  if (n_work == kKnown) return (void)(full = true);
  note[len] = 0;
  char* end = strchr(note, '\n');
  if (code || !end || !txt::starts(note, kHead) || old::header((*end = 0, note), "plugin")) return;
  char *line = end + 1, *stop = strchr(line, '\n');
  if (stop) *stop = 0;
  Plugin x;
  if (!plugin_of(line, &x)) return;
  for (int i = 0; i < n_gone; ++i)
    if (!memcmp(gone[i], x.sha, 32)) return;
  for (int i = 0; i < n_work; ++i)
    if (!memcmp(work[i].sha, x.sha, 32)) return;
  work[n_work++] = x;
}
void Known::over() {                                // the folder was read
  for (int i = 0; i < n; ++i) {
    if (!p[i].put) continue;                        // (added meanwhile)
    int k = 0;
    while (k < n_work && memcmp(work[k].sha, p[i].sha, 32)) ++k;
    if (k == n_work && n_work == kKnown) full = true;
    else work[k] = p[i], n_work += k == n_work;
  }
  memcpy(p, work, sizeof(Plugin) * (size_t)n_work), n = n_work;
  st = kIdle, read = true, changed();
  if (full) exb_log("um: more than 64 plugins are installed: the rest is not listed");
}
void Known::step(uint64_t now) {
  if (job > 0 || now < retry_at) return;
  if (st == kWrite || st == kDelete) {
    const bool bad = code && !(st == kDelete && code == EXB_DONE_ABSENT);
    if (bad && ++tries < kTries && code == EXB_DONE_BUSY) return (void)(retry_at = now + kAgainUs, st = kIdle);
    if (bad) exb_log(st == kWrite ? "um: a plugin's note was not written: it is not known after a restart" : "um: a plugin's note could not be deleted");
    if (st == kDelete && n_gone) memmove(gone[0], gone[1], sizeof gone[0] * (size_t)--n_gone);
    else if (st == kWrite && at >= 0) p[at].put = false;
    st = kIdle, tries = 0;
  }
  if (st == kIdle) {
    char name[64];
    txt::Out o(name, sizeof name);
    if (n_gone) return note_name(&o, gone[0]), (void)ran(exb_job(EXB_JOB_DELETE, name, nullptr), kDelete, now);
    for (at = 0; at < n; ++at) {
      if (!p[at].put) continue;
      note_name(&o, p[at].sha);
      txt::Out t(note, sizeof note);
      plugin_text(&t.raw(kHead).raw("1\n"), p[at]), t.ch('\n');
      return (void)ran(exb_file_write(name, note, t.n), kWrite, now);
    }
    if (!again) return;
    if (ran(exb_file_list(kFolder, 0, page, 16), kList, now)) again = false, full = false, n_work = 0, from = 0;
    return;
  }
  if (st == kList) {
    if (code && code != EXB_DONE_ABSENT && read) return (void)(st = kIdle);   // (a card that is gone takes nothing away)
    n_page = code ? 0 : len, at = -1, st = kRead;
  } else if (at >= 0) {
    taken();
  }
  while (++at < n_page)
    if (!page[at].dir && txt::ends_nocase(page[at].name, ".txt") && strlen(page[at].name) == 36) {
      char name[64];
      txt::Out o(name, sizeof name);
      if (!ran(exb_file_read(o.raw(kFolder).ch('/').raw(page[at].name).b, 0, note, kNote), kRead, now)) --at, code = -1, len = 0;
      return;
    }
  if (n_page < 16) return over();
  if (ran(exb_file_list(kFolder, page[n_page - 1].at + 1, page, 16), kList, now)) return;
  at = n_page - 1, code = -1, len = 0;              // (again: past the last one)
}
uint32_t Known::due(uint64_t now) const {
  if (job > 0) return ~0u;
  bool work_now = st != kIdle || again || n_gone;
  for (int i = 0; i < n && !work_now; ++i) work_now = p[i].put;
  return !work_now ? ~0u : now < retry_at ? (uint32_t)(retry_at - now) : 0;
}

}  // namespace user
