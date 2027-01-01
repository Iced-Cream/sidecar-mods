// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/old_settings.h - what a project from Sidecar 0.5.3 has besides its lists, presets and user slots, taken over once:
// its patterns, each kit's LFOs, scenes, XY pad and INSERT settings, the sequencer's settings and the song takes, which are
// records and files of Play and Modulation here; and the learned controllers, which are the box's. 0.5.3 keeps them as
// files, which EXB_JOB_ADOPT moved to "shared/rytm" in the mod's own folder (D10):
//
//   learn.txt                                       the learned controllers and QPERF FADER, of no project
//   seq/<key>/pNNN.sqp, tracks.txt                  a pattern's steps; the sequencer's settings
//   lfo, scene, xy, ins: <key>/kNNN.txt, <key>.txt  a kit's, and those of every kit without its own
//   songs/<key>/<name>.json                         the song takes
//
//   when     the project's records are in and have no mark (record kMark), once the Rytm stands still: the mark is written at
//            the end, so it is saved, or not, with all the rest. The files are only read; they stay as they are.
//   which    the key as for the pool lists (old_lists.h), "pool=import:<key>" too, which does not look at the mark.
//   only     what the project has nothing of: a pattern without a record, a kit without that record, a box without controllers.
//            The Rytm's own part of a kit's INSERT settings (ins_text.h) is set where the kit has it as a new one does.
//   refused  a file this build cannot read whole is left out and counted in the log; of learn.txt only the lines are.
//   left out as from a bundle (bundles.h): OUT's DEC, an OUT in the settings for every kit, 0.5.3's own saved and previous copies.
//
// The same code as a bundle's import reads the texts (kit_texts.h, seq_engine.h), and the same messages go to the mod, Play and
// Modulation (bundles.h); so the two never run at once.
#pragma once
#include "exb.h"
#include "kit_texts.h"
#include "old_text.h"
#include "seq_engine.h"

namespace old {

constexpr int kMark = 0x170;                    // of the project: 'O' 'S' version: its 0.5.3 settings were taken over

struct Settings {
  const int* adopt;                             // the job that moves the card's folders: not before it is over

  void init(const int* adopt_job);
  void start();                                 // the project's records are in
  bool start(const char* k);                    // "pool=import:<key>"; false: not a key, or busy
  void stop();                                  // another project
  bool done(const struct exb_event& e);
  bool msg(bool mod, const uint8_t* d, int n);  // from the mod, or from Play: false: not for this
  void step(uint64_t now, bool playing, bool held);   // held: a bundle's job runs
  uint32_t due(uint64_t now) const;
  bool working() const { return st > kStill; }  // no bundle's job may begin: seq_engine and the texts are this one's

 private:
  enum St : uint8_t { kIdle = 0, kWait, kLearn, kIndex, kLook, kStill, kSettle, kBox, kItems, kPatterns, kKits, kProject, kSongs, kDone, kFlush, kAgain };
  static constexpr int kTexts = kit_texts::kKitTexts, kAll = 128;
  struct Bits {
    uint8_t b[kAll / 8];
    bool has(int k) const { return b[k / 8] >> k % 8 & 1; }
    void set(int k) { b[k / 8] |= (uint8_t)(1u << k % 8); }
    bool any() const {
      for (uint8_t x : b)
        if (x) return true;
      return false;
    }
  };

  void to(St s) { st = s, at = sub = 0, back = asked = false, asks = 0, said = 0; }
  void ran(int h, uint64_t now);
  void give_up(const char* why);
  bool whole(const char* path, uint32_t most, uint64_t now);   // a file into buf: true once it is, n its bytes, -1 none, -2 no good
  void learn(uint64_t now);
  void index(uint64_t now);
  void index_line(char* s);
  void look(uint64_t now);
  void looked(int place, const struct exb_file& f);
  void settle(uint64_t now);
  void box(uint64_t now);
  void items(uint64_t now);
  void patterns(uint64_t now);
  void kits(uint64_t now);
  void project(uint64_t now);
  void songs(uint64_t now);
  void finish(uint64_t now);
  void again(uint64_t now);
  bool refused(int r, uint64_t now);            // a record was: true
  void name(txt::Out* o, int w, int k) const;   // a text's path
  bool room(int kit) const { return item[1][kit] != kNone; }

  static constexpr uint16_t kNone = 0x3FFF;
  uint8_t st;
  bool told;                                    // what of learn.txt cannot be read: once
  bool by_hand, marked, nothing;                // by_hand: the key was given; nothing: no file of the project's was found
  char key[kKey], title[kKey], several[80];
  int found;

  int job, code, len, tries;
  bool back, prev;                              // back: the job ended: code, len
  uint64_t retry_at;
  int at, sub, n;
  uint32_t pos;

  bool asked, said_kit;
  int asks;
  uint64_t asked_at;
  uint8_t said;                                 // Play's 'B' 'S' + 1

  Bits pattern, kit[kTexts], of_kits, of_patterns, got_kits;
  uint8_t defaults;                             // a bit a text: there is one for every kit
  bool tracks, takes;
  uint16_t item[2][kAll];
  uint8_t want[36], is[36];                     // the Rytm's part of a kit's INSERT settings
  int n_learn, qp;                              // the controllers' record, its bytes, 0 none; QPERF FADER, -1 none
  uint8_t rec_learn[kit_texts::kLearnBytes];

  int take, take_no, n_takes;                   // of page; the number a take is tried by
  uint32_t from;
  uint8_t sums[2][32];
  int n_patterns, n_unread, n_unnamed, n_decays;
  bool outs, sequencer, settings_in, controllers;
  struct exb_file page[16];
  uint8_t rec[kit_texts::kRecord];
  char buf[seq_engine::kFile + 1];
};

}  // namespace old
