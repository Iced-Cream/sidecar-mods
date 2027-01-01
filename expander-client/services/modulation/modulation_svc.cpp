// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/modulation_svc.cpp - MODULATION, the control service that moves the mod's sound (port plan
// WP3.2b): the 26 LFOs, the kit's twelve scenes with the MORPH fader between two of them, MIDI learn and the XY pad.
// Replaces sidecar-firmware ace19d7 core/mod/mod.cpp (the layer: entries, bases, sums, writes), core/mod/kinds.cpp's
// readers and writers, pi/engine/xypad_pi.cpp (what the XY page shows), and the glue of core/lfo.cpp and core/mod's
// scene.cpp, learn.cpp and xypad.cpp (clock, kits, files); their arithmetic is in lfo.h, scene.h, learn.h and xy.h,
// the targets' names in targets.h.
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
//   ... of LEV, PAN, WID, an insert's or the master's   the knob itself, which the box sends   scale 1   offset 0
//
// The LFOs' offsets add to MORPH's, and so do a learned controller's and the XY pad's. Whether a parameter is stepped is its service's own table (EXB_MOD_STEP), read with
// exb_param_info, where upstream asked its pages (ui::remote_is_list).
//
// Where a target is (target.h's ids, upstream's): a voice's V1..V8 are the members of its Rytm tracks' requests, every
// machine of them; O1..O8 (LEV, PAN, WID) are its tracks' TRACK OUT instances; T and R (the sequencer's
// and the arpeggiator's settings) are parameters of the Play service's control instance, track x 16 + 0..7 and + 8..12.
// The Rytm's own (RT1..RT12, RFX, RYTM) go to the client mod (rytm.h). FX1 and FX2, I1..I8, B1..B3, M1, M2 and MFX are
// parameters of the send FX's, inserts' and master's services (effects.h), which count in whole steps, so what moves them
// is rounded as upstream rounds it. So are the sends: S1..S12 are levels of expander-core's BOX RETURN, X1..X8 of TRACK OUT.
//
// Kept (RECORDS, Q46): the kit's item records KEY_LFO and KEY_SCENE, written in the step that changed them; a kit
// without its own starts from the project's (scope 0, the same keys), as upstream's files do. A record of a newer
// version is not read and never written over. KEY_XY, the XY pad's slots, goes the same way, and so does KEY_FX, the insert
// effects', the buses' and the master's settings (chains.h, sent on by effect_feed.h; AMP's captures by captures.h). For the box: BOX_QPERF, the
// QUICK PERF knob's mode, and BOX_LEARN, the learned controllers.
//
// MIDI in (EXB_EV_MIDI) is what the client mod's note routes bring: the Rytm's own controllers (port 0 of a learned
// route), its All Sound Off among them (kill_fx), and every USB-A device's (its number + 1). The computer's are not asked for: it would keep them from the Rytm.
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
//   'M' 'E' 'T' 'X' ..   a scene locked by a knob of the Rytm's own pages (scene_edit.h)
//   'M' 'G'         -> 'M' 'G' a b sel fader played src mode n[12]
//   'M' 'g' n from  -> 'M' 'g' n from count, then up to 24 locks (t, v)
//   'L' 'K' track   the box's selected track, 12 its FX track: the LFO page shows that one's two
//   'P' 'O' code    a page on the box's screen (mod_pages.h); 63 01 ..  the Rytm's font (common/rytm_font.h)
//   'M' 'I' ..      MIDI learn for a page (../common/learn_msg.h)
//   'B' 'R'         from Library: an import wrote the kits' records, read them again
//   60 01 text      a line of upstream's console: xy, scene, learn, lfo, ins=, mfx=, out=, killfx. The web page has them too (EXB_EV_WEB,
//                   ../common/web.h): their answers go to the log. What it shows is in web_status.h
//   'N' channel velocity tracks   a note of the Rytm's own tracks (which, a bit each, 2 bytes): the send FX's LFOs on TRIG and
//                   the SIDECHAINs on PUMP that listen to one. The mod sends them while the last 'N' on it got from here has
//                   on 1: something waits for them
//   'W' ..          from Play, which has the MIDI machine's words: the tracks on it, their words and notes; to it, what moves those
//                   words, as no instance has them (../common/midi_mod.h)
//   'I' ..          the effects' settings and what the mod has of them (effect_feed.h)
//   60 01 text      a line of upstream's console: learn, learn=fader|a|b|NAME[:DEPTH], learn=clear:N, learn=off, xy,
//                   xy=pos:X:Y, xy=up, xy=set:x|y:SLOT:TARGET:DEPTH, xy=clear:x|y:SLOT, xy=hold:0|1
//                   scene, scene=sel:N, scene=ab:A:B, scene=fader:V, scene=lock:N:NAME:V, unlock, clear, copy, qperf
//                   -> 60 01 text, upstream's words; more than one where the routes do not fit; none to pos and up
//   5A 01 20 new kit m0..m11   the box's kit and machines (rytm.h) -> 5A 01 .., what moves the Rytm's own sound
//   74 01 struct    Display's Wants (common/display_feed.h) -> the XY and MORPH pages' views, in pieces, while wanted
#include "exb_desc.h"
#include "../common/detent_turn.h"
#include "../common/display_feed.h"
#include "../common/learn_msg.h"
#include "../common/midi_mod.h"
#include "../common/requests.h"
#include "../common/send_names.h"
#include "../common/web.h"
#include "chains.h"
#include "effect_feed.h"
#include "effects.h"
#include "kit_records.h"
#include "learn.h"
#include "lfo.h"
#include "mod_pages.h"
#include "rytm.h"
#include "scene.h"
#include "shim/fx/send_fx.h"
#include "shim/lfo.h"
#include "shim/mod/mod.h"
#include "shim/mod/scene.h"
#include "targets.h"
#include "spectrum.h"
#include "xy.h"

namespace {

using namespace modsvc;
using namespace core::mod;

constexpr int kTracks = req::kTracks, kParts = 12, kVoiceParams = 16;
constexpr int kPlayReq = req::kPlay;            // the Play service: its control instance
constexpr int kEnts = 255;                      // 26 LFOs, two scenes of 64, 32 learned, the pad's 16; the rest is on its way out
constexpr int kCalls = 160;                     // exb_mod_scale calls in one step; the rest goes on in the next
constexpr int BOX_QPERF = 0x20, BOX_LEARN = 0x21;   // (the kit's: kit_records.h)
constexpr uint8_t kLearnVersion = 1;
constexpr int kLineMax = 200;                   // of a line's answer
constexpr uint32_t kViewMs = 50, kFxMs = 100, kTileMs = 1000, kNamesMs = 250;   // upstream's: the XY and MORPH pages, INSERTS and MASTER, HOME's tile, the picker's names
constexpr int kViewBytes = 1000;                // of the view in one step (display_feed.h)
constexpr uint8_t kNone8 = 255;
const uint8_t kTrackVoice[kTracks] = {0, 2, 7, 7, 1, 3, 5, 5, 4, 4, 6, 6};   // upstream ui/remote.cpp kTrackVoice

struct Ent {
  uint16_t t;                                   // 0 free
  bool live, morph, held, dirty, zero;          // zero: it plays from nothing, not from its base
  int16_t a, b;                                 // MORPH's sides x 128, -1 not locked
  uint16_t manual;                              // a held edit x 128
  float off;                                    // the LFOs', learned controllers' and pad's sum, in parameter steps
  int s, o, ss, so;                             // scale and offset as last worked out: a smooth parameter's, a stepped one's
};
struct Group { int first, count; uint32_t steps; };

constexpr int kLearnBytes = 4 + (int)sizeof(Route) * kRoutes;

const char kHello[] = R"({"name":"Modulation","topics":["levels","spectrum"],"commands":["xy","scene","learn","lfo","ins","mfx","out","killfx"],"paths":[],"sections":["/voices/modulation","/mix/mixer","/mix/master","/mix/sends","/mix/sidechain"]})";

struct SceneLine;                               // a line's words (scene_line.h)
// What the web page shows (web_status.h): its part of upstream's status, in members sent one at a time, and the levels
struct WebShow {
  enum Part { kLfo, kIns, kFx, kPartCount };
  static constexpr int kStrips = 12;            // V1..V8 B1..B3 M
  web::Topics<2> topics;
  char text[12 * 1024], levels[2][160];         // (what goes out is not copied)
  int part, at, n;                              // the member that is made, its next piece and its length so far; part -1: none
  uint32_t told[kPartCount], round_ms, soon_ms, again_ms, levels_ms;   // told: each one's hash; soon, again: after a command, 0 none
  uint16_t peak[kStrips], limiter;              // since the last levels, 65535 full scale; what the master's limiter took off
  int side;                                     // of `levels`, the one that went last
  Spectrum spec;
};

struct Mod {
  Lfos lfo;
  Scenes sc;
  Learn learn;
  Pad pad;
  Rytm rytm;
  Ent e[kEnts];
  int hi;                                       // one past the highest entry in use
  uint8_t at[kKinds << 11];                     // a target's entry + 1
  Group g[kTracks][kParts];
  Effects fx;                                   // the effects' instances
  Feed feed_fx;                                 // the kit's settings of them, to them and to the mod
  uint32_t eq_moved, sends_moved;               // the chains whose POST EQ is moved now, a bit each; the voices' levels into the buses
  bool notes;                                   // the box was asked for the notes of the Rytm's own tracks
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

  static constexpr int kToPage = -1;            // whose line it is: the web page's
  web::Page web;
  WebShow show_web;
  bool refused;                                 // the last line did nothing, and its answer says why
  char why[kLineMax + 1];                       // ... to the page
  dpy::Wants wants;                             // Display's, and its instance
  int display;
  dpy::Sender<sidecar_xy_view_t> feed;
  sidecar_xy_view_t view;                       // on its way to Display while `sending`
  bool sending, named;
  dpy::Sender<sidecar_morph_view_t> morph_feed;  // MORPH's, the same way
  sidecar_morph_view_t morph_view;
  bool morph_sending;
  uint32_t morph_ms;
  dpy::Sender<sidecar_insfx_view_t> ins_feed;   // INSERTS' and MASTER's (fx_view.h), whose view is made in pieces
  sidecar_insfx_view_t ins_view;
  dpy::Sender<sidecar_mfx_view_t> mfx_feed;
  sidecar_mfx_view_t mfx_view;
  bool ins_making, ins_sending, mfx_sending;
  int ins_at;                                   // the next chain
  uint32_t ins_ms, mfx_ms;
  uint8_t out_peak[8][2], mfx_peak[2];          // since the last view
  uint32_t view_ms, names_ms;
  int plays[8];                                 // the instance of each voice that was trigged last, -1 none
  int midi_play;                                // Play, as it said that
  uint16_t midi_tracks;                         // the tracks on the MIDI machine, a bit each
  uint8_t midi_voices;                          // ... and their voices
  uint16_t midi_word[midi_mod::kVoices][midi_mod::kPs];   // their words, x 128
  bool midi_due, midi_all;                      // Play has not all of what moves their words; it is to forget what it has
  midi_mod::Entry midi_told[midi_mod::kVoices][midi_mod::kPs];   // what it has

  bool loaded, lfo_dirty, scene_dirty, fx_dirty, lfo_locked, scene_locked, xy_locked, fx_locked, learn_read, learn_locked;
  int kit;                                      // the kit these are of, -1 the project's own
  int edit_side;                                // the scene the Rytm's knobs lock in now: 0 A, 1 B, -1 none (scene_edit.h)
  uint32_t seed, kit_ms;                        // kit_ms: when the box went over to another kit, 0 never
  int selected;                                 // the box's track, 12 its FX track, -1 not known
  uint32_t selections;                          // how often it was another
  alignas(4) uint8_t rec[kSceneBytes];
  static_assert(sizeof rec >= (size_t)chains::kFxMost, "the longest record is a kit's scenes");

  void init(uint32_t r) {
    lfo.clear(), sc.init(), learn.init(), pad.init(), rytm.init(), web.init(req::kModulation, kHello), web_init();
    feed.reset(), feed.only(0, sizeof(sidecar_xy_view_t)), display = -1;
    morph_feed.reset(), morph_feed.only(0, sizeof(sidecar_morph_view_t));
    ins_feed.reset(), ins_feed.only(0, sizeof(sidecar_insfx_view_t)), mfx_feed.reset(), mfx_feed.only(0, sizeof(sidecar_mfx_view_t));
    for (int& x : plays) x = -1;
    midi_none();
    rate = r, play = selected = edit_side = -1, kit = -1, tempo = 1200, idle = true;
    for (auto& t : g)
      for (Group& x : t) x.first = -1;
    memset(&fx, -1, sizeof fx);
    feed_fx.init(), captures::begin(), chains::clear();
    for (int b = 0; b < 2; ++b) chains::filter_is(b, 0, 127);
  }
  // ---- INSERTS and MASTER on the touchscreen (fx_view.h)
  int fx_playing(int c, int p) const;
  static void ask_meters(int inst);
  bool meter(int from, const uint8_t* d, int n);
  bool compose_ins();                           // true: the view is whole
  void compose_mfx();
  void fx_edited(Tid t);
  // ---- the web page (web_status.h)
  void web_init();
  void page_meter(int from, const uint8_t* d);
  void web_levels(uint32_t now);
  bool web_piece(Text& o), lfo_piece(Text& o), ins_piece(Text& o), fx_piece(Text& o);   // true: that was the member's last
  bool web_spectrum(const exb_step* st);
  uint32_t web_step(const exb_step* st);        // microseconds to its next step, ~0 none
  void lfo_line(int from, const char* l, int n, Text& o);
  bool sc_line(const SceneLine& x, int c, Text& o);
  void kill_fx(uint32_t now);
  uint32_t killed_ms;
  bool ins_line(const SceneLine& x, Text& o), mfx_line(const SceneLine& x, Text& o), out_line(const SceneLine& x, Text& o);
  bool slot_words(const SceneLine& x, int i, int c, int s, Text& o), eq_words(const SceneLine& x, int i, int c);

  static uint32_t ms(const exb_step* s) { return (uint32_t)(s->now_us / 1000); }

  // ---- the targets
  Ent* entry(Tid t) {
    if (at[t]) return &e[at[t] - 1];
    for (int i = 0; i < kEnts; ++i)
      if (!e[i].t) {
        e[i] = Ent{};
        e[i].t = t, e[i].s = e[i].ss = EXB_MOD_ONE, e[i].dirty = true, e[i].a = e[i].b = -1;
        if (kind_of(t) == kRytm) e[i].o = -1;   // (its first value always goes out)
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
  static int first_of(int request) {            // its part 0's first instance, -1 none
    int first = -1, n = 0;
    return exb_part(request, 0, &first, &n) == 0 && n > 0 ? first : -1;
  }
  static int box_return() {                     // expander-core's, which every mod may modulate; -1 none
    struct exb_open x;
    for (int i = 0; exb_open(i, &x) == 0; ++i)
      if (x.kinds & EXB_OPEN_MOD && x.count > 0 && x.version >= kRetVersion && !strncmp(x.name, "BOX RETURN", sizeof x.name)) return x.first;
    return -1;
  }
  // One request a step (the effects that are no track's with Play): a grant of another request comes with no event. What it
  // finds is told its modulation again, so an instance made anew, on a handle that was in use before too, plays modulated
  // within 13 steps.
  void look_up() {
    const int r = look;
    look = look == kTracks ? 0 : look + 1;
    if (r == kTracks) {
      int first = -1, n = 0;
      if (exb_part(kPlayReq, -1, &first, &n) != 0 || n < 1) first = -1;
      if (first != play) {
        play = first;
        if (first < 0) midi_tracks = 0, midi_voices = 0, midi_due = false;   // (another Play says its own)
        for (int t = 0; t < kTracks; ++t) play_steps[t] = play < 0 ? 0 : steps_of(play, t * 16, 16);
      }
      for (int s = 0; s < 2; ++s) fx.fx[s] = first_of(req::kSendFx + s), fx.plugin[s] = first_of(req::kSendFxUser + s);
      fx.bus3 = first_of(req::kInsertBus), fx.master = first_of(req::kMaster), fx.ret = box_return();
    } else {
      for (int p = 0; p < kParts; ++p) {
        int first = -1, n = 0;
        if (exb_part(r, p, &first, &n) != 0 || n < 1) first = -1, n = 0;
        Group& x = g[r][p];
        if (first != x.first && first >= 0) x.steps = steps_of(first, 0, kVoiceParams);
        x.first = first, x.count = n;
      }
      fx.out[r] = first_of(req::kTrackOut + r), fx.insert[r] = first_of(req::kInsert + r);
    }
    feed_fx.look(fx);
    for (int i = 0; i < hi; ++i) {
      const Kind k = kind_of(e[i].t);
      const bool voice = k == kV || k == kOut || k == kIsnd || (k == kIns && index_of(e[i].t) < 8);
      if (r == kTracks ? k == kSeq || k == kArp || (is_effect(k) && !voice)
                       : voice && index_of(e[i].t) == kTrackVoice[r]) e[i].dirty = true;
    }
  }
  int put(int inst, int p, const Ent& x, bool step) {
    return exb_mod_scale(inst, p, step ? x.ss : x.s, step ? x.so : x.o), 1;
  }
  // Whether TGT offers a target: what apply() moves. The voices' and the sends, and FX1, FX2 and their chains, whether they play now or
  // not; an insert's and the master's while the box has them
  bool offers(Tid t) const {
    const Kind k = kind_of(t);
    if (k == kV || k == kOut || k == kFx || k == kSnd || k == kIsnd || (k == kIns && (index_of(t) == 8 || index_of(t) == 9))) return true;
    bool there = false;
    places(fx, kTrackVoice, t, [&](int, int, int) { there = true; });
    return there;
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
        if (kTrackVoice[t] == i && fx.out[t] >= 0) calls += put(fx.out[t], p, x, false);
    } else if ((k == kSeq || k == kArp) && play >= 0) {
      const int q = (k == kArp ? 8 : 0) + p;
      calls += put(play, i * 16 + q, x, play_steps[i] >> q & 1);
    } else if (is_effect(k)) {
      places(fx, kTrackVoice, x.t, [&](int inst, int q, int by) { exb_mod_scale(inst, q, x.s, x.o * (1 << by)), ++calls; });
    }
    return calls;
  }

  // ---- one tick
  static int round(float x) { return (int)(x + (x < 0 ? -0.5f : 0.5f)); }
  void work_out(Ent& x, float f) {
    const float off = x.off * 128.0f, a = x.a, b = x.b;
    float s = 1.0f, o = 0.0f, ss = 1.0f, so = 0.0f;
    const Kind k = kind_of(x.t);
    if (moved_eq(x.t)) {                        // no knob of its own to scale: by how far it is from what BASE and WIDTH give
      const float knob = base(x.t) * 128.0f;
      if (x.morph && !x.held) o = (x.a >= 0 && x.b >= 0 ? a + (b - a) * f : x.a >= 0 ? a + (knob - a) * f : knob + (b - knob) * f) - knob;
    } else if (x.held && knob_offset(k)) {      // the edit is the knob itself, which the box sends: the base plays
    } else if (x.held) {
      s = ss = 0.0f, o = so = x.manual;
    } else if (x.morph) {
      if (x.a >= 0 && x.b >= 0) s = 0.0f, o = a + (b - a) * f;
      else if (x.a >= 0) s = f, o = a * (1.0f - f);
      else s = 1.0f - f, o = b * f;
      const int side = sc.upper ? x.b : x.a;    // a list plays whole entries
      if (side >= 0) ss = 0.0f, so = (float)((side + 64) / 128 * 128);
    } else if (x.zero) {
      s = ss = 0.0f;
    }
    // (an effect's in whole steps: the send FX's and the tracks' sends rounded as a value, the others' as an offset, as upstream's end_tick)
    const float steps = (o + off) / 128.0f;
    const int no = !is_effect(k) ? round(o + off) : k == kFx || k == kSnd ? (int)flo(steps + 0.5f) : round(steps);
    const int ns = round(s * EXB_MOD_ONE), nss = round(ss * EXB_MOD_ONE), nso = round(so + off);
    if (ns != x.s || no != x.o || nss != x.ss || nso != x.so) x.s = ns, x.o = no, x.ss = nss, x.so = nso, x.dirty = true;
  }
  // The Rytm's own: its parameters, its scene and its macros (rytm.h), in this step and not with the calls below
  static bool tell(const uint8_t* d, int n) { return exb_tell(d, n) == 0; }
  static bool rytms(Tid t) { return is_remote(kind_of(t)) || kind_of(t) == kRytm; }
  void to_rytm(Ent& x, uint32_t now) {
    if (kind_of(x.t) == kRytm) {
      const Span r = modsvc::range(x.t);
      const int v = (int)((x.off < r.lo ? r.lo : x.off > r.hi ? r.hi : x.off) + 0.5f);
      if (!x.live) rytm.forget(param_of(x.t));
      else if (v != x.o && rytm.on) rytm.set(param_of(x.t), v, now, tell), x.o = v;
      return;
    }
    if (x.live) rytm.offset(x.t, x.off);
    if (x.live && x.morph) rytm.morph(x.t, x.a, x.b, sc.upper);
    else rytm.let_go(x.t, !x.live);
    if (x.morph && !modsvc::override_only(x.t)) rytm.fader = (uint16_t)sc.played;
  }
  // The box is told whether an LFO or a PUMP waits for the notes of the Rytm's own tracks, so that it sends none for nothing
  void ask_notes() {
    bool want = false;
    for (const LfoSet& s : lfo.set) want |= s.retrig == kOnTrig && kind_of(s.t) == kFx;
    want |= Feed::pumps();
    if (want == notes) return;
    const uint8_t m[3] = {'N', (uint8_t)want, 0};
    if (tell(m, 3)) notes = want;
  }
  void tick(const exb_step* st) {
    const uint64_t since = ticked ? st->now_us - last_us : 0;
    const float dt = (float)(since > 100000 ? 100000 : since) * 1e-6f;   // a stall skips no more than 100 ms
    ticked = true, last_us = st->now_us;
    position(st, dt);
    for (int n = idle ? kTracks + 1 : 1; n > 0; --n) look_up();
    idle = false;
    rytm.tick((uint32_t)st->now_us, ms(st), tell);
    for (int i = 0; i < hi; ++i) e[i].live = e[i].morph = e[i].zero = false, e[i].off = 0;
    lfo.tick(tp, dt);
    for (int i = 0; i < kLfos; ++i) {
      if (!lfo.set[i].t) continue;
      if (Ent* x = entry(lfo.set[i].t)) x->live = true, x->off += (float)lfo.set[i].depth * lfo.run[i].w;
    }
    for (int i = 0; i < learn.n; ++i) {
      if (learn.r[i].what != kTarget || learn.h[i].v < 0) continue;
      if (Ent* x = entry(learn.r[i].t)) x->live = true, x->off += learn.offset(i);
    }
    pad.tick(ms(st), [&](Tid t, float off, bool zero) {
      if (Ent* x = entry(t)) x->live = true, x->zero |= zero, x->off += off;
    });
    const float f = sc.tick(ms(st));
    eq_moved = sends_moved = 0;
    for (int i = 0; i < sc.mn; ++i)
      if (Ent* x = entry(sc.m[i].t)) x->live = x->morph = true, x->a = sc.m[i].a, x->b = sc.m[i].b;
    for (int i = 0; i < hi; ++i) {
      if (!e[i].t) continue;
      if (!e[i].live) e[i].held = false;        // back to its base, then gone
      else if (kind_of(e[i].t) == kIns && param_of(e[i].t) >= 8 && param_of(e[i].t) < 12) eq_moved |= 1u << index_of(e[i].t);
      else if (kind_of(e[i].t) == kIsnd) sends_moved |= 1u << (3 * index_of(e[i].t) + param_of(e[i].t));
      if (!rytms(e[i].t)) { work_out(e[i], f); continue; }
      to_rytm(e[i], ms(st)), e[i].dirty = false;
      if (!e[i].live) drop(e[i]);
    }
    rytm.layer_done(), rytm.out_tick(ms(st), tell);
    rytm.tick((uint32_t)st->now_us, ms(st), tell);
    int calls = 0;
    for (int n = hi; n > 0 && calls < kCalls; --n) {
      if (cursor >= hi) cursor = 0;
      Ent& x = e[cursor++];
      if (!x.t || (x.live && !x.dirty)) continue;
      calls += apply(x), x.dirty = false;
      if (!x.live) drop(x);
    }
    if (midi_voices) to_midi();
  }
  // The MIDI machine's words, to Play: those moved otherwise than it has it
  void to_midi() {
    uint8_t m[3 + sizeof midi_told] = {midi_mod::kOp, midi_mod::kMoves, midi_all};
    int n = 3;
    for (int v = 0; v < midi_mod::kVoices; ++v)
      for (int p = 0; midi_voices >> v & 1 && p < midi_mod::kPs; ++p) {
        const int k = at[tid(kV, v, p)];
        const int s = k ? e[k - 1].s : EXB_MOD_ONE, o = k ? e[k - 1].o : 0;   // (none of its knobs is a list: upstream's remote_is_list)
        const midi_mod::Entry x = {(uint8_t)(v << 4 | p), 0, (uint16_t)s, (int16_t)(o < -kFaderMax ? -kFaderMax : o > kFaderMax ? kFaderMax : o)};
        const midi_mod::Entry& was = midi_told[v][p];
        if (midi_all ? s == EXB_MOD_ONE && !o : x.scale == was.scale && x.offset == was.offset) continue;
        memcpy(m + n, &x, sizeof x), n += (int)sizeof x;
      }
    if (n == 3 && !midi_all) return void(midi_due = false);
    midi_due = exb_send(midi_play, EXB_EV_MSG, 0, 0, m, n, 0) != 0;
    if (midi_due) return;                       // (all of it again at the next tick)
    if (midi_all) midi_none();
    for (int i = 3; i < n; i += (int)sizeof(midi_mod::Entry)) {
      midi_mod::Entry x;
      memcpy(&x, m + i, sizeof x), midi_told[x.at >> 4][x.at & 15] = x;
    }
    midi_all = false;
  }
  void midi_none() {
    for (auto& v : midi_told)
      for (midi_mod::Entry& x : v) x = {0, 0, EXB_MOD_ONE, 0};
  }
  void from_midi(int from, const uint8_t* d, int n) {
    if (d[1] == midi_mod::kTracks && n >= 4) {
      midi_play = from, midi_tracks = (uint16_t)u16(d + 2), midi_voices = 0;
      for (int t = 0; t < kTracks; ++t) midi_voices |= (uint8_t)((midi_tracks >> t & 1) << kTrackVoice[t]);
      midi_all = midi_due = midi_voices != 0;
      pages::changed();                         // (its knobs' names)
    } else if (d[1] == midi_mod::kWords && n >= 3 + 2 * midi_mod::kPs && d[2] < midi_mod::kVoices) {
      for (int p = 0; p < midi_mod::kPs; ++p) midi_word[d[2]][p] = (uint16_t)u16(d + 3 + 2 * p);
    } else if (d[1] == midi_mod::kNotes && n >= 4) {
      for (int t = 0; t < kTracks; ++t)
        if (u16(d + 2) >> t & 1) lfo.trigged(kTrackVoice[t]), pump(1u << t, kTrackVoice[t]);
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
    if (hi || midi_due || sc.gliding() || sc.mn || learn.moves() || pad.busy() || rytm.busy() || feed_fx.busy()) return true;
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
    lfo_dirty = scene_dirty = fx_dirty = lfo_locked = scene_locked = fx_locked = false;
    lfo.clear();
    sc.clear_all();
    for (int i = 0; i < hi; ++i) e[i].held = false;
    int n = get(KEY_LFO, sizeof rec, &own);
    if (n == -2) return void(loaded = false);   // EXB_EV_PROJECT comes when they are in (the effects play on till then)
    loaded = true;
    if (n > 0 && rec[0] > kLfoVersion) lfo_locked = own;
    else take_lfos(rec, n, lfo.set);
    n = get(KEY_SCENE, sizeof rec, &own);
    if (n > 0 && rec[0] > kSceneVersion) scene_locked = own;
    else if (int fader; take_scenes(rec, n, &sc, &fader) && fader <= kFaderMax && fader != sc.fader) sc.glide(fader, kSmoothMs, ms(st));
    pad.clear_all(), pad.dirty = xy_locked = false;
    n = get(KEY_XY, sizeof rec, &own);
    if (n > 0 && rec[0] > kXyVersion) xy_locked = own;
    else take_pad(rec, n, pad.s, &pad.hold);
    n = get(chains::KEY_FX, sizeof rec, &own);
    if (n > 0 && rec[0] > chains::kFxVersion) fx_locked = own;
    chains::take(rec, n), chains::take_edited();
    if (!learn_read) read_learn();
    sc.swapped = false, sc.upper = sc.played >= kFaderMax / 2 + 1;
    uint8_t mode;
    sc.qp_mode = exb_rec_get(1, BOX_QPERF, &mode, 1) == 1 && mode <= kQpAlways ? mode : (int)kQpMutedOnly;
  }
  void read_learn() {                           // once: a project change must not forget where the controllers stand
    const int n = exb_rec_get(1, BOX_LEARN, rec, sizeof rec);
    if (n == -2) return;
    learn_read = true;
    if (n > 0 && rec[0] > kLearnVersion) learn_locked = true;
    for (int k = 0; !learn_locked && n >= 4 && k < rec[1] && k < kRoutes && 4 + (k + 1) * (int)sizeof(Route) <= n; ++k) {
      Route x;
      memcpy(&x, rec + 4 + k * sizeof(Route), sizeof x);
      if (Learn::ok(x)) learn.add(x);
    }
    learn.dirty = false, learn.last = -1;
  }
  void save() {
    if (!loaded) return;
    if (lfo_dirty && !lfo_locked) lfo_dirty = !put(KEY_LFO, put_lfos(lfo.set, rec));
    if (scene_dirty && !scene_locked) scene_dirty = !put(KEY_SCENE, put_scenes(sc, rec));
    if (pad.dirty && !xy_locked) pad.dirty = !put(KEY_XY, put_pad(pad.s, pad.hold, rec));
    if (chains::take_edited()) fx_dirty = true;
    if (fx_dirty && !fx_locked) fx_dirty = !put(chains::KEY_FX, chains::put(rec));
    if (learn.dirty && learn_read && !learn_locked) {
      rec[0] = kLearnVersion, rec[1] = (uint8_t)learn.n, rec[2] = rec[3] = 0;
      memcpy(rec + 4, learn.r, (size_t)learn.n * sizeof(Route));
      learn.dirty = exb_rec_put(1, BOX_LEARN, rec, 4 + learn.n * (int)sizeof(Route)) != 0;
    }
  }
  void live(const exb_step* st, bool again) {   // the box's kit, or its project, may have changed
    struct exb_live l;
    const int k = exb_live(&l) == 0 && l.kit != 0x3FFF ? l.kit : -1;
    if (!again && k == kit && loaded) return;
    if (k != kit && kit >= 0 && k >= 0) kit_ms = ms(st) | 1;
    pad.leave(sc, ms(st));                      // (first: it puts the old kit's fader back)
    kit = k, edit_side = -1;
    load(st);
    rytm.went_over(ms(st)), rytm.forget_out();  // (the new kit has macros of its own: a controller's go there again)
    for (int i = 0; i < hi; ++i)
      if (kind_of(e[i].t) == kRytm) e[i].o = -1;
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
  void qp_mode(uint8_t mode) {
    if (mode != sc.qp_mode) sc.qp_mode = mode, exb_rec_put(1, BOX_QPERF, &mode, 1);
  }
  bool any_held() const {
    for (int i = 0; i < hi; ++i)
      if (e[i].t && e[i].held) return true;
    return false;
  }
  bool edit_msg(int from, const uint8_t* d, int n);   // (scene_edit.h) false: none of its
  uint32_t next_seed() { return seed = seed * 1664525u + 1013904223u; }
  void lfo_msg(int from, const uint8_t* d, int n) {
    const int i = d[2];
    if (d[1] == 'K') {
      if (i <= 12 && i != selected) selected = i, ++selections, pages::changed();
      return;
    }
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
        Lfos::preset(&s, d[3], next_seed());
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
    if (edit_msg(from, d, n)) return;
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
        if (n >= 3 && d[2] <= kQpAlways) qp_mode(d[2]);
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

  // ---- the effects' settings (effect_feed.h)
  void fx_msg(const uint8_t* d, int n, bool box) {
    if (d[1] == 'G' && box) feed_fx.granted(d[2]);
    else if (d[1] == 'N' && box) feed_fx.ask_again();
    else if (d[1] == 'B' && box && n >= 7 && d[2] < 2) core::ui::send_fx_is(d[2], d[3], d[4] != 0), chains::filter_is(d[2], d[5], d[6]), pages::changed();
    else if (d[1] == 'M' && box) chains::off_main_is(d[2]), pages::changed();
    else if (d[1] == 'S')
      for (int k = 2; k + 3 <= n; k += 3) chains::set(d[k], d[k + 1], d[k + 2]), pages::changed();
    if (d[1] == 'G' && box) look = d[2] >= req::kInsert && d[2] < req::kInsertBus ? d[2] - req::kInsert
                                     : d[2] >= req::kTrackOut && d[2] < req::kTrackOut + kTracks ? d[2] - req::kTrackOut : kTracks;
  }
  void to_effects() {
    feed_fx.send(kTrackVoice, [](int inst, int q, int v) { return exb_send(inst, EXB_EV_PARAM, q, v, nullptr, 0, 0) == 0; });
    feed_fx.tell_mod(eq_moved, sends_moved, tell);
  }
  uint32_t to_amps(const exb_step* st) {        // the captures of the AMP slots (captures.h); when it wants the next step
    captures::Target t[captures::kInsts];
    for (int k = 0; k < captures::kInsts; ++k) t[k] = feed_fx.target(k);
    const uint32_t wait = captures::step(ms(st), t, kTrackVoice, !feed_fx.dirty, [&](int c, int s) {
      const int v = chains::knob(c, 6 * s + 1), k = at[tid(kIns, c, 4 * s)];
      return k ? v * e[k - 1].s / EXB_MOD_ONE + e[k - 1].o : v;   // as LFO and MORPH move it
    });
    if (captures::take_changed()) pages::changed();
    return wait;
  }
  void pump(uint32_t tracks, int voice) {
    feed_fx.trig(tracks, voice, kTrackVoice, [](int inst, int note) { exb_send(inst, EXB_EV_TRIG, note, 100, nullptr, 0, 0); });
  }

  // ---- MIDI learn
  void learn_page(int from, int op, int what) {
    static const char* const k[learn_msg::kWhats] = {"fader", "a", "b"};
    if (op == learn_msg::kArm && what < learn_msg::kWhats) learn.arm_for(k[what], (int)strlen(k[what]), true);
    else if (op == learn_msg::kStop) learn.waiting = false;
    else if (op == learn_msg::kClear && !learn_locked)
      while (learn.clear(learn.n - 1)) {}
    learn_msg::State s = {};
    s.waiting = (uint8_t)(learn.waiting ? learn.arm.what + 1 : 0);
    s.last = (uint8_t)(learn.last >= 0 ? learn.r[learn.last].what + 1 : 0);
    s.locked = learn_locked, s.n = (uint8_t)learn.n, s.qperf = (uint8_t)sc.qp_mode;
    for (int i = 0; i < learn.n; ++i)
      if (learn.r[i].what < learn_msg::kWhats) s.route[learn.r[i].what] = {1, learn.r[i].cc, learn.r[i].ch};
    uint8_t o[2 + sizeof s] = {'M', 'I'};
    memcpy(o + 2, &s, sizeof s);
    answer(from, o, sizeof o);
  }
  void midi(uint32_t b, const exb_step* st) {
    const int src = (int)(b >> 24), port = src == 0x7D ? 0 : src < 0x7D ? src + 1 : -1;
    const bool learning = learn.waiting;
    int i;
    float v;
    if (!port && (b & 0xF0) == 0xB0 && (b >> 8 & 127) == 120) kill_fx(ms(st));   // All Sound Off, on any channel: STOP STOP sends it on 13
    if (!learn.midi(port, (uint8_t)b, (uint8_t)(b >> 8), (uint8_t)(b >> 16), &i, &v)) return;
    if (learning && !learn.waiting) {
      char l[80];
      Text o(l, sizeof l);
      if (learn.last < 0) o.s("learn: ").d(kRoutes).s(" routes already: not learned");
      else o.s("learn: "), learn.line(learn.last, o);
      exb_log(l);
    }
    if (i < 0 || !learn.take(i, v, sc.src != kLearn || any_held())) return;
    const int what = learn.r[i].what;
    if (what == kFader) moved(sc.move(learn.fader(i), kLearn, kSmoothMs, ms(st)));
    else if (what == kTarget || v >= kScenes) return;                  // (a target's offset comes with each tick)
    else if (what == kA ? sc.set_ab((int)v, sc.b) : sc.set_ab(sc.a, (int)v)) scene_dirty = true;
  }

  // ---- the console's lines
  static bool begins(const char* l, int n, const char* w) {   // the word alone, or with a '='
    const int k = (int)strlen(w);
    return n >= k && !memcmp(l, w, (size_t)k) && (n == k || l[k] == '=');
  }
  void say(int to, Text& o) {
    if (to != kToPage) return answer(to, o.b - 2, o.n + 2);
    if (refused) memcpy(why, o.b, (size_t)o.n + 1);
    web::log(o.b, o.n);
  }
  Text& no(Text& o) { return refused = true, o; }   // what is said in `o` is why the line did nothing
  void cannot(Text& o, const char* what, const char* l, int n, const char* use) {
    no(o).s(what).s(": cannot \"");
    for (int i = 0; i < n && i < 60; ++i) o.c(l[i]);
    o.s("\" (").s(use).c(')');
  }
  bool line(int from, const char* l, int n, const exb_step* st) {   // false: no line of this service's
    refused = false;
    char m[2 + kLineMax + 1] = {dpy::kLine, 1};
    Text o(m + 2, kLineMax + 1);
    if (begins(l, n, "xy")) {
      const Pad::Said r = n == 2 ? Pad::kState : pad.command(l + 3, n - 3, sc, ms(st));
      moved(pad.moved), pad.moved = false;
      if (r == Pad::kQuiet) return true;
      if (r == Pad::kState) pad.state(o, xy_locked);
      else cannot(o, "xy", l, n, "xy=pos:X:Y | up | set:x|y:SLOT:TARGET:DEPTH | clear:x|y:SLOT | hold:0|1");
      say(from, o);
    } else if (begins(l, n, "scene")) {
      scene_line(from, l, n, ms(st), o, m);
    } else if (begins(l, n, "lfo")) {
      lfo_line(from, l, n, o);
    } else if (n == 6 && begins(l, n, "killfx")) {
      kill_fx(ms(st)), o.s("send FX: all sound off"), say(from, o);
    } else if (n > 4 && l[3] == '=') {
      return fx_line(from, l, n, o);
    } else if (begins(l, n, "learn")) {
      if (n > 5 && !learn.command(l + 6, n - 6)) {
        cannot(o, "learn", l, n, "learn=fader|a|b|NAME[:DEPTH] | clear:N | off");
        return say(from, o), true;
      }
      o.s("learn: ").d(learn.n).s(learn.n == 1 ? " route" : " routes");
      if (learn.waiting) o.s(", waiting for a CC");
      if (learn_locked) o.s(" (FILE LOCKED: NEWER)");
      for (int i = 0; i < learn.n; ++i) {       // as many to a message as fit whole
        char one[64];
        Text x(one, sizeof one);
        learn.line(i, x);
        if (o.n + 2 + x.n > kLineMax) say(from, o), o = Text(m + 2, kLineMax + 1), o.s("learn");
        o.s(i ? ", " : ": ").s(one);
      }
      say(from, o);
    } else {
      return false;
    }
    return true;
  }
  // The web page's console (../../web/README.md, "The channel"): the answer goes to the log, a refusal back too
  void page(const web::Msg& m, const exb_step* st) {
    if (m.kind == web::kQuery) return (void)web.result(m, 404, "Modulation has no such path");
    if (m.kind == web::kSubscribe && m.n > 9 && !memcmp(m.text, "spectrum ", 9)) show_web.spec.pick(m.text + 9, m.n - 9);
    if (show_web.topics.take(m) || m.kind != web::kCommand) return;
    if (web.busy() && why[0]) return (void)web.result(m, 503, "busy, try again");   // (a refusal's words are still on their way)
    why[0] = 0;
    if (!line(kToPage, m.text, m.n, st)) return (void)web.result(m, 400, "not a command of Modulation's");
    show_web.soon_ms = (ms(st) + 40) | 1, show_web.again_ms = (ms(st) + 250) | 1;   // the page sees its own click at once, as upstream's
    web.result(m, refused ? 409 : 200, why), web.pump();   // (at once: `why` is free again for the next one)
  }

  bool fx_line(int from, const char* l, int n, Text& o);
  void scene_line(int from, const char* l, int n, uint32_t now, Text& o, char* m);   // (scene_line.h; m: what o is in)

  // ---- the XY page
  static uint32_t hash(const void* p, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; ++i) h = (h ^ ((const uint8_t*)p)[i]) * 16777619u;
    return h;
  }
  static void copy(char* to, int cap, const char* from) { Text(to, cap).s(from); }
  int voice_inst(int v) const {                 // the machine it plays, -1 none
    int inst = plays[v];
    for (int t = 0; inst < 0 && t < kTracks; ++t)
      for (int k = 0; kTrackVoice[t] == v && inst < 0 && k < kParts; ++k) inst = g[t][k].first;
    return inst;
  }
  // A voice whose track is on the MIDI machine has no instance: its knobs' names are upstream's core/ui/page_lfo.cpp's (kMidi)
  bool voice_midi(int v) const { return midi_voices >> v & 1 && voice_inst(v) < 0; }
  bool voice_plays(int v) const { return voice_inst(v) >= 0 || voice_midi(v); }
  uint32_t voice_used(int v) const {            // the Ps its machine has a name for, a bit each; all when it has none, or is none
    const int inst = voice_inst(v);
    uint32_t m = 0;
    exb_param x;
    for (int p = 0; inst >= 0 && p < kVoiceParams; ++p) {
      if (exb_param_info(inst, p, &x) != 0 || x.mod == EXB_MOD_OFF || !x.name[0]) continue;
      char own[EXB_NAME_MAX + 1] = {}, number[8];
      memcpy(own, x.name, EXB_NAME_MAX), Text(number, sizeof number).c('P').d(p + 1);
      if (strcmp(own, number)) m |= 1u << p;
    }
    return m ? m : (1u << kVoiceParams) - 1;
  }
  float base(Tid t) const {                     // what a voice's P or an effect's knob is at, in steps; 64 where that is not known here
    if (const int k = kind_of(t), i = index_of(t), p = param_of(t); k == kIns && !moved_eq(t)) {
      return (float)chains::knob(i, chain_at(p));
    } else if (k == kIsnd) {
      return (float)core::ins::send_knob(i, p);
    } else if (k == kMfx) {                     // LEV, the master's slots' MIX, the buses'
      return (float)(!p ? chains::knob(chains::kGlobal, 2) : chains::knob(p < 5 ? 11 + ((p - 1) >> 1) : 8 + ((p - 5) >> 1), 5 + 6 * ((p - 1) & 1)));
    }
    if (is_effect(kind_of(t))) {
      float at = -1.0f;
      if (moved_eq(t)) {                        // insert.cpp set_eq_bw
        const int inst = fx.fx[index_of(t) - 8], b = inst < 0 ? -1 : exb_param_value(inst, kFxBase), w = inst < 0 ? -1 : exb_param_value(inst, kFxWidth);
        if (b < 0 || w < 0) return 0.0f;
        return (float)(param_of(t) == 8 ? b : b + w >= 127 ? 0 : 127 - b - w);
      }
      places(fx, kTrackVoice, t, [&](int inst, int q, int by) {
        const int v = at < 0 ? exb_param_value(inst, q) : -1;
        if (v >= 0) at = (float)v / (float)(1 << by);
      });
      return at < 0 ? 64.0f : at;
    }
    if (kind_of(t) == kV && voice_midi(index_of(t))) return (float)midi_word[index_of(t)][param_of(t)] / 128.0f;
    const int inst = kind_of(t) == kV ? voice_inst(index_of(t)) : -1, v = inst >= 0 ? exb_param_value(inst, param_of(t)) : -1;
    return v >= 0 ? (float)v / 128.0f : 64.0f;
  }
  void voice_name(int v, int p, char* b, int cap) {   // a voice's P by the machine it plays: its service's own name for it
    const int inst = voice_inst(v);
    exb_param x;
    Text o(b, cap);
    if (inst >= 0 && exb_param_info(inst, p, &x) == 0) {
      for (int i = 0; i < EXB_NAME_MAX && x.name[i]; ++i) o.c(x.name[i]);
    } else if (voice_midi(v) && p < midi_mod::kPs) {
      static const char kMidi[midi_mod::kPs][5] = {"DST", "CHAN", "BANK", "SBNK", "PROG", "PB", "AT", "MW",
                                                      "VAL1", "VAL2", "VAL3", "VAL4", "SEL1", "SEL2", "SEL3", "SEL4"};
      o.s(kMidi[p]);
    } else {
      o.c('P').d(p + 1);
    }
  }
  // What the screens call a target's parameter now, which is not a voice's: the Rytm's own by the track's machine, the effects'
  // by their TYPE, as upstream's lfo::param_name: "CUT" of a send FX, "ACUT" of slot A, "QHPF" of the POST EQ, "STHR" of the
  // SIDECHAIN; "-" and "A-": the TYPE has no such knob
  void param_label(Tid t, Text& o) const {
    const int i = index_of(t), p = param_of(t);
    if (is_remote(kind_of(t))) {
      rytm.param_label(t, o);
    } else if (kind_of(t) == kFx) {
      const int type = core::fx::control.knob[i][0];
      const char* l = chains::fx_label(type, p);
      exb_param x;
      if (l) o.s(l);
      else if (type >= send_names::kFirstUser && fx.plugin[i] >= 0 && exb_param_info(fx.plugin[i], p, &x) == 0) plugin_name(x, p, o);
      else o.c('-');
    } else if (kind_of(t) == kIns) {
      using namespace core::ins;
      const int s = p >> 2 & 1, type = control.type[i][s];
      const char* l = p >= 12 ? core::sc::label(sc_mode(i), p - 12) : p >= 8 ? eq_labels().label[p - 8] : type ? labels(type).label[p & 3] : "-";
      o.c(p >= 12 ? 'S' : p >= 8 ? 'Q' : "AB"[s]);
      for (int k = 0; l[k] && k < (p >= 8 ? 3 : 4); ++k) o.c(l[k]);
      if (!l[0]) o.c('-');
    } else {
      param_name(t, o);
    }
  }
  static void plugin_name(const exb_param& x, int p, Text& o) {   // as its service calls it; "P<n>" is none
    char own[EXB_NAME_MAX + 1] = {}, number[8];
    memcpy(own, x.name, EXB_NAME_MAX), Text(number, sizeof number).c('P').d(p + 1);
    if (!own[0] || !strcmp(own, number)) return (void)o.c('-');
    for (int k = 0; own[k] && k < 4; ++k) o.c(own[k]);
  }
  void names() {                                // the picker's
    for (int v = 0; v < 8; ++v)
      for (int p = 0; p < 16; ++p) voice_name(v, p, view.vl[v][p], sizeof view.vl[v][p]);
    for (int f = 0; f < 2; ++f)
      for (int p = 0; p < 4; ++p) { Text o(view.fl[f][p], sizeof view.fl[f][p]); param_label(tid(kFx, f, p), o); }
    for (int c = 0; c < 13; ++c)
      for (int p = 0; p < 12; ++p) { Text o(view.il[c][p], sizeof view.il[c][p]); param_label(tid(kIns, c, p), o); }
    for (int t = 0; t < kTracks; ++t)
      for (int p = 0; p < 8; ++p) { Text o(view.rl[t][p], sizeof view.rl[t][p]); param_label(tid(kRs, t, 9 + p), o); }
  }
  void compose() {                              // the view as it is now
    view.valid = 1, view.hold = pad.hold, view.touching = pad.touch, view.active = pad.on(), view.locked = xy_locked;
    view.x = (unsigned short)pad.at[0], view.y = (unsigned short)pad.at[1];
    for (int t = 0; t < kTracks; ++t) {
      view.tm[t] = 2;                           // a stock machine, unless a service plays the track
      for (const Group& x : g[t])
        if (x.first >= 0) view.tm[t] = 1;
      if (midi_tracks >> t & 1) view.tm[t] = 1;
    }
    for (int a = 0; a < kAxes; ++a)
      for (int i = 0; i < kSlots; ++i) {
        const Slot& x = pad.s[a][i];
        sidecar_xy_slot_t& y = view.s[a][i];
        memset(&y, 0, sizeof y);
        y.depth = x.depth;
        if (!x.t) continue;
        Text n(y.name, sizeof y.name), l(y.label, sizeof y.label);
        Pad::target_name(x.t, n);
        if (x.t == kMorphT) { l.s(y.name); continue; }
        if (kind_of(x.t) != kV) { prefix_name(x.t, l), param_label(x.t, l.c(':')); continue; }
        char p[EXB_NAME_MAX + 1];
        voice_name(index_of(x.t), param_of(x.t), p, 5);
        prefix_name(x.t, l), l.c(':').s(p);
      }
    view.gen = hash(&view, offsetof(sidecar_xy_view_t, gen));
  }
  void compose_morph();                         // MORPH's (scene_line.h)
  void show(const exb_step* st) {
    if (display < 0) return;
    const uint32_t now = ms(st);
    int budget = kViewBytes;
    if (wants.xy && !sending && now - view_ms >= (wants.xy == 1 ? kViewMs : kTileMs)) {
      if (wants.xy_picking < 0) named = false;
      else if (!named || now - names_ms >= kNamesMs) named = true, names_ms = now, names();
      compose(), sending = true, view_ms = now;
    }
    if (wants.xy && sending && feed.send(display, view, budget)) sending = false;
    if (wants.wants(dpy::kInserts)) {
      if (!ins_making && !ins_sending && now - ins_ms >= kFxMs) ins_making = true, ins_ms = now;
      if (ins_making && compose_ins()) ins_making = false, ins_sending = true;
      if (ins_sending && ins_feed.send(display, ins_view, budget)) ins_sending = false;
    }
    if (wants.wants(dpy::kMaster)) {
      if (!mfx_sending && now - mfx_ms >= kFxMs) compose_mfx(), mfx_sending = true, mfx_ms = now;
      if (mfx_sending && mfx_feed.send(display, mfx_view, budget)) mfx_sending = false;
    }
    if (!wants.wants(dpy::kMorph)) return;
    if (!morph_sending && now - morph_ms >= kViewMs) compose_morph(), morph_sending = true, morph_ms = now;
    if (morph_sending && morph_feed.send(display, morph_view, budget)) morph_sending = false;
  }
  uint32_t view_wake() const {                  // microseconds to the next look at what the pages show, ~0 none is up
    if (display < 0) return ~0u;
    return wants.xy == 1 || wants.wants(dpy::kMorph) ? kViewMs * 1000 : wants.wants(dpy::kInserts) || wants.wants(dpy::kMaster) ? kFxMs * 1000 : wants.xy ? kTileMs * 1000 : ~0u;
  }
  void want(int from, const uint8_t* d, int n) {
    dpy::Wants w;
    if (n != 2 + (int)sizeof w) return;
    memcpy(&w, d + 2, sizeof w);
    if (from != display || w.serial != wants.serial) feed.reset(), morph_feed.reset(), ins_feed.reset(), mfx_feed.reset();
    if (w.wants(dpy::kInserts) != wants.wants(dpy::kInserts)) ins_ms = 0u - kFxMs, ins_making = ins_sending = false, ins_at = 0;
    if (w.wants(dpy::kMaster) != wants.wants(dpy::kMaster)) mfx_ms = 0u - kFxMs, mfx_sending = false;
    if (w.xy != wants.xy || w.xy_picking != wants.xy_picking) view_ms = 0u - kTileMs, named = false;
    if (w.wants(dpy::kMorph) != wants.wants(dpy::kMorph) || w.morph_top != wants.morph_top) morph_ms = 0u - kViewMs;
    display = from, wants = w;
  }

  // One of the mod's instances was trigged: a voice's, when it is in a Rytm track's request. A machine granted since its
  // request was last looked up is found by asking.
  void trigged(int inst) {
    for (int t = 0; t < kTracks; ++t)
      for (const Group& x : g[t])
        if (x.first >= 0 && inst >= x.first && inst < x.first + x.count) return note(t, inst);
    for (int t = 0; t < kTracks; ++t)
      for (int p = 0; p < kParts; ++p) {
        int first, n;
        if (exb_part(t, p, &first, &n) == 0 && inst >= first && inst < first + n) return note(t, inst);
      }
  }
  void note(int track, int inst) {
    const int voice = kTrackVoice[track];
    plays[voice] = inst, lfo.trigged(voice), pump(1u << track, voice);
  }

  void step(const exb_step* st);                // (after page_state.h, whose instance it is)
};
}  // namespace

#include "page_state.h"
#include "scene_edit.h"
#include "scene_line.h"
#include "fx_view.h"
#include "web_status.h"

namespace {
void Mod::step(const exb_step* st) {
  if (it != this) it = this, pages::begin(), mod_pages::library.begin(page_codes::kMaster);
  if (!asked) asked = exb_trigs(1) == 0;
  if (!loaded && !ticked) live(st, true);     // the first step: the records may be in already
  catch_up(st);
  for (uint32_t i = 0; i < st->n_events; ++i) {
    const exb_event& v = st->events[i];
    const uint8_t* d = (const uint8_t*)v.data;
    if (pages::event(v) || (v.type == EXB_EV_MSG && (pages::msg(v.a, d, v.n) || mod_pages::from_library(v.a, d, v.n)))) continue;
    if (v.type == EXB_EV_GRANT) mod_pages::library.grants();
    if (v.type == EXB_EV_DONE && captures::done(v.a, (int)v.b, (int)v.n)) continue;
    if (v.type == EXB_EV_MSG && meter(v.a, d, (int)v.n)) continue;
    if (v.type == EXB_EV_MSG && captures::answer(v.a, d, (int)v.n)) continue;
    if (v.type == EXB_EV_WEB) {
      show_web.topics.event(v);
      if (web::Msg m; web.take(v, &m)) page(m, st);
      continue;
    }
    if (v.type == EXB_EV_TRIGGED) trigged(v.a);
    else if (v.type == EXB_EV_PROJECT) rytm.project(ms(st)), live(st, true);
    else if (v.type == EXB_EV_LIVE) save(), live(st, false);
    else if (v.type == EXB_EV_MIDI) midi((uint32_t)v.b, st);
    else if (v.type == EXB_EV_MSG && v.n >= 3 && d[0] == dpy::kLine && d[1] == 1) line(v.a, (const char*)d + 2, (int)v.n - 2, st);
    else if (v.type == EXB_EV_MSG && v.n >= 3 && d[0] == dpy::kWants && d[1] == 1) want(v.a, d, (int)v.n);
    else if (v.type != EXB_EV_MSG || v.n < 3) {
      if (v.type == EXB_EV_MSG && v.n == 2 && d[0] == 'M') scene_msg(v.a, d, 2, st);
      else if (v.type == EXB_EV_MSG && v.n == 2 && d[0] == 'B' && d[1] == 'R' && v.a != 0x3FFF) {   // Library: an import wrote the records
        if (!learn.n && !learn.dirty && !learn_locked) learn_read = false;   // (the controllers too, where there were none)
        live(st, true);
      }
    } else if (d[0] == kRytmMsg) {
      if (v.a == 0x3FFF && d[1] == 1 && d[2] == kOpBox) {
        if (v.n > 3 && d[3]) notes = false, feed_fx.ask_again();   // a new link: the mod has forgotten what it was told
        rytm.box(d + 3, (int)v.n - 3, ms(st));
      }
    } else if (d[0] == midi_mod::kOp && v.a != 0x3FFF) from_midi(v.a, d, (int)v.n);
    else if (d[0] == 'L') lfo_msg(v.a, d, (int)v.n);
    else if (d[0] == 'M' && d[1] == 'I') learn_page(v.a, d[2], v.n > 3 ? d[3] : 0);
    else if (d[0] == 'M') scene_msg(v.a, d, (int)v.n, st);
    else if (d[0] == 'I') fx_msg(d, (int)v.n, v.a == 0x3FFF);
    else if (d[0] == 'N' && d[2]) lfo.trigged(-1), pump(v.n >= 5 ? d[3] | (uint32_t)d[4] << 8 : 0, -1);
  }
  moved(pad.moved), pad.moved = false;        // (a kit change under the finger)
  save();
  if (!ticked || st->now_us - last_us >= 900) tick(st);
  show(st);
  const bool knob = sc.src == kQperf && ms(st) - sc.qp_ms < mod_pages::kKnobMs;
  mod_pages::lfo.frame = playing ? mod_pages::kPlaying : mod_pages::kStill;
  mod_pages::morph.frame = playing && !knob ? mod_pages::kPlaying : mod_pages::kStill;
  pages::step(st->now_us);
  mod_pages::library.shown(core::master::on()), mod_pages::library.step();
  save();                                     // (an arrow held)
  const bool leased = chains::end_mons(ms(st));
  to_effects();
  ask_notes();
  idle = !busy();
  uint32_t wait = pages::due(st->now_us);
  if (mod_pages::library.owes() && wait > 10000) wait = 10000;
  if (!idle || sending || morph_sending || ins_making || ins_sending || mfx_sending) wait = wait < 500 ? wait : 500;   // the next pass, a millisecond from this one
  else if (view_wake() < wait) wait = view_wake();
  if (const uint32_t amps = to_amps(st); amps < wait) wait = amps;
  if (const uint32_t w = web_step(st); w < wait) wait = w;
  if (leased && wait > 100000) wait = 100000;
  web.pump();                                   // (before this step's wake: there is one)
  if (web.busy() && wait > web::kAgainUs) wait = web::kAgainUs;
  if (wait != ~0u) exb_wake(wait);
}

void* make(const exb_make* m) {
  Mod* x = (Mod*)exb_alloc(sizeof(Mod));        // zeroed
  if (x) x->init(m->rate);
  return x;
}
void step(void* inst, const exb_step* s) { static_cast<Mod*>(inst)->step(s); }
void draw(void*, const struct exb_canvas* c) { pages::draw(c); }   // beside the steps

const exb_control kControl = {EXB_IF, nullptr, make, step, draw, nullptr};

}  // namespace

EXB_DESC = {.name = "MODULATION", .version = 1, .kind = EXB_KIND_CONTROL, .queue = 64, .inst_bytes = sizeof(Mod) + 64};
EXB_PORTS = {};
EXB_PARAMS = {{.name = "NONE", .def = 0, .mod = EXB_MOD_OFF, .hi = 16383}};
EXB_ENTRY { return &kControl; }
