// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/presets.h - the project's JUNO and 6-OP FM presets (port plan WP5.2): its two lists (preset_lists.h), the
// card's presets that go into them (preset_index.h), a 0.5.3 project's lists (old_presets.h), and here who uses them: the
// voices of both machines, which hold their list whole (../common/preset_list.h), upstream's console words, and the web
// page. The messages are at the top of library_svc.cpp.
//
// Replaces of sidecar-firmware ace19d7: core/user/lists.cpp (the words juno=, fm=, preset=, and GET /lists),
// core/presets/preset_index.cpp's add and view, and pi/engine/presetweb.cpp (GET /presets).
//
// What a voice plays, for "save:", is asked of it when it is wanted. Of a track's machines only the one that plays is called,
// so only that one answers: this is also how GET /lists knows which it is.
#pragma once
#include "../common/web.h"
#include "old_presets.h"
#include "preset_index.h"
#include "preset_lists.h"
#include "sidecar_preset.h"

namespace presets {

constexpr int kVoices = 48;                       // a JUNO and an FM on each track, and room
constexpr int kAsks = 6;                          // the page's questions waiting
constexpr int kText = 48 * 1024;                  // an answer: two lists of full rows are 30 KB
constexpr int kPieces = 4;                        // of lists, a step

struct Voice {
  uint16_t inst;
  uint8_t req, kind;
  bool on, wants, news, told, polled, plays, hand;   // wants: the piece with `row`; news: its list is another (hand: by an edit);
                                                  // told: so it was said,
                                                  // and it has not asked since; polled: asked what it plays. Only one of each
                                                  // waits in a machine that rests
  uint8_t row, pat, knob[7];                      // knob: P2.. as they sound, JUNO's six, FM's P2..P8
  uint64_t polled_at;
};
struct Presets {
  Lists lists;
  CardIndex card;
  old::Presets was;
  Voice v[kVoices];
  uint32_t changed;                               // a bit a list, for the mod and Play to be told: the owner clears them
  uint64_t checked;
  bool loading;                                   // the lists that change next are the project's own, being read

  void init(const int* adopt_job);
  void reload();                                  // another project's records
  bool import(const char* key) { return was.start(key); }
  bool msg(uint16_t who, const uint8_t* d, uint32_t n);   // a voice's; false: another message
  bool done(const struct exb_event& e);
  void step(uint64_t now, web::Page* web);
  uint32_t due(uint64_t now) const;               // microseconds until step() has work, ~0u none
  bool waiting() const { return n_asks > 0; }     // the page has a question that waits for its turn

  // "juno=", "fm=", "preset=": 0 none of them, 1 answered in o, 2 answered later: to `who` with 'P' 'A', or in the log
  int command(const char* line, uint16_t who, bool log, txt::Out* o);
  static bool mine(const web::Msg& m);            // GET /lists, GET /presets
  void ask(web::Page* web, const web::Msg& m);
  void closed(int page);
  // For the auto sampler: ask the machines of a track what plays; then which one does (null: none has said), and the patch
  // of a PAT of the project's list (null: none, or not on the card) with its name
  void ask_track(int track, uint64_t now);
  const Voice* playing_on(int track) const { const int k = playing(track); return k < 0 ? nullptr : &v[k]; }
  const uint8_t* patch(int kind, int pat, char name[kShown]) const;
  static const uint8_t* factory(int patch, const char** name);   // JUNO's
  // For the touchscreen's page: rows `first` on of a folder of the index, or of the project's list, -1. Upstream's view()
  void view(sidecar_preset_view_t* v, int kind, int folder, int first) const;
  // LOAD TO PROJ in the Rytm's browser (box_browser.h): a row of the index into the project's list, upstream's pool_add. A full
  // JUNO list gives its highest row that is still the factory's. 1: the result's words are in o; 0: it is being read, load_end() then;
  // -1: not now
  int load(int folder, int row, txt::Out* o);
  int load_end(txt::Out* o);
  // The same from the list on knob A (bank_list.h): the row it went to, or kAdd* (kReading: list_added() says it then, once).
  // `to`: the row of a full list that gives way, -1 none
  int list_add(int kind, int folder, int row, int to, bool* there);
  bool list_added(int* slot, bool* there);
  int names(int k, int* row, uint8_t* m, int n, int cap) const;   // rows from *row on for 'P' 'N', after m's n bytes: its
                                                                  // length then, *row the next or -1

 private:
  uint32_t list_seq;                              // the add before the one list_added() waits for; list_waits: it does
  bool list_waits;
  // The last add's end, from whoever asked (upstream's Result)
  enum : int { kReading = -4, kBusy = -3, kFull = -2, kNo = -1 };
  struct Result { uint32_t seq; int kind, slot; bool there, forced; } res;
  // A voice of the card on its way into the FM list, or its bytes for rows that miss them
  struct Fetch { bool on, add, forced; int job, tries, folder, voice, row, at; uint64_t retry_at; uint8_t b[kFmBytes]; } fetch;
  struct Save { bool on, log; int kind, track; uint16_t who; char name[kName]; uint64_t until; } save;
  struct Ask { web::Msg m; bool lists; int kind, folder, first, max; } asks[kAsks];
  int n_asks, at;                                 // at: of the answer being written, -1 none
  uint32_t stamp;                                 // ... what it is of: begun anew when that is another
  uint32_t looked;                                // the index's gen whose banks were looked through for missing bytes
  int look;                                       // ... and the row it is at
  txt::Out out{text, sizeof text};
  char text[kText];
  uint8_t piece[piece_bytes(kRows, kJunoBytes) > piece_bytes(kFmPiece, kFmBytes) ? piece_bytes(kRows, kJunoBytes) : piece_bytes(kFmPiece, kFmBytes)];

  int voice(uint16_t who, int kind);
  void voices_check();
  void tell();
  bool send(const Voice& x);
  void poll(Voice* x, uint64_t now);
  int playing(int track) const;                   // the voice that plays there, -1 none of JUNO and FM
  void edit(int kind, const char* a, uint16_t who, bool log, txt::Out* o, int* r);
  void from_index(const char* a, txt::Out* o);
  int add(int kind, int folder, int row, int at, bool force, bool* there);
  void record(int kind, int slot, bool there, bool forced);
  void result_text(txt::Out* o) const;
  void saved(int k);
  void say(uint16_t who, bool log, const char* t);
  void missing();
  void fetch_step(uint64_t now);
  void fetched(bool ok);
  uint32_t state_of(const Ask& a) const;
  void write_lists(web::Page* web);
  void write_presets(web::Page* web);
  void answered(web::Page* web);
};

}  // namespace presets
