// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/user_slots.cpp - see user_slots.h. A record: 'U', 'M' or 'F', its version, the oldest version that may read
// it, then a slot each: the plugin's id and version (little endian), for a machine its note (source, flags, fingerprint, the
// wanted id and version, name), and 0, or 1 and the .exb it was (its plugin's id, sha256, version, the plugin's version and
// compatible_from, label, name). A text is its length and its bytes.
#include "user_slots.h"

#include "../../upstream/teensy/libraries/RytmPlugins/src/rmp_proto.h"
#include "row_slots.h"

namespace user {
namespace {
constexpr uint8_t kVersion = 1;
constexpr int kKey[2] = {0x160, 0x161}, kMaxFails = 3, kRowsBite = 8;
constexpr uint64_t kRetryUs = 1000000, kTellUs = 20000, kFreshUs = 1500000;   // (upstream's kFreshWaitMs)
const char* const kNewer = "made by a newer Sidecar";
const char* const kDamaged = "it cannot be read";
const char* const kOldBad = "0.5.3's file cannot be read";

struct Writer {
  uint8_t* d;
  int n = 0;
  void byte(uint32_t v) { d[n++] = (uint8_t)v; }
  void num(uint32_t v, int bytes) { for (; bytes--; v >>= 8) byte(v); }
  void text(const char* s) { const int k = (int)strlen(s); byte((uint32_t)k), memcpy(d + n, s, (size_t)k), n += k; }
  void raw(const uint8_t* s, int k) { memcpy(d + n, s, (size_t)k), n += k; }
};
struct Reader {
  const uint8_t* d;
  int left;
  bool bad = false;
  uint32_t num(int bytes) {
    if (left < bytes) return bad = true, left = 0, 0;
    uint32_t v = 0;
    for (int i = 0; i < bytes; ++i) v |= (uint32_t)d[i] << 8 * i;
    return d += bytes, left -= bytes, v;
  }
  void raw(void* to, int k) {
    if (left < k) return (void)(bad = true, left = 0);
    memcpy(to, d, (size_t)k), d += k, left -= k;
  }
  void text(char* to, int cap) {
    const int k = (int)num(1);
    if (k >= cap) return (void)(bad = true);
    raw(to, k), to[bad ? 0 : k] = 0;
  }
};
void set_entry(rmp_slot_entry* e, const char* id, uint32_t version) {
  memset(e, 0, sizeof *e);
  txt::copy(e->id, sizeof e->id, id), e->version = id[0] ? version : 0;
}
int digit_of(char c, int most) { return c >= '1' && c < '1' + most ? c - '1' : -1; }
void tail(char out[kName], const char* id) {       // what to call a plugin that only its id tells of
  const char* dot = txt::last(id, '.');
  txt::copy(out, kName, dot && dot[1] ? dot + 1 : id);
}
}  // namespace

uint16_t fx_tag(const char* s) {
  uint32_t h = 2166136261u;
  for (; *s; ++s) h = (h ^ (uint8_t)*s) * 16777619u;
  const uint16_t t = (uint16_t)((h ^ h >> 14 ^ h >> 28) & 0x3FFF);
  return t ? t : 1;
}

void Slots::init(const int* adopt_job) {
  memset(static_cast<void*>(this), 0, sizeof *this);
  out = txt::Out(text, sizeof text);
  known.init();
  was.init(adopt_job);
  at = -1;
}
void Slots::reload() {
  if (ready()) before = map, memcpy(fx_before, fx, sizeof fx), memcpy(kept_before, kept, sizeof kept);
  was.stop();
  load = kMachines, wait = fresh = fresh_fx = false;
  pr_have = false, pr_waits = pr_held, pr_held = false;
  memset(tag, 0, sizeof tag), tag_waits = 0;
}
void Slots::lock(int h, const char* why) {
  if (h) memset(fx, 0, sizeof fx);
  else memset(&map, 0, sizeof map), memset(&notes, 0, sizeof notes);
  memset(kept + (h ? kU : 0), 0, sizeof kept[0] * (size_t)(h ? kFx : kU));
  locked[h] = why, own[h] = true, dirty &= (uint8_t)~(1 << h);
  char t[159];
  txt::Out o(t, sizeof t);
  exb_log(o.raw("um: the project's user ").raw(h ? "effects" : "machines").raw(" are not used and what is kept is not changed: ").raw(why).b);
}
bool Slots::import(const char* key) {
  if (!ready() || !old::is_key(key) || (own[0] && own[1])) return false;
  load = kImport, was.start(key);
  return true;
}
bool Slots::holds(int h) const {
  bool any = own[h];
  for (int s = h ? kU : 0; s < (h ? kAll : kU); ++s) any |= entry(s).id[0] != 0;
  return any && !locked[h];
}

// ---- the records
void Slots::read(int h, const uint8_t* d, int n) {
  if (n < 4 || d[0] != 'U' || d[1] != "MF"[h]) return lock(h, kDamaged);
  if (d[3] > kVersion) return lock(h, kNewer);
  Reader r{d + 4, n - 4};
  for (int s = h ? kU : 0; s < (h ? kAll : kU); ++s) {
    char id[kId] = "";
    r.text(id, kId);
    set_entry(h ? &fx[s - kU] : &map.slot[s], id, r.num(4));
    if (id[0] && !rmp_id_ok(id)) r.bad = true;
    if (!h) {
      rmp_slot_note& x = notes.slot[s];
      x.src = (uint8_t)r.num(1), x.flags = (uint8_t)r.num(1), x.fp = (uint16_t)r.num(2);
      r.text(x.id, sizeof x.id), x.version = r.num(4), r.text(x.name, sizeof x.name);
    }
    Kept& k = kept[s];
    k.has = r.num(1) != 0;
    if (!k.has) continue;
    r.text(k.id, kId), r.raw(k.sha, 32), k.exb = (uint16_t)r.num(2), k.version = r.num(4), k.compat = r.num(4);
    r.text(k.label, kLabel), r.text(k.name, kName);
  }
  if (r.bad) return lock(h, kDamaged);
  own[h] = true;
  if (!h) rmp_resolve_open(&map, &notes, true, true);
}
int Slots::write(int h) {
  Writer w{rec};
  w.byte('U'), w.byte((uint8_t)"MF"[h]), w.byte(kVersion), w.byte(kVersion);
  for (int s = h ? kU : 0; s < (h ? kAll : kU); ++s) {
    w.text(entry(s).id), w.num(entry(s).version, 4);
    if (!h) {
      const rmp_slot_note& x = notes.slot[s];
      w.byte(x.src), w.byte(x.flags), w.num(x.fp, 2), w.text(x.id), w.num(x.version, 4), w.text(x.name);
    }
    const Kept& k = kept[s];
    w.byte(k.has);
    if (k.has) w.text(k.id), w.raw(k.sha, 32), w.num(k.exb, 2), w.num(k.version, 4), w.num(k.compat, 4), w.text(k.label), w.text(k.name);
  }
  static_assert(4 + kU * (3 * kId + 3 * kName + kLabel + 64) <= sizeof rec, "the machines fit");
  return w.n;
}

// ---- 0.5.3's files
bool Slots::take_map(const char* t, int n, const char* inf, int k) {
  rmp_slot_map m;
  if (n > 0 && !rmp_slots_parse(t, (uint32_t)n, &m)) return false;
  if (n <= 0) memset(&m, 0, sizeof m);
  const bool noted = k > 0 && rmp_notes_parse(inf, (uint32_t)k, &notes);
  map = m, rmp_resolve_open(&map, &notes, true, noted);
  memset(kept, 0, sizeof kept[0] * kU);
  return touch(0), true;
}
// Four lines, "<kit's tag> <name> TAB <id> <a.b.c>"; a line without a tab holds no effect
bool Slots::parse_fx(const char* t, int n, rmp_slot_entry e[kFx], char names[kFx][kName]) {
  memset(e, 0, sizeof(rmp_slot_entry) * kFx), memset(names, 0, kFx * kName);
  for (int u = 0, i = 0; u < kFx && i < n; ++u, ++i) {
    char ln[64], one[80] = "U1 ";
    int k = 0;
    for (; i < n && t[i] != '\n'; ++i)
      if (t[i] != '\r' && k < (int)sizeof ln - 1) ln[k++] = t[i];
    ln[k] = 0;
    const char* tab = txt::last(ln, '\t');
    if (!tab) continue;
    txt::copy(one + 3, sizeof one - 3, tab + 1);
    rmp_slot_map m;
    if (!rmp_slots_parse(one, (uint32_t)strlen(one), &m)) return false;
    e[u] = m.slot[0];
    if (tab - ln > 5) txt::copy(names[u], kName, ln + 5, (size_t)(tab - ln - 5));
  }
  return true;
}
bool Slots::take_fx(const char* t, int n) {
  rmp_slot_entry e[kFx];
  char names[kFx][kName];
  if (!parse_fx(t, n, e, names)) return false;
  memcpy(fx, e, sizeof fx), memset(kept + kU, 0, sizeof kept[0] * kFx);
  return touch(1), true;
}
int Slots::fx_text(char* b, int cap) const {
  txt::Out o(b, cap);
  for (int u = 0; u < kFx; ++u) {
    if (fx[u].id[0]) {
      char nm[kName];
      const int k = plugin_for(kU + u);
      if (k >= 0) txt::copy(nm, kName, known.p[k].name);
      else if (kept[kU + u].has) txt::copy(nm, kName, kept[kU + u].name);
      else tail(nm, fx[u].id);
      const uint16_t tg = fx_tag(nm);
      for (int i = 12; i >= 0; i -= 4) o.ch("0123456789abcdef"[tg >> i & 15]);
      version_text(&o.ch(' ').raw(nm).ch('\t').raw(fx[u].id).ch(' '), fx[u].version);
    }
    o.ch('\n');
  }
  return o.n;
}
void Slots::imported() {
  load = kReadIn;
  if (!own[0]) {
    if (was.n[was.kMap] == -2 || (was.n[was.kMap] >= 0 && !take_map(was.text[was.kMap], was.n[was.kMap], was.text[was.kInf], was.n[was.kInf]))) {
      lock(0, kOldBad);
    } else if (was.n[was.kMap] < 0) {
      const bool noted = was.n[was.kInf] > 0 && rmp_notes_parse(was.text[was.kInf], (uint32_t)was.n[was.kInf], &notes);
      fresh = rmp_resolve_open(&map, &notes, false, noted) && !was.several;
    } else {
      char t[80];
      txt::Out o(t, sizeof t);
      exb_log(o.raw("um: the user machines are taken over from 0.5.3 (").raw(was.key).ch(')').b);
    }
  }
  if (!own[1]) {
    if (was.n[was.kFx] == -2 || (was.n[was.kFx] >= 0 && !take_fx(was.text[was.kFx], was.n[was.kFx]))) lock(1, kOldBad);
    else if (was.n[was.kFx] < 0 && !was.several) {   // the effects that play stay, and are the project's a moment later
      memcpy(fx, fx_before, sizeof fx), memcpy(kept + kU, kept_before + kU, sizeof kept[0] * kFx), fresh_fx = true;
    }
  }
  was.over = false;
  fresh_at = exb_now() + kFreshUs;
}

// ---- which plugin: upstream's rules
int Slots::refs(rmp_pkg_ref* r) const {
  int n = 0;
  for (int i = 0; i < known.n; ++i)
    if (!known.p[i].older && !known.p[i].effect) r[n++] = rmp_pkg_ref{known.p[i].id, known.p[i].version, rmp_plugin_fp(known.p[i].id), known.p[i].name};
  return n;
}
void Slots::resolved(uint32_t slots) {
  if (!slots) return;
  for (int s = 0; s < kU; ++s) {
    if (!(slots >> s & 1)) continue;
    char t[120];
    txt::Out o(t, sizeof t);
    o.ch('U').num((uint32_t)s + 1).raw(" = ").raw(map.slot[s].id[0] ? map.slot[s].id : "nothing").raw(" (");
    exb_log(o.raw(notes.slot[s].flags & RMP_RF_UPDATED ? "updated from the project's sounds" : rmp_src_name(notes.slot[s].src)).ch(')').b);
  }
  if (locked[0]) stale = true;
  else touch(0);
}
void Slots::prints(uint32_t mask) {
  rmp_pkg_ref r[kKnown];
  const int n = refs(r);
  resolved(rmp_resolve_prints(&map, &notes, &pr, r, n, mask));
}
void Slots::inherit() {
  if (fresh) {
    fresh = false;
    const uint32_t c = rmp_resolve_inherit(&map, &notes, &before);
    for (int s = 0; s < kU; ++s)
      if (c >> s & 1) kept[s] = kept_before[s];
    resolved(c);
  }
  if (!fresh_fx) return;
  fresh_fx = false;
  for (const rmp_slot_entry& e : fx)
    if (e.id[0]) return touch(1);                 // (nothing taken: it stays without a record)
}
void Slots::tags() {                              // a Rytm that does not tell its sounds' fingerprints: a trig's
  rmp_pkg_ref r[kKnown];
  const int n = refs(r);
  uint32_t c = 0;
  for (int s = 0; s < kU; ++s)
    if (tag_waits >> s & 1 && !pr_have) c |= (uint32_t)rmp_resolve_tag(&map, &notes, s, tag[s], r, n) << s;
  tag_waits = 0, resolved(c);
}
void Slots::refresh() {                           // what each slot offers
  stale = false;
  for (int s = 0; s < kAll; ++s) {
    const rmp_slot_entry& e = entry(s);
    Kept& k = kept[s];
    Offer x;
    memset(&x, 0, sizeof x);
    if (k.has && !txt::same(k.id, e.id)) k.has = false;
    const int i = plugin_for(s);
    if (i >= 0) {
      const Plugin& p = known.p[i];
      if (!k.has || memcmp(k.sha, p.sha, 32) || k.version != p.version || k.compat != p.compat || k.exb != p.exb || !txt::same(k.label, p.label) || !txt::same(k.name, p.name)) {
        k.has = true, k.exb = p.exb, k.version = p.version, k.compat = p.compat;
        txt::copy(k.id, kId, p.id), memcpy(k.sha, p.sha, 32), txt::copy(k.label, kLabel, p.label), txt::copy(k.name, kName, p.name);
        const int h = s >= kU;
        if (own[h] && !locked[h]) dirty |= (uint8_t)(1 << h), fails[h] = 0;
      }
    }
    if (e.id[0]) {
      const bool good = k.has && (e.version == k.version || (e.version >= k.compat && e.version <= k.version));
      x.state = good ? kPlays : kMissing;
      if (good) memcpy(x.sha, k.sha, 32), x.exb = k.exb, txt::copy(x.label, kLabel, k.label);
      if (k.has) txt::copy(x.name, kName, k.name);
      else if (s < kU && notes.slot[s].name[0]) txt::copy(x.name, kName, notes.slot[s].name);
      else tail(x.name, e.id);
      x.tag = s < kU ? rmp_plugin_fp(e.id) : fx_tag(x.name);
    }
    if (!memcmp(&x, &offer[s], sizeof x)) continue;
    offer[s] = x, report[s] = kNoWord, owed |= (uint16_t)(1 << s);
  }
}
void Slots::removed(const uint8_t* sha) {
  for (int s = 0; s < kAll; ++s) {
    if (!kept[s].has || memcmp(kept[s].sha, sha, 32)) continue;
    kept[s].has = false, stale = true;
    if (own[s >= kU] && !locked[s >= kU]) touch(s >= kU);
  }
}

// ---- the mod's messages
bool Slots::msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (n < 2 || d[0] != 'U' || who != rows::kFromMod) return false;
  if (d[1] == 'G') {
    owed = (1 << kAll) - 1, tell_at = 0;
  } else if (d[1] == 'R' && n >= 8 && d[2] < kAll && d[3] <= kRefused) {
    if (offer[d[2]].state == kPlays && !memcmp(offer[d[2]].sha, d + 4, 4)) report[d[2]] = d[3];
  } else if (d[1] == 'P' && n >= 5 && n <= 70) {
    uint8_t m[80] = {0xF0, 0x7D, 0x52, 0x54, RMP_CMD_SLOT_PRINTS, 1};   // (as the Rytm's own message, which upstream reads)
    memcpy(m + 6, d + 2, n - 2), m[n + 4] = 0xF7;
    rmp_prints p;
    if (!rmp_parse_prints(m, (int)n + 5, &p)) return true;
    const bool coming = exb_rec_get(0, kKey[0], nullptr, 0) == -2;   // another project's records are on their way: it is that one's
    if (pr_have && !coming && rmp_prints_hash(&p) == rmp_prints_hash(&pr)) return true;
    pr = p, pr_waits = true, pr_held = coming;
  } else if (d[1] == 'T' && n >= 5 && d[2] >= 1 && d[2] <= kU) {
    const uint16_t f = (uint16_t)((d[3] & 127) << 7 | (d[4] & 127));
    if (f && f != tag[d[2] - 1]) tag[d[2] - 1] = f, tag_waits |= (uint8_t)(1 << (d[2] - 1));
  }
  return true;
}
bool Slots::tell(int s) {
  const Offer& x = offer[s];
  uint8_t m[8 + 32 + 2 + kLabel + kName] = {'U', 'S', (uint8_t)s, x.state};
  Writer w{m, 4};
  w.num(x.exb, 2), w.num(x.tag, 2), w.raw(x.sha, 32), w.text(x.label), w.text(x.name);
  return exb_tell(m, w.n) == 0;
}
uint16_t Slots::to_tell() const {                 // (what is missing is not said before the plugins were read)
  uint16_t w = ready() ? owed : 0;
  for (int s = 0; s < kAll; ++s)
    if (!known.read && offer[s].state == kMissing) w &= (uint16_t)~(1 << s);
  return w;
}

void Slots::step(uint64_t now, web::Page* web) {
  known.step(now), was.step(now);
  if (load == kMachines || load == kEffects) {
    if (wait) return write_page(web);
    const int h = load, n = exb_rec_get(0, kKey[h], rec, sizeof rec);
    if (n == -2) return wait = true, write_page(web);
    if (h) memset(fx, 0, sizeof fx);
    else memset(&map, 0, sizeof map), memset(&notes, 0, sizeof notes), memset(kept, 0, sizeof kept), dirty = 0;
    locked[h] = nullptr, own[h] = false, fails[h] = 0;
    if (n > (int)sizeof rec) lock(h, kDamaged);
    else if (n > 0) read(h, rec, n);
    if (++load == kImport && own[0] && own[1]) load = kReadIn;
    if (load == kImport) was.start(nullptr);
    if (ready()) owed = (1 << kAll) - 1, stale = true;
  } else if (load == kImport && was.over) {
    imported(), owed = (1 << kAll) - 1, stale = true;
  }
  if (ready()) {
    if (gen != known.gen) {                       // other plugins: what named one that was not there is looked at again
      gen = known.gen, stale = true;
      const uint32_t open = rmp_resolve_open_slots(&notes);
      if (pr_have && open) prints(open);
      for (int s = 0; s < kU; ++s) tag_waits |= (uint8_t)((tag[s] != 0) << s);
    }
    if (known.read && pr_waits && !pr_held) pr_waits = false, pr_have = true, prints(RMP_ALL_SLOTS), inherit();
    if (known.read && tag_waits) tags();
    if ((fresh || fresh_fx) && now >= fresh_at && !(pr_waits && !pr_held)) inherit();
    if (stale) refresh();
    if (now >= tell_at)
      for (int s = 0; s < kAll; ++s)
        if (to_tell() >> s & 1) {
          if (!tell(s)) { tell_at = now + kTellUs; break; }
          owed &= (uint16_t)~(1 << s);
        }
    for (int h = 0; h < 2 && now >= retry_at; ++h) {
      if (!(dirty >> h & 1) || fails[h] >= kMaxFails) continue;
      if (exb_rec_put(0, kKey[h], rec, write(h)) == 0) {
        dirty &= (uint8_t)~(1 << h), fails[h] = 0;
      } else {
        retry_at = now + kRetryUs;
        if (++fails[h] >= kMaxFails) exb_log("um: the project's slots have no room on the card: the last change is not kept");
      }
    }
  }
  write_page(web);
}
uint32_t Slots::due(uint64_t now) const {
  uint32_t t = known.due(now);
  const auto at_most = [&t](uint32_t x) { t = x < t ? x : t; };
  const auto until = [&](uint64_t w) { at_most(w > now ? (uint32_t)(w - now) : 0); };
  at_most(was.due(now));
  if (at >= 0) return 0;
  if (!ready()) return (load < kImport ? !wait : was.over) ? 0 : t;
  if (gen != known.gen || stale || (known.read && ((pr_waits && !pr_held) || tag_waits))) return 0;
  if (to_tell()) until(tell_at);
  if (fresh || fresh_fx) until(fresh_at);
  for (int h = 0; h < 2; ++h)
    if (dirty >> h & 1 && fails[h] < kMaxFails) until(retry_at);
  return t;
}

// ---- the console's words
void Slots::not_kept(int h, txt::Out* o) const {
  if (locked[h]) o->raw(" (until the next project load: what is kept is not changed: ").raw(locked[h]).ch(')');
}
int Slots::command(const char* c, txt::Out* o) {
  if (!txt::starts(c, "um") || (c[2] && c[2] != '=')) return 0;
  const auto no = [o](const char* w) { return o->raw(w), -1; };
  if (txt::same(c, "um=rescan")) return known.scan(), o->raw("reading the installed plugins again"), 1;
  const bool adds = txt::starts(c, "um=add:"), removes = txt::starts(c, "um=remove:");
  if (adds || removes) {
    if (!known.read) return no("the installed plugins are being read: again in a moment");
    if (removes) {
      uint8_t sha[32];
      if (strlen(c + 10) != 64 || !old::hex32(c + 10, sha)) return no("usage: um=remove:<sha256>");
      if (!known.remove(sha)) return no("no such plugin");
      return removed(sha), o->raw("removed: ").raw(c + 10), 1;
    }
    Plugin p;
    if (!plugin_of(c + 7, &p)) return no("usage: um=add:<id>, version, compatible from, machine|effect, sha256, file's version, size, label, name, a tab between");
    if (known.add(p) < 0) return no("no room for another plugin: 64 are the most");
    version_text(&o->raw(p.effect ? "effect " : "machine ").raw(p.id).ch(' '), p.version);
    return o->raw(" installed"), 1;
  }
  if (!ready()) return no("the project is being read: again in a moment");
  if (!c[2]) {
    o->num((uint32_t)known.n).raw(" plugins:");
    for (int s = 0; s < kAll; ++s) {
      if (!entry(s).id[0]) continue;
      o->raw(s < kU ? " U" : " UFX").num((uint32_t)(s < kU ? s : s - kU) + 1).ch(' ').raw(entry(s).id).ch(' ').raw(word(s));
    }
    return 1;
  }
  if (txt::same(c, "um=empty")) {
    for (int s = 0; s < kU; ++s) rmp_resolve_set(&map, &notes, s, "", 0, RMP_SRC_SAVED);
    o->raw("the project starts empty");
  } else if (txt::starts(c, "um=clear:")) {
    const int s = digit_of(c[9], kU);
    if (s < 0 || c[10]) return no("usage: um=assign:<1..5>:<id> | um=clear:<1..5>");
    rmp_resolve_set(&map, &notes, s, "", 0, RMP_SRC_SAVED);
    o->ch('U').num((uint32_t)s + 1).raw(" cleared");
  } else if (txt::starts(c, "um=assign:")) {
    const int s = digit_of(c[10], kU);
    if (s < 0 || c[11] != ':') return no("usage: um=assign:<1..5>:<id> | um=clear:<1..5>");
    const int k = known.newest(c + 12, false);
    if (k < 0) return o->raw(c + 12).raw(known.newest(c + 12, true) < 0 ? " is not installed" : " is an effect: um=fx:<1..4>:<id>"), -1;
    rmp_resolve_set(&map, &notes, s, known.p[k].id, known.p[k].version, RMP_SRC_SAVED);
    o->ch('U').num((uint32_t)s + 1).raw(" = ").raw(known.p[k].id);
  } else if (txt::starts(c, "um=put:")) {          // an entry of a list from elsewhere: um=put:<1..5>:<id|->:<a.b.c>[:<name>]
    const int s = digit_of(c[7], kU);
    const char* p = s >= 0 && c[8] == ':' ? c + 9 : "";
    const char* end = txt::find(p, ':');
    char id[kId] = "";
    uint32_t v = 0;
    bool good = end && end > p && end - p < kId;
    if (good) txt::copy(id, kId, p, (size_t)(end - p)), p = end + 1, good = version_of(&p, &v) && (!*p || *p == ':');
    const bool empty = txt::same(id, "-");
    if (!good || (!empty && !rmp_id_ok(id))) return no("usage: um=put:<1..5>:<id|->:<a.b.c>[:<name>]");
    rmp_resolve_import(&map, &notes, s, empty ? "" : id, v, 0, *p ? p + 1 : "");
    o->ch('U').num((uint32_t)s + 1);
    if (empty) o->raw(" empty");
    else o->raw(" = ").raw(id).raw(plugin_for(s) < 0 ? " (not installed: MISSING)" : "");
  } else if (txt::starts(c, "um=fx:")) {
    const int u = digit_of(c[6], kFx);
    if (u < 0 || c[7] != ':' || !c[8]) return no("usage: um=fx:<1..4>:<id|->");
    const bool none = txt::same(c + 8, "-");
    const int k = none ? -1 : known.newest(c + 8, true);
    if (!none && k < 0) return o->raw("UFX").num((uint32_t)u + 1).raw(": ").raw(c + 8).raw(known.newest(c + 8, false) < 0 ? " is not installed" : " is a machine: um=assign:<1..5>:<id>"), -1;
    set_entry(&fx[u], none ? "" : known.p[k].id, none ? 0 : known.p[k].version);
    o->raw("UFX").num((uint32_t)u + 1).raw(": ").raw(none ? "empty" : fx[u].id);
    if (locked[1]) stale = true;
    else fresh_fx = false, touch(1);
    return not_kept(1, o), 1;
  } else {
    return no("um=assign|clear|put|empty|fx|add|remove|rescan");
  }
  if (locked[0]) stale = true;
  else fresh = false, touch(0);
  return not_kept(0, o), 1;
}

// ---- the page: upstream's rows of GET /um, those that have a meaning here
const char* Slots::word(int s) const {
  if (offer[s].state == kEmpty) return "EMPTY";
  if (offer[s].state == kMissing || report[s] == kAbsent) return "MISSING";
  return report[s] == kReady ? "READY" : report[s] == kRefused ? "BAD" : "SET";
}
bool Slots::mine(const web::Msg& m) { return m.n >= 7 && !memcmp(m.text, "GET /um", 7) && (m.n == 7 || m.text[7] == '?'); }
void Slots::ask(web::Page* web, const web::Msg& m) {
  if (n_asks == kAsks) return (void)web->result(m, 503, "the Library is busy");
  asks[n_asks].m = m, asks[n_asks++].m.text = nullptr;   // (the event's)
}
void Slots::closed(int page) {
  if (n_asks && asks[0].m.page == page) at = -1;
  int k = 0;
  for (int i = 0; i < n_asks; ++i)
    if (asks[i].m.page != page) asks[k++] = asks[i];
  n_asks = k;
}
void Slots::row(const Plugin& p) {
  version_text(&out.raw("{\"t\":\"plugin\",\"id\":").json(p.id).raw(",\"ver\":\""), p.version);
  out.raw("\",\"size\":").num(p.size).raw(p.effect ? ",\"effect\":true" : "").raw(",\"name\":").json(p.name).raw(",\"slots\":[");
  bool any = false;
  for (int s = p.effect ? kU : 0; s < (p.effect ? kAll : kU); ++s)
    if (offer[s].state == kPlays && !memcmp(offer[s].sha, p.sha, 32)) out.raw(any ? "," : "").num((uint32_t)(p.effect ? s - kU : s) + 1), any = true;
  out.raw("],\"fit\":true,\"older\":").raw(p.older ? "true" : "false").raw(",\"why\":\"\",\"sha256\":\"");
  for (const uint8_t b : p.sha) out.ch("0123456789abcdef"[b >> 4]).ch("0123456789abcdef"[b & 15]);
  out.raw("\"},");
}
void Slots::slot_row(int s) {
  const rmp_slot_entry& e = entry(s);
  if (s >= kU && !e.id[0]) return;
  const auto flag = [this](const char* k, bool v) { out.raw(",\"").raw(k).raw(v ? "\":true" : "\":false"); };
  const auto ver = [this](const char* k, const char* id, uint32_t v) {
    out.raw(",\"").raw(k).raw("\":\"");
    if (id[0]) version_text(&out, v);
    out.ch('"');
  };
  out.raw(s < kU ? "{\"t\":\"slot\",\"slot\":" : "{\"t\":\"ufx\",\"ufx\":").num((uint32_t)(s < kU ? s : s - kU) + 1);
  ver("ver", e.id, e.version), ver("play_ver", offer[s].state == kPlays ? e.id : "", kept[s].version);
  out.raw(",\"id\":").json(e.id).raw(",\"state\":\"").raw(word(s)).raw("\",\"name\":").json(offer[s].name);
  flag("listed", plugin_for(s) >= 0);
  if (s < kU) {
    const rmp_slot_note& n = notes.slot[s];
    out.raw(",\"src\":").json(rmp_src_name(n.src));
    flag("updated", n.flags & RMP_RF_UPDATED), flag("collision", n.flags & RMP_RF_COLLISION);
    flag("unknown", n.flags & RMP_RF_UNKNOWN), flag("mixed", n.flags & RMP_RF_MIXED);
    out.raw(",\"want_fp\":").num(n.fp).raw(",\"want_id\":").json(n.id).raw(",\"want_name\":").json(n.name);
  }
  out.raw("},");
}
void Slots::write_page(web::Page* web) {
  if (!n_asks || (at < 0 && web->busy())) return;   // (the text is the last answer's until that is sent)
  if (at < 0) {
    if (!ready() || stale) return;                // (a page asks again when it hears nothing)
    out = txt::Out(text, sizeof text), out.ch('['), at = 0;
  }
  if (at < known.n) {
    for (int k = 0; k < kRowsBite && at < known.n; ++k) row(known.p[at++]);
    return;
  }
  at = -1;
  for (int s = 0; s < kAll; ++s) slot_row(s);
  struct exb_project p;
  out.raw("{\"t\":\"plugins\",\"n\":").num((uint32_t)known.n).raw(",\"project\":").json(exb_project(&p) ? "" : p.name);
  out.raw(",\"locked\":").json(locked[0] ? locked[0] : locked[1] ? locked[1] : "");
  out.raw(",\"scanning\":").raw(known.scanning() || !known.read ? "true" : "false").raw(",\"most\":").num(kKnown).raw(",\"ufx_slots\":4}]");
  web->answer(asks[0].m, text, out.n);
  --n_asks;
  for (int i = 0; i < n_asks; ++i) asks[i] = asks[i + 1];
}

}  // namespace user
