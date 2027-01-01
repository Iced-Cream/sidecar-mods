// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/library_svc.cpp - LIBRARY, the control service that keeps what the project plays from the card (port
// plan WP5.2, D13): the three POOL lists (pools.h), and which of their samples are in expander-core's BOX POOL for the
// voices that have them (voices.h). It is the control blob of the request req::kLibrary (common/requests.h), one
// instance for the mod. Its first start with a 0.5.3 card moves that card's folders into the shared folder and its settings
// into the mod's own (D10); a project's pool lists in those become its records when it is first opened (old_lists.h), and so do its patterns, its kits'
// settings and its songs (old_settings.h).
//
// Its files are known by their content, from an index of the card's shared folder (index.h).
// An INSTRUMENTS row's .sfz, its samples and its regions for MULTISAMPLE: instruments.h.
// A WAVETABLES row's file worked out into the levels WAVETABLE plays: tables.h, levels.h.
// CHOP's slice maps, the instruments of a sample's slices, their edits and files: slices.h, slicefile.h.
// The project's JUNO and 6-OP FM presets, and the card's: presets.h.
// Project bundles, the loaded project with its files as one .sidecar.zip: bundles.h, bundlefile.h.
// Which plugin each user slot plays, U1..U5 and UFX1..UFX4, and the plugins installed for them: user_slots.h, known_plugins.h. Their
// knobs, for the Rytm: user_knobs.h. Their presets on the card: user_presets.h.
// The multitrack recorder and the playback of its takes, with the RECORDER service for their audio: recorder.h, takes.h.
// The sampler, one take into a sample with its slices, with RECORDER too: sampler.h, takedsp.h.
// The sample editor, its live play and MAKE WT: sedit_live.h.
// Its pages on the box's screen: pages.h (SIDECAR and SYSTEM: status_page.h, REC: rec_page.h, USER SLOTS:
// slots_page.h, SAMPLE and AUTO: samp_page.h, POOL: lists_page.h, PROJECT: project_page.h, CHOP: chop_page.h, WEB UI: pair_page.h, MIDI: midi_page.h, MENU and KEYS: menu_page.h).
// The card's speed test: sdtest.h.
// The card in the Rytm's own sample browser, and LOAD TO PROJ there: box_browser.h.
//
// Messages (EXB_EV_MSG, 7-bit bytes but for text; u14 is two bytes and n5 five, low first; a row is upstream's
// pool_slot, bank * 127 + 1..127, 0 none; a code is bank * 128 + row):
//   from the mod or another service of the mod, answered to the asker the same way:
//     'P' 'C' text                 a console line of upstream's POOL, "pool=smp:set:A010:/Samples/kick.wav"
//                                  (docs: ../README.md) -> 'P' 'A' its answer, "pool: smp A010 ...: SET"
//                                  "chop=..." too, upstream's words for CHOP's editor. V is the track, 0..11. An edit is
//                                  answered when it is done: "chop: ok" or "chop: refused"
//                                  "juno=..", "fm=..", "preset=..": the presets' words. "save" is answered once the voice is heard
//     'P' 'G' list u14 code        what a row holds -> 'P' 'G' list, u14 code, type (pools.h Type), state (card::State),
//                                  voices that have it, 1 when seen playing, its name
//     'P' 'N' list u14 code        the names of a list from this row on -> 'P' 'N' list, u14 code, u14 where the next
//                                  piece starts (0x3FFF: this was the last), then each row before that that holds
//                                  something: u14 code, type, its name's length, its name. list 3 and 4 are JUNO's and
//                                  6-OP FM's presets, a code their row, which is PAT; none at all: PAT picks the built-ins
//     'P' 'E' list, bank           from the mod: the names of a bank for the Rytm's own pages (row_names.h)
//   to the mod and to Play:
//     'P' 'Q' track, list, u14 first, u14 last    to Play: the track's last quick load, which FILL starts from (bank_list.cpp)
//     'P' 'S' lists                the lists that changed, a bit each (3 JUNO's presets, 4 FM's): rows shown are to be asked for
//                                  again
//     'U' 'S' slot, state, u16 version, u16 tag, 32 bytes, label, name     (little endian; a text is its length and its bytes)
//                                  what a user slot plays, slot 0..4 U1..U5, 5..8 UFX1..UFX4: each when a project opens, and each
//                                  that changes. state 0 nothing, 1 the service with this sha256, to be offered by it with this
//                                  version and label, 2 a plugin that is not installed (no sha256). tag: a machine's fingerprint
//                                  (0.5.3's sound tag, rmp_plugin_fp), an effect's (what a kit names it by, fx_tag)
//   from the mod, about the user slots:
//     'U' 'G'                      all of them again, 'U' 'S' for each
//     'U' 'R' slot, state, the sha256's first 4 bytes     what became of the offer: 1 it runs, 2 the card's library does not have
//                                  it, 3 it was refused or shed for good, 0 none of these: for the page
//     'U' 'P' seq, flags, n, n times: slot 1..5, fingerprint's high and low 7 bits, count     what the project's sounds use, from
//                                  its records on (0.5.3's message 0x25 after its version): it decides over what is kept
//     'U' 'T' slot 1..5, fingerprint's high and low 7 bits     a trig's, from a mod that does not send 'U' 'P'
//     'U' 'D' 'U' 'N' 'U' 'L'      what the knobs of a slot's plugin are, its lists' names, the labels that follow its TYPE ->
//                                  'U' 'K', 'U' 'N', 'U' 'L' (../../box/knobs.c, user_knobs.cpp)
//     'U' 'Q' slot, from           the names of its presets -> 'U' 'F' (user_presets.h); Play asks too
//   from the mod, about the recorder ("rec=..", "play=.." and "samp=.." are console lines, 'P' 'C', upstream's words):
//     'R' 'V' voices 1..7 a bit each, voice 8, fx     the voices whose OUT is PRE or POST: a take that begins has them in both
//                                  sides; fx 1: AUDIO IN has the FX return, so its files are named FX_L and FX_R
//     27 on                        what AUDIO IN carries, the answer to a 26: fxin.h
//     'P' 'O' code                 open a page of this service on the box's screen, or close it: 7 REC, 10 SIDECAR, 12 PROJECT, 13 POOL. This and the font, the
//                                  LEDs: pages.h
//     'P' 'T' ...                  what the SIDECAR and SYSTEM pages show of the Rytm's side: status_page.h
//     'P' 'O' 34 track             CHOP's editor for that track, 0..11: chop_page.h
//     'P' 'O' 37 track             SAMPLE EDIT with that track's sample: sedit_page.h
//     'P' 'X' ...                  the Rytm's SRC page of a track is up, and the values on it: src_page.h
//     'P' 'B' ...                  the list that knob A opens there, its keys and turns; and to the mod whether it has files open: bank_list.h
//     'K' ...                      from Play and Modulation: their pages among these, the keyboards' last key, sounding voices: ../common/library_link.h
//     'P' 'Z' ...                  a message in a box on the Rytm's screen: msg_box.h
//     'V' ...                      from a voice and from Play, what sounds, for the picture there: ../common/look.h
//   to and from the mod: 'P' 'D', 'P' 'L'     a folder of the card for the Rytm's browser, and LOAD TO PROJ there: box_browser.h
//   to the mod: 'P' 'W' track, p, u14 value     that track's P1..P16 (p 0..15) is to be set, as a turn of its knob: CHOP's editor, a row picked on the touchscreen.
//                                  One more byte, 1: a row of the list on knob A, for the steps held at its YES if any were
//   to the mod: 'P' 'V' machine    the auto sampler wants its machine, request 33: 1 a 6-OP FM, 2 a JUNO, 0 no more (autosamp.h)
//   to the mod: 'P' 'O' code       a page of Play's or Modulation's is to open over these (../common/page_codes.h; the MENU reaches them): pages.h
//   to and from the mod, for a project bundle (bundles.h): 'I' 'G' and 'I' 'N', which item each pattern and kit is
//   to Play: 'B' 'S'               save what is edited now -> 'B' 'S' bits: 1 not all saved yet, 2 a song take is being recorded
//   to Play and Modulation: 'B' 'R'   the project's records and songs changed: read them again
//   to and from RECORDER, request 30: 'R' 'C' and the others in ../common/rec_msg.h
//   from a voice:
//     'S' 'W' u14 row              it has this row selected, or trigs it (0: none): loaded if it is not, else used now.
//                                  Answered at once with 'S' 'S'; a voice asks again until it is (common/row_slots.h)
//     'S' 'P' u14 slot             it plays this pool slot from now on (0x3FFF: none)
//     'S' 'G' n5 frames            DSP SAMPLE, SAMPLER: so long was it silent, since it last said, because a read came late
//     'J' 'K' k0..k5, u8 pat       JUNO: the box's knobs CUT RES ENV ATK DEC REL are to be set to these, pat's own (+ 0x80: its
//                                  row was edited); answered with the same bytes once they are on their way to the mod
//   to a voice that asked for the row:
//     'S' 'S' u14 row, u14 slot, n5 frames, n5 length, u8 whole     where the row is (0x3FFF: nowhere yet, or no longer),
//                                  and each time that changes. frames: held there; length: the file's. whole 0: only the
//                                  start of a long sample so far, which plays on from the card (exb_pool_fetch); the
//                                  whole one follows in another slot. whole 1 with more length than frames: a sample
//                                  longer than the pool holds (2^22 frames)
//     'S' 'E', 'S' 'H'             DSP SAMPLE, SAMPLER: the sample editor's buffer in place of a row, and its preview (sedit_live.h)
//     'G' 'K' u14 row, u8 kind     what the row is, before 'S' 'S' and when it changes, unless it is what the template
//                                  has there: 0 a file, 1..10 a live source, 11 PAD, 12 BELLS, 13 nothing
//   MULTISAMPLE's (the row little endian; the bytes: ../msamp/msamp_svc.cpp):
//     'M' 'W' u16 row, u8 here     from a voice: it has this row of INSTRUMENTS (0 none), and whether the instrument is with
//                                  it. Answered with 'M' 'A'; a voice asks again until it is
//     'M' 'A' u16 row, u8 state    0 no instrument in the row, 1 it is on its way, 2 the voice has it
//     'M' 'B' 'M' 'S' 'M' 'R' 'M' 'E', 'M' 'X'     an instrument, once all its samples are in the pool; taken back
//   WAVETABLE's (a code little endian; the tables are slots of this instance's own pool):
//     'W' 'W' u16 a, u16 b, u8 slots     from a voice: the rows it has as table A and B, codes (0: none, or a B that cannot be
//                                  heard), and the slots it plays, a bit each: those stay. Answered with 'W' 'T' for a, always,
//                                  and for b; a voice asks again until both are there
//     'W' 'T' u16 code, u8 kind, u8 id     what the row is: 0 nothing, 1 the built-in `id`, 2 a table on its way, 3 the table
//                                  in pool slot `id`, 4 a file that is no table. Also when a table it has is ready
//     'W' 'N' u8 slots             a row or a slot changed: what the voice was told of tables no longer counts, and these slots,
//                                  a bit each, are another table's from now on
//   CHOP's (the row little endian; the bytes: ../chop/chop_svc.cpp):
//     'C' 'R' u16 row, u32 id      from a voice: it has this row of SAMPLES, and that map for it (0 none). It asks again until
//                                  it is answered with a map or 'C' 'K'
//     'C' 'T' u32 frames           from a voice: a LAZY tap
//     'C' 'O', 'C' 'H'             to and from a voice while the editor's page shows it: the sample's outline, the playheads
//     'C' 'B' 'C' 'S' 'C' 'E'      the row's map, and again after each edit to every voice that has it; 'C' 'K' the voice has it
//                                  already, or there is none (GRID 16); 'C' 'X' maps are to be dropped
//     'C' 'A', 'C' 'L'             an audition; LAZY starts, ends or is tapped
//   JUNO's and 6-OP FM's, who 'J' or 'F' (the bytes: ../common/preset_list.h):
//     who 'W'                      from a voice: a piece of the project's list, asked until it has the whole -> who 'L'
//     who 'U' u8 by_hand           the list is another now: 1 by an edit, 0 as the project's own was read
//     who 'Q'                      what do you play -> 'J' 'V' pat, k0..k5 or 'F' 'V' pat: only from a machine that plays
//   to every voice of the tracks, once, when this instance starts:
//     'S' 'N'                      it is new: what a voice told an earlier one, or heard from it, no longer counts
//   to the mod:
//     'J' 'K' u14 voice, k0..k5, u8 pat     set the six knobs of that voice's track, while its PAT is that one (box/juno.c)
//   to and from BOX POOL: services/boxpool/boxpool.c in expander-core. The mod opens this instance to the box for bytes
//   (INVITE), or the pool cannot answer.
//
// Sidecar's web page (EXB_EV_WEB, ../common/web.h; pool_page.h):
//   the command "pool=..."       a console line as above; its answer goes to the runtime's log, where
//                                upstream's page looks for it
//   the command "chop=..."       as above, its answers in the log
//   the commands "juno=...", "fm=...", "preset=..."   upstream's, their answers in the log
//   GET /lists, GET /presets     the project's presets and who plays them; the card's (presets.h)
//   the command "lib"            how far the card's index is, and how long samples were silent because the card was late;
//                                "lib=rescan": read the card again ('P' 'C' takes both too)
//   the command "um=..."         the user slots: upstream's assign, clear, put, empty, fx, rescan, presets and save, and the page's add and remove
//                                (known_plugins.h); its answer in the log, a refusal in the command's result too
//   GET /um                      the installed plugins and the slots (user_slots.h)
//   GET /pool                    a bank of a list, asked for again every 2 s
//   GET /fs/ls, POST /fs/..      the card's files (files_page.h)
//   GET, POST /bundle/..         export and import (bundles.h)
//   the commands "rec=...", "play=..."   the recorder, and its takes' playback; the answer in the log, a refusal in the
//                                command's result too
//   the commands "samp=..."      the sampler; the same
//   the commands "sdtest=..."     the card's speed test; the same
//   POST /time                   the browser's clock, for the takes' names: the Expander has none
//   the commands "sedit=..."      the sample editor; upstream's words, the answer in the log
//   60 01 <text>             from Display: a console line, as a command above; the views it wants go to it (touch.h)
//   the page's status, unasked   its members "rec", "play" and "samp", twice a second at most
#include "exb_desc.h"

#include "../common/display_feed.h"
#include "autosamp.h"
#include "box_browser.h"
#include "bank_list.h"
#include "bundles.h"
#include "chop_page.h"
#include "file_preview.h"
#include "files_page.h"
#include "fill.h"
#include "index.h"
#include "fxin.h"
#include "instruments.h"
#include "lists_page.h"
#include "menu_page.h"
#include "midi_page.h"
#include "msg_box.h"
#include "old_lists.h"
#include "old_settings.h"
#include "outside.h"
#include "pages.h"
#include "pair_page.h"
#include "pool_page.h"
#include "web_voice.h"
#include "pools.h"
#include "presets.h"
#include "project_page.h"
#include "rec_page.h"
#include "scope_page.h"
#include "recorder.h"
#include "row_names.h"
#include "samp_page.h"
#include "sampler.h"
#include "sdtest.h"
#include "sedit_live.h"
#include "sedit_page.h"
#include "slices.h"
#include "slots_page.h"
#include "src_page.h"
#include "status_page.h"
#include "tables.h"
#include "text.h"
#include "touch.h"
#include "user_knobs.h"
#include "user_presets.h"
#include "user_slots.h"
#include "voices.h"

namespace {

using rows::get14;
using rows::kFromMod;
using rows::put14;

constexpr int kNames = 240;          // a piece of a list's names, bytes
constexpr uint32_t kSendUs = 2000;   // what the page has no room for yet: tried again

struct Library {
  card::Index idx;                // the card's files (index.h)
  pools::Pools lists;
  pools::Fill fill;
  files_page::FilesPage files;
  voices::Voices vs;
  old::Lists was;                  // a 0.5.3 project's lists on their way in
  old::Settings its;              // ... and its patterns, kit settings and songs
  inst::Instruments ins;          // the INSTRUMENTS rows' samples and regions
  tables::Tables tabs;             // the WAVETABLES rows' levels
  slices::Slices cut;              // CHOP's slice maps
  presets::Presets pre;            // JUNO's and 6-OP FM's presets
  user::Slots um;                 // which plugin each user slot plays
  user::Knobs plug;                // what its knobs are, for the Rytm
  user::Presets upre;              // its presets on the card
  recorder::Recorder rec;         // the recorder and its takes
  sampler::Sampler samp;           // the sampler
  autosamp::Auto asamp;            // the auto sampler
  outside::Outside out;            // the computer's and the Analog Four's sound
  fxin::FxIn fx_in;                // what AUDIO IN carries here
  sdtest::Test card_test;
  box_browser::Browser browse;    // the card in the Rytm's browser
  bundle::Bundles* bun;            // null: the runtime had no memory for them
  int adopt;                       // the job that moves a 0.5.3 card's folders, -1 none
  uint32_t untold, unsaid;         // the lists that changed since Play was told, and the mod
  row_names::Names names_box;      // for the Rytm's own pages
  bool adopted;                    // it was asked for since this instance started
  bool ready;                      // the lists were, at the last step
  uint32_t sample_bytes;           // the sample block's
  bool stepped;                    // since this instance started; the page's globals are its own from then on
  web::Page web;
  pool_page::PoolPage pool;
  web_voice::Voice shown;
  char line[400];                  // a console line
  char text[2 + 400];              // its answer

  bool playing() const {
    struct exb_clock c;
    exb_clock(&c);
    return c.state == EXB_PLAY;
  }
  static void answer(uint16_t who, const void* d, int n) {
    if (who == kFromMod) exb_tell(d, n);
    else exb_send(who, EXB_EV_MSG, 0, 0, d, n, 0);
  }
  void take(const uint8_t* d, uint32_t n) { txt::copy(line, sizeof line, (const char*)d, n); }

  void msg(uint16_t who, const uint8_t* d, uint32_t n) {
    if (n >= 3 && d[0] == dpy::kLine && d[1] == 1 && who != kFromMod) return touched(d + 2, n - 2);
    if (out.msg(who, d, n) || fx_in.msg(who, d, n)) return;
    if (n >= 2 && its.msg(who == 0x3FFF, d, (int)n)) return;
    if (bun && n >= 2 && bun->msg(who == 0x3FFF, d, (int)n)) return;
    if (status_page::msg(who, d, n)) return shown.machines();     // (the web page's status has the machines)
    if (status_page::from_play(who, d, n) || msg_box::msg(who, d, n) || status_page::live(who, d, n) || touch::msg(who, d, n) || bank_list::msg(who, d, n) || src_page::msg(who, d, n) || chop_page::msg(who, d, n) || sedit_page::msg(who, d, n) || pages::msg(who, d, n) || rec_page::msg(who, d, n) || scope_page::msg(who, d, n) || midi_page::msg(who, d, n) || browse.msg(who, d, n)) return;
    if (vs.pool >= 0 && who == vs.pool) ins.from_pool(d, n), cut.from_pool(d, n);
    sedit_live::heard(who, d, n);
    if (card_test.msg(d, n) || asamp.msg(who, d, n)) return;   // (its machine is one like the tracks')
    if (ins.msg(who, d, n) || tabs.msg(who, d, n) || cut.msg(who, d, n) || pre.msg(who, d, n) || plug.msg(who, d, n) || upre.msg(who, d, n) || um.msg(who, d, n) || samp.msg(who, d, n) || rec.msg(who, d, n) || vs.msg(who, d, n) || n < 2 || d[0] != 'P') return;
    if (d[1] == 'C') {
      take(d + 2, n - 2);
      text[0] = 'P', text[1] = 'A';
      txt::Out o(text + 2, (int)sizeof line);
      int r = lists_page::command(line, playing(), &o) || lists.command(line, playing(), &o) || lib(&o) ? 1 : pre.command(line, who, false, &o);
      if (!r) r = cut.command(line, who, false, &o);
      if (!r && (upre.command(line, exb_now(), &o) || um.command(line, &o) || rec.command(line, &o) || sampled(&o) || out.command(line, &o) || fx_in.command(line, &o) || tested(&o) || sedit_live::command(line, &o))) r = 1;
      if (r == 1) answer(who, text, 2 + o.n);
    } else if (d[1] == 'G' && n >= 5 && d[2] < pools::kLists && get14(d + 3) < (uint32_t)pools::kCodes) {
      const int l = d[2], c = (int)get14(d + 3), users = vs_users(this, l, c);
      const pools::Entry& e = lists.e[l][c];
      uint8_t m[9 + pools::kName] = {'P', 'G', d[2], d[3], d[4], e.type, e.st, (uint8_t)users, lists.used[l][c] != 0};
      const int k = (int)strlen(e.name);
      memcpy(m + 9, e.name, (size_t)k);
      answer(who, m, 9 + k);
    } else if (who == kFromMod && names_box.msg(d, n)) {
    } else if (d[1] == 'N' && n >= 5 && d[2] < pools::kLists && get14(d + 3) < (uint32_t)pools::kCodes) {
      names(who, d[2], (int)get14(d + 3));
    } else if (d[1] == 'N' && n >= 5 && d[2] < pools::kLists + presets::kKinds && get14(d + 3) < (uint32_t)presets::kRows && pre.lists.ready()) {
      uint8_t m[kNames] = {'P', 'N', d[2], d[3], d[4]};
      int row = (int)get14(d + 3);
      const int k = pre.names(d[2] - pools::kLists, &row, m, 7, kNames);
      put14(m + 5, row < 0 ? 0x3FFF : (uint32_t)row);
      answer(who, m, k);
    }
  }
  // A console line of the web page's or the touchscreen's, whose answers go to the log. 0 not one of the Library's, 1 done, in o,
  // 2 its answer comes later, -1 refused
  int run(txt::Out* o) {
    if (lists_page::command(line, playing(), o) || lists.command(line, playing(), o) || lib(o)) return 1;
    int r = pre.command(line, 0, true, o);
    if (!r) r = cut.command(line, 0, true, o);
    if (!r) r = upre.command(line, exb_now(), o);
    if (!r) r = um.command(line, o);
    if (!r) r = rec.command(line, o);
    if (!r) r = sampled(o);
    if (!r) r = out.command(line, o);
    if (!r) r = fx_in.command(line, o);
    if (!r) r = tested(o);
    return r ? r : sedit_live::command(line, o);
  }
  void log(txt::Out* o) { web::log(text, o->n); }
  void touched(const uint8_t* d, uint32_t n) {   // a key on the touchscreen
    take(d, n);
    if (!touch::line(line, sizeof line)) return;
    txt::Out o(text, sizeof text);
    const int r = run(&o);
    if (r < 0) touch::refused(line, text);
    if (r == 1 || r < 0) log(&o);
    if (!r) exb_log("LIBRARY: the touchscreen's key has no use here yet");
  }
  void names(uint16_t who, int l, int from) {
    uint8_t m[kNames] = {'P', 'N', (uint8_t)l};
    int k = 7, c = from;
    for (; c < pools::kCodes; ++c) {
      const pools::Entry& e = lists.e[l][c];
      if (e.type <= pools::kOff) continue;
      const int z = (int)strlen(e.name);
      if (k + 4 + z > kNames) break;
      put14(m + k, (uint32_t)c), m[k + 2] = e.type, m[k + 3] = (uint8_t)z;
      memcpy(m + k + 4, e.name, (size_t)z), k += 4 + z;
    }
    put14(m + 3, (uint32_t)from), put14(m + 5, c < pools::kCodes ? (uint32_t)c : 0x3FFF);
    answer(who, m, k);
  }
  void page(const web::Msg& m) {
    if (m.kind == web::kQuery) {
      if (files.mine(m)) return files.ask(&web, m);
      if (pre.mine(m)) return pre.ask(&web, m);
      if (um.mine(m)) return um.ask(&web, m);
      if (rec.mine(m)) return rec.ask(&web, m);
      if (bundle::Bundles::mine(m)) return bun ? bun->ask(&web, m) : (void)web.result(m, 507, "no memory for bundles");
      return vs.pool_stats(), pool.ask(&web, m);
    }
    if (shown.topics.take(m) || m.kind != web::kCommand) return;
    if (m.n >= (int)sizeof line) return (void)web.result(m, 413, "the line is too long");
    take((const uint8_t*)m.text, (uint32_t)m.n);
    if (txt::starts(line, "voicepick=")) return touch::line(line, sizeof line), (void)web.result(m, 200, "");
    txt::Out o(text, sizeof text);
    const int r = run(&o);
    if (r < 0) return exb_log(text), (void)web.result(m, 409, text);
    if (r != 1) return (void)web.result(m, r ? 200 : 400, r ? "" : "not a command of the Library's");
    log(&o);
    web.result(m, 200, "");
  }
  int tested(txt::Out* o) { return card_test.command(line, playing() || rec.busy(), o); }
  int sampled(txt::Out* o) {
    const int r = samp.command(line, o->b, o->cap);
    if (r) o->n = (int)strlen(o->b);
    return r ? r : asamp.command(line, o);
  }
  void file(const struct exb_event& e) {   // a page put a file on the card, or removed one
    char path[card::kPath];
    if (!e.data || e.n >= sizeof path) return;
    txt::copy(path, sizeof path, (const char*)e.data, e.n);
    if (txt::starts(path, "/shared/")) came(path, e.b == 1);
  }
  void came(const char* path, bool there) {
    rec.files(path);
    changed(path, there);
  }
  void changed(const char* path, bool there) {
    idx.touched(path, there, exb_now());
    pre.card.changed(path, exb_now()), upre.changed(path, exb_now());
    if (there) vs.replaced(path), ins.replaced(path), tabs.replaced(path), cut.replaced(path);
    if (there) vs.files_came(), ins.files_came(), tabs.files_came(), cut.files_came(path);
  }
  // "lib" and "lib=...": the card's index. False: not one of them
  bool lib(txt::Out* o) {
    if (!txt::starts(line, "lib") || (line[3] && line[3] != '=')) return false;
    if (txt::same(line + 3, "=rescan")) idx.rescan(exb_now()), pre.card.changed("/shared", exb_now()), upre.changed("/shared", exb_now()), o->raw("lib: reading the card again");
    else if (!line[3] || txt::same(line + 3, "=status")) idx.status(o), vs.late_card(&o->raw("; samples: "));
    else o->raw("lib=status|rescan");
    return true;
  }
  // The mod is on the card: its files can be read. EXB_EV_PROJECT says it, but only to who is there: a Library that starts
  // after it (the blob is still on its way from the box as the mod is declared) asks in its first step
  void card_in() {
    exb_web_folder("/shared", 1, 1);   // (what the page may change there is what its mod may)
    if (!adopted) adopted = true, adopt = exb_job(EXB_JOB_ADOPT, nullptr, nullptr);   // (nothing to do: it ends OK)
    if (adopt <= 0) adopted_all();
  }
  static bool records_in() {
    uint8_t b;
    return exb_rec_get(1, 0, &b, 1) != -2 && exb_rec_get(0, 0, &b, 1) != -2;
  }
  void adopted_all() {
    idx.start(), pre.card.start(exb_now());
    um.start(), upre.start();
    rec.start(), samp.start(), asamp.start(), card_test.load();
    if (bun) bun->start();
  }
  void changes() {   // once a step, however much an edit changed
    const uint32_t c = (lists.ready() ? lists.take_changed() : 0) | pre.changed << pools::kLists;
    pre.changed = 0;
    if (c) src_page::lists_changed();
    const uint8_t m[3] = {'P', 'S', (uint8_t)(unsaid |= c)};
    if (unsaid && exb_tell(m, sizeof m) == 0) unsaid = 0;
    if (!(untold |= c)) return;
    const uint8_t p[3] = {'P', 'S', (uint8_t)untold};
    int play, count;
    if (exb_part(req::kPlay, -1, &play, &count) != 0 || exb_send(play, EXB_EV_MSG, 0, 0, p, sizeof p, 0) == 0) untold = 0;
  }
  void step(const struct exb_step* s) {
    const bool first = !stepped;
    if (first) {                   // (make() may not write globals)
      stepped = true;
      pages::begin(), rec_page::begin(&rec), scope_page::begin(&rec), samp_page::begin(&samp, &asamp, &lists), status_page::begin(&rec, &out, &card_test), slots_page::begin(&um), menu_page::begin(), msg_box::begin(), chop_page::begin(&cut), pair_page::begin(), midi_page::begin();
      lists_page::begin(&lists, &idx, &vs, &tabs, &ins), project_page::begin(bun, &rec);
      src_page::begin({&lists, &idx, &vs, &tabs, &ins, &cut, &pre, &rec});
      touch::begin({&lists, &idx, &vs, &tabs, &ins, &cut, &pre, &rec});
      bank_list::begin({&lists, &idx, &vs, &tabs, &ins, &cut, &pre, &rec});
      const uint32_t rest = tables::kBlock + 64 + sedit_live::kMemory;
      card_test.begin(sample_bytes, rest);
      file_preview::begin(sample_bytes, rest + sdtest::kBlock);
      sedit_live::begin({&lists, &idx, &vs, take_file, this, sample_bytes < rest ? sample_bytes : rest});
    }
    vs.start();
    bool wake = false;
    for (uint32_t i = 0; i < s->n_events; ++i) {
      const struct exb_event& e = s->events[i];
      if (e.type == EXB_EV_MSG) msg(e.a, (const uint8_t*)e.data, e.n);
      else if (pair_page::event(e)) continue;
      else if (e.type == EXB_EV_WEB) {
        web::Msg m;
        if (e.b == EXB_WEB_OPEN) vs.pool_stats(), rec.opened();
        if (e.b == EXB_WEB_CLOSE) pool.closed(e.a), files.closed(e.a), pre.closed(e.a), um.closed(e.a), bun ? bun->closed(e.a) : void();
        shown.topics.event(e);
        if (web.take(e, &m)) page(m);
      }
      else if (e.type == EXB_EV_OPEN) vs.pool_check(), ins.pool_check(), cut.pool_check();
      else if (pages::event(e)) continue;
      else if (e.type == EXB_EV_WAKE) wake = true;
      else if (e.type == EXB_EV_FILE) file(e);
      else if (e.type == EXB_EV_PROJECT) {
        was.stop();
        lists.reload();
        pre.reload();
        um.reload();
        plug.stop(), upre.hello();
        sedit_live::project_changed();
        if (bun) bun->project();
        card_in();
        its.start();
      } else if (e.type == EXB_EV_DONE && !was.done(e) && !its.done(e) && !sedit_live::done(e) && !idx.done(e) && !files.done(e) && !ins.done(e) && !tabs.done(e) && !cut.done(e) && !pre.done(e) && !um.done(e) && !upre.done(e) && !samp.done(e) && !asamp.done(e) && !rec.done(e) && !(bun && bun->done(e)) && !card_test.done(e) && !project_page::done(e) && !touch::done(e) && !src_page::done(e) && !file_preview::done(e) && adopt > 0 && e.a == (uint32_t)adopt) {
        adopt = -1;
        adopted_all();   // (not before: a 0.5.3 card's folders are in the shared folder now)
        vs.files_came(), ins.files_came(), tabs.files_came(), cut.files_came();
      }
    }
    if (first && !adopted && records_in()) card_in(), its.start();
    if (wake) vs.wake();
    const uint64_t now = exb_now();
    idx.step(now, playing());
    lists.step(now, playing());
    was.step(now);
    its.step(now, playing(), bun && bun->runs());
    if (bun) bun->held = its.working();
    fill.step(playing());
    files.step(&web, now);
    ins.step(now, playing());
    if (lists.ready() && !ready) vs.lists_in(), tabs.lists_in(), cut.lists_in();
    ready = lists.ready();
    tabs.step(now);
    cut.step(now, playing());
    pre.step(now, &web);
    um.step(now, &web);
    plug.step(now), upre.step(now);
    bank_list::step(now), file_preview::step(now);
    scope_page::playing(playing()), pages::step(now);
    pair_page::step(now);
    lists_page::step(), project_page::step(now, playing());
    touch::step(now, playing());
    sedit_live::step(exb_now());
    samp.step(now, playing());
    asamp.step(now, s->frame, playing());
    out.step();
    fx_in.step();
    card_test.step(now);
    if (card_test.take_changed() | samp.take_changed() | asamp.take_changed() | out.take_changed() | fx_in.take_changed()) rec.refresh();
    rec.step(now, &web);
    if (bun) bun->step(&web, now, playing());
    browse.step(now, playing());
    changes();
    names_box.step();
    pool.step(&web, lists, vs.ram);
    shown.step(&web, now);
    web.pump();
    const uint32_t a = vs.end(), b = lists.due(now, playing());
    const uint32_t c = idx.due(now, playing());
    uint32_t at = a < b ? a : b;
    if (c < at) at = c;
    const uint32_t d = ins.due(now);
    if (d < at) at = d;
    const uint32_t f = was.due(now);
    if (f < at) at = f;
    const uint32_t f2 = its.due(now);
    if (f2 < at) at = f2;
    const uint32_t g = tabs.due(now);
    if (g < at) at = g;
    const uint32_t h = cut.due(now);
    if (h < at) at = h;
    const uint32_t j = pre.due(now);
    if (j < at) at = j;
    const uint32_t l = um.due(now);
    if (l < at) at = l;
    const uint32_t l2 = plug.due(now);
    if (l2 < at) at = l2;
    const uint32_t l3 = upre.due(now);
    if (l3 < at) at = l3;
    const uint32_t q = rec.due(now);
    if (q < at) at = q;
    const uint32_t w = samp.due(now);
    if (w < at) at = w;
    const uint32_t o = sedit_live::due();
    if (o < at) at = o;
    const uint32_t y = asamp.due();
    if (y < at) at = y;
    const uint32_t t = out.due();
    if (t < at) at = t;
    const uint32_t x = fx_in.due();
    if (x < at) at = x;
    const uint32_t x2 = card_test.due(now);
    if (x2 < at) at = x2;
    const uint32_t v = pages::due(now);
    if (v < at) at = v;
    const uint32_t v2 = bank_list::due(now), v3 = file_preview::due(now);
    if (v2 < at) at = v2;
    if (v3 < at) at = v3;
    const uint32_t z = touch::due(now);
    if (z < at) at = z;
    const uint32_t r = browse.due(now);
    if (r < at) at = r;
    const uint32_t k = bun ? bun->due(now) : ~0u;
    if (k < at) at = k;
    const uint32_t e = names_box.due();
    if (e < at) at = e;
    const uint32_t u = shown.until(now);
    if (u < at) at = u;
    if (pool.writing() || fill.busy() || files.working() || lists_page::busy() || project_page::busy()) at = 0;
    else if ((web.busy() || pool.waiting() || files.waiting() || um.waiting() || (bun && bun->waiting()) || untold || unsaid) && at > kSendUs) at = kSendUs;
    if (at != ~0u) exb_wake(at);
  }
  static int vs_users(void* x, int list, int code) {
    Library* y = static_cast<Library*>(x);
    return list == pools::kSamples ? y->vs.users(code) : list == pools::kInstr ? y->ins.users(code) : y->tabs.users(code);
  }
  static bool take_old(void* x, const char* key) {
    Library* y = static_cast<Library*>(x);
    if (!key) return y->was.start();
    const bool presets = y->pre.import(key), slots = y->um.import(key);   // (the key is all three's)
    const bool settings = y->its.start(key);
    return y->was.start(key) || presets || slots || settings;
  }
  static bool fill_bank(void* x, int list, int bank, const char* folder) { return static_cast<Library*>(x)->fill.start(list, bank, folder); }
  static bool read(void* x, int code, int bank, const char* path, int confirm, bool take) {
    return static_cast<Library*>(x)->ins.read(code, bank, path, confirm, take);
  }
  static void file_moved(void* x, const char* path) { static_cast<Library*>(x)->pre.card.changed(path, exb_now()), static_cast<Library*>(x)->upre.changed(path, exb_now()), static_cast<Library*>(x)->rec.files(path); }
  static void take_file(void* x, const char* path, bool there) {
    static_cast<Library*>(x)->changed(path, there);
    if (!there) static_cast<Library*>(x)->idx.rescan(exb_now());   // (a take's folder)
  }
  static void more_status(void* x, txt::Out* o) { o->raw(",\"samp\":"), static_cast<Library*>(x)->samp.json(o), o->raw(",\"asamp\":"), static_cast<Library*>(x)->asamp.json(o), static_cast<Library*>(x)->out.json(o), static_cast<Library*>(x)->fx_in.json(o), static_cast<Library*>(x)->card_test.json(o); }
  static void bundle_file(void* x, const char* path) { static_cast<Library*>(x)->came(path, true); }
  static void refound(void* x, int list, int code) {
    if (list == pools::kSamples) static_cast<Library*>(x)->vs.refound(code);
    if (list == pools::kInstr) static_cast<Library*>(x)->ins.refound(code);
    if (list == pools::kTables) static_cast<Library*>(x)->tabs.moved(code);
  }
  static void row_moved(void* x, int list, int code) {
    static_cast<Library*>(x)->cut.moved(list, code);
    if (list == pools::kSamples) static_cast<Library*>(x)->vs.moved(code);
    if (list == pools::kInstr) static_cast<Library*>(x)->ins.moved(code);
    if (list == pools::kTables) static_cast<Library*>(x)->tabs.moved(code);
  }
};

void* make(const struct exb_make* m) {
  Library* x = (Library*)exb_alloc(sizeof(Library));
  if (!x) return nullptr;
  x->bun = (bundle::Bundles*)exb_alloc(sizeof(bundle::Bundles));
  if (x->bun) x->bun->init(&x->lists, &x->pre.lists, &x->um, &x->idx), x->bun->came = Library::bundle_file, x->bun->ctx = x;
  x->idx.init();
  x->lists.init();
  x->lists.read_sfz = Library::read, x->lists.take_old = Library::take_old;
  x->was.init(&x->lists, &x->adopt);
  x->its.init(&x->adopt);
  x->lists.idx = &x->idx, x->lists.refound = Library::refound, x->lists.fill = Library::fill_bank;
  x->fill.init(&x->lists, &x->idx);
  x->files.init(&x->idx);
  x->lists.moved = Library::row_moved, x->lists.users = Library::vs_users, x->lists.ctx = x;
  x->lists.reload();
  x->vs.init(&x->lists);
  x->ins.init(&x->lists, &x->idx, &x->vs);
  x->tabs.init(&x->lists);
  x->cut.init(&x->lists, &x->idx, &x->vs, &x->samp);
  x->pre.init(&x->adopt);
  x->um.init(&x->adopt);
  x->plug.init(&x->um), x->upre.init(&x->um);
  x->browse.init(&x->idx, &x->lists, &x->pre);
  x->names_box.init(&x->lists, &x->pre);
  x->rec.came = Library::take_file, x->rec.more = Library::more_status, x->rec.ctx = x, x->rec.init();
  x->samp.came = Library::take_file, x->samp.ctx = x, x->samp.init(&x->lists, &x->rec);
  x->asamp.came = Library::take_file, x->asamp.ctx = x, x->asamp.init(&x->lists, &x->pre, &x->samp, (loopfind::Finder*)exb_alloc(sizeof(loopfind::Finder)));
  x->files.moved = Library::file_moved, x->files.ctx = x;
  x->web.init(req::kLibrary, pool_page::kHello), x->shown.init();
  x->pool.init();
  x->out.init();
  x->fx_in.init();
  x->card_test.init();
  x->sample_bytes = m->sample_bytes;
  x->adopt = -1, x->adopted = x->ready = x->stepped = false, x->untold = x->unsaid = 0;
  return x;
}
void step(void* inst, const struct exb_step* s) { static_cast<Library*>(inst)->step(s); }

void draw(void*, const struct exb_canvas* c) { pages::draw(c); }   // beside the steps

const struct exb_control kControl = {EXB_IF, nullptr, make, step, draw, nullptr};

}  // namespace

// The sample block: WAVETABLE's tables (tables.h). Without it the service does all else.
// The streams' ring (6.3 MB, a second of every source and the sampler's) comes with the grant: a take never fails for want of memory
// Bundles' memory is wanted, not needed: without it all else runs
// The queue: every voice's two messages at once, and what the pool and the mod send
EXB_DESC = {.name = "LIBRARY", .version = 1, .kind = EXB_KIND_CONTROL, .queue = 192, .inst_bytes = sizeof(Library) + 64,
            .inst_want = sizeof(Library) + sizeof(bundle::Bundles) + sizeof(loopfind::Finder) + 192,
            .sample_bytes = 64, .sample_want = tables::kBlock + 64 + sedit_live::kMemory + sdtest::kBlock + file_preview::kBytes, .stream_channels = recorder::kStreamChannels + sampler::kStreamChannels, .stream_bits = 24};
EXB_PORTS = {};
EXB_PARAMS = {{.name = "NONE", .def = 0, .mod = EXB_MOD_OFF, .hi = 16383}};
EXB_ENTRY { return &kControl; }
