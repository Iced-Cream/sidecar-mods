// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/web_view.cpp - what the web page's Seq page reads (../../web/README.md, "The channel"), the touchscreen's SEQ view
// (touch.cpp) as JSON:
//   topic "seq"      upstream's pi/engine/seqview_json.h: the shown track, as it changes, each 250 ms at most
//   topic "seqpos"   the play head, the transport, the pattern and the tempo, every page's header too: each 50 ms, as it changes
//   the status       "seqx" and "poly" as upstream's core/seq/seq.cpp seqx_json and poly_json, of the shown track only: the page
//                    reads no other, and all of them are more than a step should write
// All of it only while a page is open, in the sequencer's steps with time left, some notes or steps of a track at a time.
#include <string.h>

#include "play.h"
#include "web_json.h"
#include "web_view.h"

namespace core {
namespace web_view {
namespace {
enum { kSeq, kSeqPos, kTopicCount };
const char* const kTopics[kTopicCount] = {"seq", "seqpos"};
constexpr uint32_t kSeqMs = 250, kPosMs = 50, kPosLeastMs = 33, kSeqLeastMs = 50;
constexpr uint32_t kPieceUs = 35;                // no piece begun after this of the step
constexpr uint32_t kLateMs = 20;                 // but one that has waited this long is made all the same
constexpr int kBite = 8;                         // notes or steps of a piece

web::Page* page;
web::Topics<kTopicCount> topics;
enum Text : uint8_t { kNone, kView, kExtras } making;
char text[40 * 1024];                            // a track with 1024 notes, and its 128 steps
int len, at, part;
bool first;
uint32_t told_seq, told_extras, told_off;        // the view each was last made from (touch::seq_view), 0 none; seqx's "off"
uint32_t seq_ms, pos_ms, late_ms;
char pos[2][96];
int pos_side, pos_len;

// A piece of the view: false: there is more
bool view_piece(const sidecar_seq_view_t& v, web::Json& o) {
  if (!v.valid) return o.s("{\"valid\":false}"), true;
  if (part == 0) {
    o.s("{\"valid\":true,\"track\":").i(v.track).s(",\"tracks\":").list(v.tracks, SEQED_TRACKS).s(",\"pattern\":").i(v.pattern);
    o.s(",\"project\":").str(v.project).s(",\"machine\":").str(v.machine).s(",\"length\":").i(v.length).s(",\"pages\":").i(v.npages);
    o.s(",\"defaults\":{\"note\":").i(v.dnote).s(",\"vel\":").i(v.dvel).s(",\"len\":").i(v.dlen).s("},\"transport\":").i(v.transport);
    o.s(",\"bpm10\":").i(v.bpm10).s(",\"undo\":").i(v.undo).s(",\"redo\":").i(v.redo).s(",\"gen\":").i((int)(v.gen & 0x7FFFFFFF)).s(",\"chords\":[");
    for (int c = 0; c < SEQED_CHORDS; ++c) o.s(c ? "," : "").str(v.chord[c]);
    o.s("],\"swing\":").i(v.swing).s(",\"poly\":{\"voices\":").i(v.poly_voices).s(",\"alloc\":").i(v.poly_alloc);
    o.s(",\"unison\":").i(v.poly_unison).s(",\"info\":").str(v.poly_info).s("},\"speed\":").i(v.speed).s(",\"dir\":").i(v.dir);
    o.s(",\"key\":").i(v.key).s(",\"scale\":").i(v.scale).s(",\"qnt\":").i(v.qnt).s(",\"rnd\":[").i(v.rnd_mode).s(",").i(v.rnd_oct);
    o.s(",").i(v.rnd_wght).s("],\"seed\":").i(v.seed).s(",\"seedFixed\":").flag(v.seed_fixed).s(",\"editPage\":").i(v.edit_page);
    o.s(",\"noteEdit\":{\"on\":").flag(v.ne_on).s(",\"step\":").i(v.ne_step).s(",\"pitch\":").i(v.ne_pitch).s(",\"sel\":").i(v.ne_sel).s("},\"notes\":[");
    return part = 1, at = 0, false;
  }
  if (part == 1) {
    const int n = v.n < 0 ? 0 : v.n > SEQED_NOTES ? SEQED_NOTES : v.n;
    for (int k = 0; k < kBite && at < n; ++k, ++at) {
      const sidecar_seq_note_t& q = v.note[at];
      o.s(at ? ",[" : "[").i(q.step).s(",").i(q.micro).s(",").i(q.pitch).s(",").i(q.vel).s(",").i(q.len).s(",").i(q.flags).s("]");
    }
    if (at == n) o.s("],\"steps\":["), part = 2, at = 0, first = true;
    return false;
  }
  const int n = v.length < 0 ? 0 : v.length > SEQED_STEPS ? SEQED_STEPS : v.length;
  for (int k = 0; k < kBite && at < n; ++k, ++at) {
    const int s = at;
    if (!v.locks[s] && !v.cond[s] && !v.xstep[s] && !v.rt_cnt[s] && !v.rt_mode[s] && !v.fx_cmd[s] && !v.fx_val[s] && !v.lcond[s] && !v.arpl[s]) continue;
    o.s(first ? "[" : ",[").i(s).s(",").i(v.locks[s]).s(",").i(v.cond[s]).s(",").i(v.xstep[s]).s(",").i(v.rt_cnt[s]).s(",").i(v.rt_mode[s]);
    o.s(",").i(v.fx_cmd[s]).s(",").i(v.fx_val[s]).s(",").i(v.lcond[s]).s(",").i(v.arpl[s]).s("]"), first = false;
  }
  return at == n ? (o.s("]}"), true) : false;
}
bool extras_piece(const sidecar_seq_view_t& v, web::Json& o) {
  const seq::Pattern& p = seq::edit_pattern();
  const int r = v.valid ? v.track : -1;
  const seq::Track* t = r >= 0 ? seq::track_of(p, r) : nullptr;
  if (part == 0) {
    o.s("{\"poly\":[");
    if (r >= 0) {
      const seq::PolyCfg c = seq::poly_of(r);
      o.s("{\"t\":").i(r + 1).s(",\"v\":").i(c.voices).s(",\"a\":").i(c.alloc).s(",\"u\":").i(c.unison).s(",\"d\":").i(c.detune).s(",\"s\":").i(c.spread);
      o.s(",\"g\":").i(c.group).s(",\"o\":").i(c.oct).s(",\"cr\":").i(c.chord).s(",\"own\":").i(t && !seq::poly_default(t->poly)).s(",\"info\":").str(v.poly_info).s("}");
    }
    o.s("],\"seqx\":{\"key\":").i(p.key).s(",\"scale\":").i(p.scale).s(",\"qnt\":").i(p.qnt).s(",\"seed\":").i(p.seed).s(",\"fixed\":").i(p.seed_fixed).s(",\"t\":[");
    if (!t) return o.s("]}}"), true;
    o.s("{\"t\":").i(r + 1).s(",\"spd\":").i(t->speed).s(",\"dir\":").i(t->dir).s(",\"rnd\":[").i(t->rnd_mode).s(",").i(t->rnd_low).s(",").i(t->rnd_oct).s(",").i(t->rnd_wght);
    o.s("],\"smod\":[").i(t->smod_src).s(",").i(t->smod_range).s(",").i(t->smod_quant).s(",").i(t->smod_aff).s("],\"off\":").i(seq::seed_offset(r)).s(",\"x\":[");
    return part = 1, at = 0, first = true, false;
  }
  if (!t) return o.cut = true;                   // (gone meanwhile: the view is another, and this is made again)
  const auto fx = [&](const auto& x) { o.s("[").i(x.cmd).s(",").i(x.cmd == seq::kFxOct || x.cmd == seq::kFxTrs ? (int8_t)x.val : x.val).s("]"); };
  for (int k = 0; k < kBite && at < seq::kMaxSteps; ++k, ++at) {
    const seq::Step& s = t->step[at];
    bool lc = false;
    for (int l = 0; l < s.nl; ++l) lc |= s.lock[l].cond != 0;
    if (!seq::rt_on(s.rt) && !s.fx[0].cmd && !s.fx[1].cmd && !(s.xf & seq::kXfRnd) && !lc && !s.slide) continue;
    const seq::Rtrg& x = s.rt;
    o.s(first ? "" : ",").s("{\"s\":").i(at + 1).s(",\"rt\":[").i(x.cnt).s(",").i(x.rate).s(",").i(x.vcrv).s(",").i(x.pcrv).s(",").i(x.mode).s(",").i(x.oct).s(",").i(x.gate);
    o.s("],\"fx\":["), fx(s.fx[0]), o.s(","), fx(s.fx[1]), o.s("],\"r\":").i(s.xf & seq::kXfRnd ? 1 : 0).s(",\"lc\":["), first = false;
    bool f = true;
    for (int l = 0; l < s.nl; ++l)
      if (s.lock[l].cond) o.s(f ? "[" : ",[").i(s.lock[l].param + 1).s(",").i(s.lock[l].cond).s("]"), f = false;
    o.s("],\"sl\":["), f = true;
    for (int l = 0; l < s.nl; ++l)
      if (seq::lock_slides(s, s.lock[l].param)) o.s(f ? "" : ",").i(s.lock[l].param + 1), f = false;
    o.s("]}");
  }
  return at == seq::kMaxSteps ? (o.s("]}]}}"), true) : false;
}

void head(const sidecar_seq_view_t& v, uint32_t ms) {
  const uint32_t every = topics.every(kSeqPos, kPosLeastMs, kPosMs);
  if (!every || page->busy() || (ms - pos_ms < every && !topics.due(kSeqPos))) return;
  const bool on = v.valid != 0;
  const double x = on && v.track >= 0 ? seq::play_pos(v.track) : -1;
  web::Json o(pos[pos_side ^ 1], sizeof pos[0]);
  o.s("{\"pos\":").i(x >= 0 ? (int)(x * 1000) : -1).s(",\"track\":").i(on ? v.track : -1).s(",\"transport\":").i(v.transport);
  o.s(",\"pattern\":").i(on ? v.pattern : -1).s(",\"bpm10\":").i(v.bpm10).s("}");
  if (topics.push(*page, kSeqPos, o.b, o.n, o.n != pos_len || memcmp(pos[0], pos[1], (size_t)o.n) != 0)) pos_side ^= 1, pos_len = o.n, pos_ms = ms;
}
}  // namespace

void begin(web::Page* p) {
  page = p, topics.init(kTopics), making = kNone, told_seq = told_extras = told_off = 0, pos_len = 0;
}
void event(const exb_event& e) { topics.event(e); }
bool take(const web::Msg& m) { return topics.take(m); }

void step(uint32_t ms, bool (*time_left)(uint32_t us)) {
  const bool open = topics.any();
  touch::web_wants(open);
  if (topics.opened()) told_extras = 0;
  if (!open) return void(making = kNone);
  uint32_t gen;
  const sidecar_seq_view_t& v = touch::seq_view(&gen);
  if (!gen) return;                              // (not made yet)
  head(v, ms);
  if (making != kNone && (making == kView ? told_seq : told_extras) != gen) making = kNone;   // another meanwhile: from its start
  if (making == kNone && !page->busy()) {
    const uint32_t every = topics.every(kSeq, kSeqLeastMs, kSeqMs), off = v.valid && v.track >= 0 ? (uint32_t)seq::seed_offset(v.track) : 0;
    if (every && (topics.due(kSeq) || (told_seq != gen && ms - seq_ms >= every))) making = kView, told_seq = gen, seq_ms = ms;
    else if (told_extras != gen || told_off != off) making = kExtras, told_extras = gen, told_off = off;
    len = at = part = 0, late_ms = ms;
  }
  if (making == kNone || page->busy()) return;
  for (bool late = ms - late_ms >= kLateMs; late || time_left(kPieceUs); late = false) {
    late_ms = ms;
    web::Json o(text + len, (int)sizeof text - len);
    const bool whole = making == kView ? view_piece(v, o) : extras_piece(v, o);
    len += o.n;
    if (!whole && !o.cut) continue;
    if (!o.cut && making == kView) topics.push(*page, kSeq, text, len, true);
    if (!o.cut && making == kExtras) page->push(0, "status", text, len);
    return void(making = kNone);
  }
}
uint32_t wake_us(uint32_t ms) {
  if (!topics.any()) return 0;
  uint32_t gen;
  const sidecar_seq_view_t& v = touch::seq_view(&gen);
  if (making != kNone || gen != told_extras || topics.due(kSeq)) return 1000;
  const uint32_t every = topics.every(kSeq, kSeqLeastMs, kSeqMs), head = topics.every(kSeqPos, kPosLeastMs, kPosMs);
  const auto left = [&](uint32_t since, uint32_t e) { return ms - since >= e ? 1000 : (e - (ms - since)) * 1000; };
  if (head && (v.transport == seq::kPlay || topics.due(kSeqPos))) return left(pos_ms, head);
  return every && told_seq != gen ? left(seq_ms, every) : 0;
}
}  // namespace web_view
}  // namespace core
