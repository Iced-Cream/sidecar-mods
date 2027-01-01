// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/user_slots.h - which plugin each user slot of the project plays: the machines U1..U5 and the send effects
// UFX1..UFX4 (port plan WP5.2, D7 and D13). Replaces the map, the notes and the console words of sidecar-firmware ace19d7
// core/user/um.cpp; what a slot plays is decided by upstream's own rmp_resolve.cpp (slots_engine.cpp).
//
//   map      a slot names a plugin by id and version, as 0.5.3's, so a project made with a plugin that is not here keeps it
//            and shows it as missing
//   hash     with it the slot keeps the .exb's sha256, version and label (known_plugins.h). The client mod offers that hash;
//            it has no list of its own (decided 2026-12-21). A plugin installed later fills the slots that name it
//   kept     in the project's records, not in files (D10): 0x160 the machines, 0x161 the effects. A record of a newer
//            version, or a damaged one, locks its half: its slots are empty, change in memory only, and nothing is written over
//   0.5.3    a project's files slots/<key>.txt, .inf and fxslots/<key>.txt are taken over when it is first opened
//   fresh    a project with neither takes the slots of the one before it, 1.5 s later, or as soon as the mod has told of the
//            sounds' fingerprints (upstream's rule)
//
// Its knobs, for the Rytm: user_knobs.h; its presets: user_presets.h. Not here: loading a plugin and its state (the runtime's), the
// Rytm's USER SLOTS page.
#pragma once
#include "../common/web.h"
#include "known_plugins.h"
#include "old_slots.h"

namespace user {

constexpr int kU = RMP_SLOTS, kFx = 4, kAll = kU + kFx;
constexpr int kMapText = 400, kNotesText = 512, kFxText = 512;   // 0.5.3's files (upstream's buffers)
constexpr int kAsks = 4, kText = 32 * 1024;

uint16_t fx_tag(const char* name);                // what a kit names a user effect by (upstream's core/fx/send_fx.cpp)

struct Slots {
  enum State : uint8_t { kEmpty = 0, kPlays, kMissing };
  enum Report : uint8_t { kNoWord = 0, kReady, kAbsent, kRefused };   // the mod's, of the service it offered
  struct Kept {                                   // the .exb a slot's plugin was, last
    bool has;
    char id[kId];
    uint8_t sha[32];
    uint16_t exb;
    uint32_t version, compat;
    char label[kLabel], name[kName];
  };
  struct Offer {
    uint8_t state;
    uint8_t sha[32];
    uint16_t exb, tag;                            // tag: the machine's fingerprint, or the effect's (fx_tag)
    char label[kLabel], name[kName];
  };
  Known known;
  old::Slots was;
  rmp_slot_map map, before;                       // before: the last project's
  rmp_slot_notes notes;
  rmp_slot_entry fx[kFx], fx_before[kFx];
  Kept kept[kAll], kept_before[kAll];
  Offer offer[kAll];
  uint8_t report[kAll];
  const char* locked[2];                          // the machines, the effects: why, null not
  bool own[2];                                    // the project has a record of them

  void init(const int* adopt_job);
  void reload();                                  // the project's records are others
  void start() { known.scan(); }                  // the card is there
  bool ready() const { return load == kReadIn; }
  bool import(const char* key);
  bool msg(uint16_t who, const uint8_t* d, uint32_t n);   // the mod's; false: another message
  bool done(const struct exb_event& e) { return known.done(e) || was.done(e); }
  void step(uint64_t now, web::Page* web);
  uint32_t due(uint64_t now) const;
  bool waiting() const { return n_asks > 0; }

  int command(const char* line, txt::Out* o);     // "um", "um=..": 0 not one of them, 1 done, -1 refused; o: the words
  static bool mine(const web::Msg& m);            // GET /um
  void ask(web::Page* web, const web::Msg& m);
  void closed(int page);

  // 0.5.3's files, from its card or a bundle. A text that cannot be read: false, and nothing changes
  bool take_map(const char* t, int n, const char* inf, int k);
  bool take_fx(const char* t, int n);
  static bool parse_fx(const char* t, int n, rmp_slot_entry out[kFx], char names[kFx][kName]);
  int map_text(char* out, int cap) const { return (int)rmp_slots_format(&map, out, (uint32_t)cap); }
  int notes_text(char* out, int cap) const { return (int)rmp_notes_format(&notes, out, (uint32_t)cap); }
  int fx_text(char* out, int cap) const;
  bool holds(int half) const;                     // it has a record, or a slot in use
  const char* id(int s) const { return entry(s).id; }   // the plugin it names
  int plugin_for(int s) const { return find(entry(s), s >= kU); }   // of known, -1 none

 private:
  enum Load : int8_t { kReadIn = -1, kMachines = 0, kEffects = 1, kImport = 2 };
  const rmp_slot_entry& entry(int s) const { return s < kU ? map.slot[s] : fx[s - kU]; }
  int find(const rmp_slot_entry& e, bool effect) const { return e.id[0] ? known.find(e.id, e.version, effect) : -1; }
  void read(int half, const uint8_t* d, int n);
  int write(int half);
  void lock(int half, const char* why);
  void touch(int half) { dirty |= (uint8_t)(1 << half), fails[half] = 0, own[half] = true, stale = true; }
  void imported();
  void inherit();
  void removed(const uint8_t* sha);
  void not_kept(int half, txt::Out* o) const;
  void tags();
  int refs(rmp_pkg_ref* r) const;
  void prints(uint32_t mask);
  void resolved(uint32_t slots);
  void refresh();
  bool tell(int s);
  void write_page(web::Page* web);
  void row(const Plugin& p);
  void slot_row(int s);
  const char* word(int s) const;
  uint16_t to_tell() const;

  int load;
  bool wait, fresh, fresh_fx, stale;              // fresh: it had no slots of its own: it may take the last project's
  uint8_t dirty, fails[2];
  uint64_t retry_at, tell_at, fresh_at;
  uint32_t gen;                                   // known's, as offer was worked out
  uint16_t owed;                                  // offers to tell, a bit each
  rmp_prints pr;
  bool pr_have, pr_waits, pr_held;                // applied to this project; to be; they are the next project's
  uint16_t tag[kU];                               // a trig's that waits, or was tried last
  uint8_t tag_waits;
  struct { web::Msg m; } asks[kAsks];
  int n_asks, at;                                 // at: of the answer being written, -1 none
  txt::Out out{text, sizeof text};
  char text[kText];
  uint8_t rec[2048];
};

}  // namespace user
