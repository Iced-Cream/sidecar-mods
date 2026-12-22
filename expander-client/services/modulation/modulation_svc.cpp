// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/modulation_svc.cpp - MODULATION, the control service that moves the mod's sound (port plan
// WP3.2b): the 26 LFOs, and the kit's twelve scenes with the MORPH fader between two of them. Replaces sidecar-firmware
// ace19d7 core/mod/mod.cpp (the layer: entries, bases, sums, writes), core/mod/kinds.cpp's readers and writers, and the
// glue of core/lfo.cpp and core/mod/scene.cpp (clock, kits, files); their arithmetic is in lfo.h and scene.h.
//
// What is different from upstream, and why: upstream keeps each target's base (the Rytm's knob, a p-lock) and writes
// base + offset into the voice itself, so every report has to pass through the layer. Here the runtime does that
// (exb_mod_scale, decided 2026-12-21): this service only says, once a millisecond, by which scale and offset a
// parameter is moved. The runtime puts them on each value as it arrives, a trig's own too, so a note starts on its
// modulated value and a step lock stays the base, and this service never hears of either. In parameter steps:
//
//   an LFO                     base + depth x wave                      scale 1       offset depth x wave
//   MORPH, both sides lock it  a + (b - a) x f                          scale 0       offset a + (b - a) x f
//   ... only A                 a + (base - a) x f                       scale f       offset a x (1 - f)
//   ... only B                 base + (b - base) x f                    scale 1 - f   offset b x f
//   ... a stepped parameter    one side whole, switched at half way     scale 0 or 1  offset the side's value
//   a held edit (EDIT H)       the edit, until the fader moves          scale 0       offset the edit
//   ... of LEV, PAN, WID       the knob itself, which the box sends     scale 1       offset 0
//
// The LFOs' offsets add to MORPH's. Whether a parameter is stepped is its service's own table (EXB_MOD_STEP), read with
// exb_param_info, where upstream asked its pages (ui::remote_is_list).
//
// Where a target is (target.h's ids, upstream's): a voice's V1..V8 are the members of its Rytm tracks' requests, every
// machine of them; O1..O8 (LEV, PAN, WID) are its tracks' TRACK OUT instances; T and R (the sequencer's
// and the arpeggiator's settings) are parameters of the Play service's control instance, track x 16 + 0..7 and + 8..12. The others (send FX, sends, inserts, buses, master, the Rytm's own
// parameters) are kept in a kit and move nothing until their services exist.
//
// Kept (RECORDS, Q46): the kit's item records KEY_LFO and KEY_SCENE, written in the step that changed them; a kit
// without its own starts from the project's (scope 0, the same keys), as upstream's files do. A record of a newer
// version is not read and never written over. BOX_QPERF, for the box: the QUICK PERF knob's mode.
//
// Messages, from the client mod or another service of the mod (numbers little endian, targets and values 2 bytes); an
// asker gets its answer from this instance the same way:
//   'L' 'T' i t     LFO i's target                'L' 'S' i field v   wave rate sync retrig depth (0..4), v an int8
//   'L' 'D' i k v shape   a DESIGN step           'L' 'P' i which     a DESIGN preset
//   'L' 'G' i       -> 'L' 'G' i, struct LfoSet, the wave now (int8, x 127), its phase (0..255)
//   'M' 'L' n t v   scene n locks t at v          'M' 'U' n t   'M' 'C' n   'M' 'Y' from to   unlock, clear, copy
//   'M' 'A' a b     the scenes on the fader's ends, 255 none            'M' 'S' n           the scene the page shows
//   'M' 'F' v src   the fader 0..16383, src upstream's Source           'M' 'Q' pos flags   the QUICK PERF knob
//   'M' 'K' mode    QPERF FADER                   'M' 'H' t v   a page's edit of t while MORPH plays it
//   'M' 'G'         -> 'M' 'G' a b sel fader played src mode n[12]
//   'M' 'g' n from  -> 'M' 'g' n from count, then up to 24 locks (t, v)
//   'N' channel velocity   a note of the Rytm's own tracks (0 up): the send FX's LFOs on TRIG
#include "exb_desc.h"
#include "../common/requests.h"
#include "lfo.h"
#include "scene.h"

namespace {

using namespace modsvc;
using namespace core::mod;

constexpr int kTracks = req::kTracks, kParts = 12, kVoiceParams = 16;
constexpr int kPlayReq = req::kPlay;            // the Play service: its control instance
constexpr int kEnts = 255;                      // 26 LFOs, two scenes of 64, and as many again on their way out
constexpr int kCalls = 160;                     // exb_mod_scale calls in one step; the rest goes on in the next
constexpr int KEY_LFO = 0x20, KEY_SCENE = 0x21, BOX_QPERF = 0x20;
constexpr uint8_t kLfoVersion = 1, kSceneVersion = 1;
constexpr uint8_t kNone8 = 255;
const uint8_t kTrackVoice[kTracks] = {0, 2, 7, 7, 1, 3, 5, 5, 4, 4, 6, 6};   // upstream ui/remote.cpp kTrackVoice

struct Ent {
  uint16_t t;                                   // 0 free
  bool live, morph, held, dirty;
  int16_t a, b;                                 // MORPH's sides x 128, -1 not locked
  uint16_t manual;                              // a held edit x 128
  float off;                                    // the LFOs' sum, in parameter steps
  int s, o, ss, so;                             // scale and offset as last worked out: a smooth parameter's, a stepped one's
};
struct Group { int first, count; uint32_t steps; };

struct SceneRec {                               // KEY_SCENE: this, then the scenes' locks one after another
  uint8_t version;
  int8_t a, b, sel;
  uint16_t fader;
  uint8_t n[kScenes];
};
static_assert(sizeof(SceneRec) == 18, "the record's layout");
constexpr int kLfoBytes = 4 + (int)sizeof(LfoSet) * kLfos;
constexpr int kSceneBytes = (int)sizeof(SceneRec) + kScenes * kLocks * (int)sizeof(Lock);

struct Mod {
  Lfos lfo;
  Scenes sc;
  Ent e[kEnts];
  int hi;                                       // one past the highest entry in use
  uint8_t at[kKinds << 11];                     // a target's entry + 1
  Group g[kTracks][kParts];
  int out[kTracks];                             // each track's TRACK OUT instance, -1 none
  int play;                                     // the Play service's instance, -1 none
  uint32_t play_steps[kTracks];
  int look, cursor;                             // the request looked up next; the entry applied next

  bool asked;                                   // to be told of the mod's trigs
  bool ticked, idle, playing, seen_clock;       // idle: the last step had nothing left to do
  uint64_t last_us;
  uint32_t rate, starts;
  float tempo, tp, anchor;                      // tenths of a BPM; the position now and at anchor_frame, 24 ppqn ticks
  uint64_t anchor_frame, mark_frame;
  uint32_t mark;

  bool loaded, lfo_dirty, scene_dirty, lfo_locked, scene_locked;
  int kit;                                      // the kit these are of, -1 the project's own
  uint32_t seed;
  alignas(4) uint8_t rec[kSceneBytes];

  void init(uint32_t r) {
    lfo.clear(), sc.init();
    rate = r, play = -1, kit = -1, tempo = 1200, idle = true;
    for (auto& t : g)
      for (Group& x : t) x.first = -1;
    for (int& x : out) x = -1;
  }
  static uint32_t ms(const exb_step* s) { return (uint32_t)(s->now_us / 1000); }

  // ---- the targets
  Ent* entry(Tid t) {
    if (at[t]) return &e[at[t] - 1];
    for (int i = 0; i < kEnts; ++i)
      if (!e[i].t) {
        e[i] = Ent{};
        e[i].t = t, e[i].s = e[i].ss = EXB_MOD_ONE, e[i].dirty = true, e[i].a = e[i].b = -1;
        at[t] = (uint8_t)(i + 1);
        if (i >= hi) hi = i + 1;
        return &e[i];
      }
    return nullptr;                             // full: the ones on their way out leave first, then it comes in
  }
  void drop(Ent& x) {
    at[x.t] = 0, x.t = 0;
    while (hi && !e[hi - 1].t) --hi;
  }
  uint32_t steps_of(int inst, int first, int n) {
    uint32_t m = 0;
    exb_param p;
    for (int k = 0; k < n; ++k)
      if (exb_param_info(inst, first + k, &p) == 0 && p.mod == EXB_MOD_STEP) m |= 1u << k;
    return m;
  }
  // One request a step: a grant of another request comes with no event. What it finds is told its modulation again, so
  // an instance made anew, on a handle that was in use before too, plays modulated within 13 steps.
  void look_up() {
    const int r = look;
    look = look == kTracks ? 0 : look + 1;
    if (r == kTracks) {
      int first = -1, n = 0;
      if (exb_part(kPlayReq, -1, &first, &n) != 0 || n < 1) first = -1;
      if (first != play) {
        play = first;
        for (int t = 0; t < kTracks; ++t) play_steps[t] = play < 0 ? 0 : steps_of(play, t * 16, 16);
      }
    } else {
      for (int p = 0; p < kParts; ++p) {
        int first = -1, n = 0;
        if (exb_part(r, p, &first, &n) != 0 || n < 1) first = -1, n = 0;
        Group& x = g[r][p];
        if (first != x.first && first >= 0) x.steps = steps_of(first, 0, kVoiceParams);
        x.first = first, x.count = n;
      }
      int first = -1, n = 0;
      out[r] = exb_part(req::kTrackOut + r, 0, &first, &n) == 0 && n > 0 ? first : -1;
    }
    for (int i = 0; i < hi; ++i) {
      const Kind k = kind_of(e[i].t);
      if (r == kTracks ? k == kSeq || k == kArp
                       : (k == kV || k == kOut) && index_of(e[i].t) == kTrackVoice[r]) e[i].dirty = true;
    }
  }
  int put(int inst, int p, const Ent& x, bool step) {
    return exb_mod_scale(inst, p, step ? x.ss : x.s, step ? x.so : x.o), 1;
  }
  int apply(const Ent& x) {                     // the calls it made
    const Kind k = kind_of(x.t);
    const int i = index_of(x.t), p = param_of(x.t);
    int calls = 0;
    if (k == kV) {
      for (int t = 0; t < kTracks; ++t)
        if (kTrackVoice[t] == i)
          for (const Group& y : g[t])
            for (int n = 0; n < y.count; ++n) calls += put(y.first + n, p, x, y.steps >> p & 1);
    } else if (k == kOut) {                     // LEV PAN WID: a voice's two tracks have an instance each
      for (int t = 0; t < kTracks; ++t)
        if (kTrackVoice[t] == i && out[t] >= 0) calls += put(out[t], p, x, false);
    } else if ((k == kSeq || k == kArp) && play >= 0) {
      const int q = (k == kArp ? 8 : 0) + p;
      calls += put(play, i * 16 + q, x, play_steps[i] >> q & 1);
    }
    return calls;
  }

  // ---- one tick
  static int round(float x) { return (int)(x + (x < 0 ? -0.5f : 0.5f)); }
  void work_out(Ent& x, float f) {
    const float off = x.off * 128.0f, a = x.a, b = x.b;
    float s = 1.0f, o = 0.0f, ss = 1.0f, so = 0.0f;
    if (x.held && kind_of(x.t) == kOut) {       // the edit is the knob itself, which the box sends: the base plays
    } else if (x.held) {
      s = ss = 0.0f, o = so = x.manual;
    } else if (x.morph) {
      if (x.a >= 0 && x.b >= 0) s = 0.0f, o = a + (b - a) * f;
      else if (x.a >= 0) s = f, o = a * (1.0f - f);
      else s = 1.0f - f, o = b * f;
      const int side = sc.upper ? x.b : x.a;    // a list plays whole entries
      if (side >= 0) ss = 0.0f, so = (float)((side + 64) / 128 * 128);
    }
    const int ns = round(s * EXB_MOD_ONE), no = round(o + off), nss = round(ss * EXB_MOD_ONE), nso = round(so + off);
    if (ns != x.s || no != x.o || nss != x.ss || nso != x.so) x.s = ns, x.o = no, x.ss = nss, x.so = nso, x.dirty = true;
  }
  void tick(const exb_step* st) {
    const uint64_t since = ticked ? st->now_us - last_us : 0;
    const float dt = (float)(since > 100000 ? 100000 : since) * 1e-6f;   // a stall skips no more than 100 ms
    ticked = true, last_us = st->now_us;
    position(st, dt);
    for (int n = idle ? kTracks + 1 : 1; n > 0; --n) look_up();
    idle = false;
    for (int i = 0; i < hi; ++i) e[i].live = e[i].morph = false, e[i].off = 0;
    lfo.tick(tp, dt);
    for (int i = 0; i < kLfos; ++i) {
      if (!lfo.set[i].t) continue;
      if (Ent* x = entry(lfo.set[i].t)) x->live = true, x->off += (float)lfo.set[i].depth * lfo.run[i].w;
    }
    const float f = sc.tick(ms(st));
    for (int i = 0; i < sc.mn; ++i)
      if (Ent* x = entry(sc.m[i].t)) x->live = x->morph = true, x->a = sc.m[i].a, x->b = sc.m[i].b;
    for (int i = 0; i < hi; ++i) {
      if (!e[i].t) continue;
      if (!e[i].live) e[i].held = false;        // back to its base, then gone
      work_out(e[i], f);
    }
    int calls = 0;
    for (int n = hi; n > 0 && calls < kCalls; --n) {
      if (cursor >= hi) cursor = 0;
      Ent& x = e[cursor++];
      if (!x.t || (x.live && !x.dirty)) continue;
      calls += apply(x), x.dirty = false;
      if (!x.live) drop(x);
    }
  }
  // The time nothing was to do, up to a tick ago, with the settings it passed under: upstream's LFOs ran on through it
  void catch_up(const exb_step* st) {
    if (!idle || !ticked || st->now_us - last_us < 2000) return;
    const float dt = (float)(st->now_us - last_us - 1000) * 1e-6f;
    tp = playing ? tp : modp(tp + ticks_of(dt), kWrap);
    lfo.tick(tp, dt);
    last_us = st->now_us - 1000;
  }
  bool busy() const {
    if (hi || sc.gliding() || sc.mn) return true;
    for (const LfoSet& s : lfo.set)
      if (s.t) return true;
    return false;
  }

  // The clock position (24 ppqn ticks, 0..kWrap): on from the box's last mark while it plays, on at the last tempo while
  // it does not, as upstream's
  float ticks_of(float seconds) const { return seconds * tempo * (24.0f / 600.0f); }
  void position(const exb_step* st, float dt) {
    struct exb_clock c;
    exb_clock(&c);
    if (c.tempo) tempo = (float)c.tempo;
    const bool now = c.state == EXB_PLAY, first = !seen_clock;
    const bool start = !first && c.starts != starts;
    if (first) seen_clock = true, mark = c.step, mark_frame = c.step_frame, anchor = tp, anchor_frame = st->frame;
    starts = c.starts;
    if (start) lfo.played(), anchor = 0, anchor_frame = st->frame;
    else if (now && !playing && !first) anchor_frame = st->frame;      // it goes on from where it paused
    if (c.step_frame != mark_frame || c.step != mark) {
      mark = c.step, mark_frame = c.step_frame;
      anchor = (float)(c.step % ((uint32_t)kWrap / 6) * 6), anchor_frame = c.step_frame;
    }
    if (now) {
      const int64_t d = (int64_t)(st->frame - anchor_frame);
      tp = mark == 0 && d < 0 ? 0 : modp(anchor + ticks_of((float)d / (float)rate), kWrap);
    } else {
      if (playing) anchor = tp;
      tp = modp(tp + ticks_of(dt), kWrap);
    }
    playing = now;
  }

  // ---- the records
  int get(int key, int cap, bool* own) {        // the kit's, else the project's; its length, -1 none, -2 not in yet
    int n = -1;
    *own = true;
    if (kit >= 0) n = exb_rec_item_get(3, kit, key, rec, cap);
    if (n == -1) *own = kit < 0, n = exb_rec_get(0, key, rec, cap);
    return n;
  }
  bool put(int key, int n) {
    return (kit >= 0 ? exb_rec_item_put(3, kit, key, rec, n) : exb_rec_put(0, key, rec, n)) == 0;
  }
  void load(const exb_step* st) {
    bool own;
    lfo_dirty = scene_dirty = lfo_locked = scene_locked = false;
    lfo.clear();
    sc.clear_all();
    for (int i = 0; i < hi; ++i) e[i].held = false;
    int n = get(KEY_LFO, sizeof rec, &own);
    if (n == -2) return void(loaded = false);   // EXB_EV_PROJECT comes when they are in
    loaded = true;
    if (n > 0 && rec[0] > kLfoVersion) lfo_locked = own;
    else if (n == kLfoBytes)
      for (int i = 0; i < kLfos; ++i) memcpy(&lfo.set[i], rec + 4 + i * sizeof(LfoSet), sizeof(LfoSet)), Lfos::sanitize(&lfo.set[i]);
    n = get(KEY_SCENE, sizeof rec, &own);
    if (n > 0 && rec[0] > kSceneVersion) scene_locked = own;
    else if (n >= (int)sizeof(SceneRec)) read_scenes(n, st);
    sc.swapped = false, sc.upper = sc.played >= kFaderMax / 2 + 1;
    uint8_t mode;
    sc.qp_mode = exb_rec_get(1, BOX_QPERF, &mode, 1) == 1 && mode <= kQpAlways ? mode : (int)kQpMutedOnly;
  }
  void read_scenes(int n, const exb_step* st) {
    SceneRec h;
    memcpy(&h, rec, sizeof h);
    int p = sizeof h;
    for (int i = 0; i < kScenes; ++i)
      for (int k = 0; k < h.n[i] && p + (int)sizeof(Lock) <= n; ++k, p += sizeof(Lock)) {
        Lock l;
        memcpy(&l, rec + p, sizeof l);
        sc.lock(i, l.t, l.v);
      }
    sc.set_ab(h.a, h.b), sc.select(h.sel);
    if (h.fader <= kFaderMax && h.fader != sc.fader) sc.glide(h.fader, kSmoothMs, ms(st));
  }
  void save() {
    if (!loaded) return;
    if (lfo_dirty && !lfo_locked) {
      rec[0] = kLfoVersion, rec[1] = rec[2] = rec[3] = 0;
      memcpy(rec + 4, lfo.set, sizeof lfo.set);
      lfo_dirty = !put(KEY_LFO, kLfoBytes);
    }
    if (scene_dirty && !scene_locked) {
      SceneRec h = {kSceneVersion, (int8_t)sc.a, (int8_t)sc.b, (int8_t)sc.sel, (uint16_t)sc.fader, {}};
      int p = sizeof h;
      for (int i = 0; i < kScenes; ++i)
        h.n[i] = sc.s[i].n, memcpy(rec + p, sc.s[i].l, sc.s[i].n * sizeof(Lock)), p += sc.s[i].n * (int)sizeof(Lock);
      memcpy(rec, &h, sizeof h);
      scene_dirty = !put(KEY_SCENE, p);
    }
  }
  void live(const exb_step* st, bool again) {   // the box's kit, or its project, may have changed
    struct exb_live l;
    const int k = exb_live(&l) == 0 && l.kit != 0x3FFF ? l.kit : -1;
    if (!again && k == kit && loaded) return;
    kit = k;
    load(st);
  }

  // ---- messages
  static int u16(const uint8_t* d) { return d[0] | d[1] << 8; }
  static void answer(int to, const void* d, int n) {
    if (to == 0x3FFF) exb_tell(d, n);
    else exb_send(to, EXB_EV_MSG, 0, 0, d, n, 0);
  }
  void moved(bool m) {                          // the fader moved: every held edit lets go
    for (int i = 0; m && i < hi; ++i) e[i].held = false;
  }
  bool any_held() const {
    for (int i = 0; i < hi; ++i)
      if (e[i].t && e[i].held) return true;
    return false;
  }
  void lfo_msg(int from, const uint8_t* d, int n) {
    const int i = d[2];
    if (i >= kLfos) return;
    LfoSet s = lfo.set[i];
    switch (d[1]) {
      case 'T':
        if (n < 5) return;
        s.t = (uint16_t)u16(d + 3);
        break;
      case 'S': {
        if (n < 5) return;
        const int v = (int8_t)d[4];
        if (d[3] == 4) s.depth = (int8_t)v;
        else if (v < 0 || d[3] > 4) return;
        else (d[3] == 0 ? s.wave : d[3] == 1 ? s.rate : d[3] == 2 ? s.sync : s.retrig) = (uint8_t)v;
        break;
      }
      case 'D':
        if (n < 6 || d[3] >= kSteps) return;
        s.step[d[3]] = (int8_t)d[4], s.shape[d[3]] = d[5];
        break;
      case 'P':
        if (n < 4 || d[3] >= kPresets) return;
        Lfos::preset(&s, d[3], seed = seed * 1664525u + 1013904223u);
        break;
      case 'G': {
        uint8_t o[3 + sizeof(LfoSet) + 2] = {'L', 'G', (uint8_t)i};
        memcpy(o + 3, &s, sizeof s);
        o[3 + sizeof s] = (uint8_t)(int8_t)round(lfo.run[i].w * 127.0f), o[4 + sizeof s] = (uint8_t)(lfo.run[i].ph * 255.0f);
        return answer(from, o, sizeof o);
      }
      default: return;
    }
    if (lfo.put(i, s, tp)) lfo_dirty = true;
  }
  void scene_msg(int from, const uint8_t* d, int n, const exb_step* st) {
    bool did = false;
    switch (d[1]) {
      case 'L': did = n >= 7 && sc.lock(d[2], (Tid)u16(d + 3), u16(d + 5)); break;
      case 'U': did = n >= 5 && sc.unlock(d[2], (Tid)u16(d + 3)); break;
      case 'C': did = n >= 3 && sc.clear(d[2]); break;
      case 'Y': did = n >= 4 && sc.copy(d[2], d[3]); break;
      case 'A': did = n >= 4 && sc.set_ab(d[2] == kNone8 ? -1 : d[2], d[3] == kNone8 ? -1 : d[3]); break;
      case 'S': did = n >= 3 && sc.select(d[2]); break;
      case 'F':                                 // (a move alone is no edit: it is kept with the next one, as upstream)
        if (n >= 5) moved(sc.move(u16(d + 2), d[4], kSmoothMs, ms(st)));
        break;
      case 'Q':
        if (n >= 4) moved(sc.qperf(d[2], d[3], any_held(), ms(st)));
        break;
      case 'K':
        if (n >= 3 && d[2] <= kQpAlways && d[2] != sc.qp_mode) {
          const uint8_t mode = d[2];
          sc.qp_mode = mode, exb_rec_put(1, BOX_QPERF, &mode, 1);
        }
        break;
      case 'H':
        if (n >= 6 && u16(d + 2) < (kKinds << 11) && at[u16(d + 2)]) {
          Ent& x = e[at[u16(d + 2)] - 1];
          if (x.morph && u16(d + 4) <= kFaderMax) x.held = true, x.manual = (uint16_t)u16(d + 4);
        }
        break;
      case 'G': {
        uint8_t o[11 + kScenes] = {'M', 'G', (uint8_t)sc.a, (uint8_t)sc.b, (uint8_t)sc.sel, (uint8_t)sc.fader,
                                   (uint8_t)(sc.fader >> 8), (uint8_t)sc.played, (uint8_t)(sc.played >> 8),
                                   (uint8_t)sc.src, (uint8_t)sc.qp_mode};
        for (int i = 0; i < kScenes; ++i) o[11 + i] = sc.s[i].n;
        return answer(from, o, sizeof o);
      }
      case 'g': {
        if (n < 4 || d[2] >= kScenes) return;
        const Scene& x = sc.s[d[2]];
        uint8_t o[5 + 24 * sizeof(Lock)] = {'M', 'g', d[2], d[3], 0};
        const int k = d[3] >= x.n ? 0 : x.n - d[3] > 24 ? 24 : x.n - d[3];
        o[4] = (uint8_t)k;
        memcpy(o + 5, x.l + (k ? d[3] : 0), (size_t)k * sizeof(Lock));
        return answer(from, o, 5 + k * (int)sizeof(Lock));
      }
      default: return;
    }
    if (did) scene_dirty = true;
  }

  // One of the mod's instances was trigged: a voice's, when it is in a Rytm track's request. A machine granted since its
  // request was last looked up is found by asking.
  void trigged(int inst) {
    for (int t = 0; t < kTracks; ++t)
      for (const Group& x : g[t])
        if (x.first >= 0 && inst >= x.first && inst < x.first + x.count) return lfo.trigged(kTrackVoice[t]);
    for (int t = 0; t < kTracks; ++t)
      for (int p = 0; p < kParts; ++p) {
        int first, n;
        if (exb_part(t, p, &first, &n) == 0 && inst >= first && inst < first + n) return lfo.trigged(kTrackVoice[t]);
      }
  }

  void step(const exb_step* st) {
    if (!asked) asked = exb_trigs(1) == 0;
    if (!loaded && !ticked) live(st, true);     // the first step: the records may be in already
    catch_up(st);
    for (uint32_t i = 0; i < st->n_events; ++i) {
      const exb_event& v = st->events[i];
      const uint8_t* d = (const uint8_t*)v.data;
      if (v.type == EXB_EV_TRIGGED) trigged(v.a);
      else if (v.type == EXB_EV_PROJECT) live(st, true);
      else if (v.type == EXB_EV_LIVE) save(), live(st, false);
      else if (v.type != EXB_EV_MSG || v.n < 3) {
        if (v.type == EXB_EV_MSG && v.n == 2 && d[0] == 'M') scene_msg(v.a, d, 2, st);
      } else if (d[0] == 'L') lfo_msg(v.a, d, (int)v.n);
      else if (d[0] == 'M') scene_msg(v.a, d, (int)v.n, st);
      else if (d[0] == 'N' && d[2]) lfo.trigged(-1);
    }
    save();
    if (!ticked || st->now_us - last_us >= 900) tick(st);
    if (busy()) exb_wake(500);                  // the next pass, a millisecond from this one
    else idle = true;
  }
};

void* make(const exb_make* m) {
  Mod* x = (Mod*)exb_alloc(sizeof(Mod));        // zeroed
  if (x) x->init(m->rate);
  return x;
}
void step(void* inst, const exb_step* s) { static_cast<Mod*>(inst)->step(s); }

const exb_control kControl = {EXB_IF, nullptr, make, step, nullptr, nullptr};

}  // namespace

EXB_DESC = {.name = "MODULATION", .version = 1, .kind = EXB_KIND_CONTROL, .queue = 64, .inst_bytes = sizeof(Mod) + 64};
EXB_PORTS = {};
EXB_PARAMS = {{.name = "NONE", .def = 0, .mod = EXB_MOD_OFF, .hi = 16383}};
EXB_ENTRY { return &kControl; }
