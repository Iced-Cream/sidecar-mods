// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/bundles.h - project bundles, <name>.sidecar.zip in the card's Bundles folder (port plan WP5.2), after
// sidecar-firmware ace19d7 core/bundle/export.cpp, import.cpp and pi/engine/bundleweb.cpp. The file is 0.5.3's, both ways
// (bundlefile.h). What is different here:
//
//   project  the one that is loaded on the Rytm, for both: its records are the only ones a service reaches (decided
//            2026-12-23). An import fills it in, and loading it again without a save takes that back.
//   carried  the pool lists with their files, the JUNO and FM presets, which plugin each user slot plays, the patterns, every
//            kit's LFOs, scenes, XY pad and INSERT settings (ins_text.h: with the buses, the master and Track OUT), the
//            sequencer's settings, the song takes and the sampler's takes that nothing names. Not the saved and the previous
//            copy 0.5.3 has of a pattern or a kit: the runtime keeps those itself. Of the INSERT settings OUT's DEC
//            has no place here yet: an import says how many kits have one.
//   items    a pattern's and a kit's records are known by the item the box has for each, which only the client mod can say:
//            'I' 'G' and 'I' 'N' below. An import has it name those that have none.
//   plugins  themselves are not in it: 0.5.3's packages cannot run here, and a service cannot read the card's library. The
//            plan says which are not installed; a slot fills when its plugin is.
//   card     the archive is written in the mod's own folder and moved to /shared/Bundles whole; an import's files are
//            written there too, checked by their sha256, and moved when all are right. The folder goes at the next start.
//   lists    a list the bundle does not have stays as it is in the project; so does a pattern, and a kit's LFOs, scenes or pad.
//
// The page (upstream's words; the bundles themselves are listed, deleted, sent and fetched as any file, files_page.h):
//   GET /bundle/status                   {"ok","job","phase","done","total","key","file","msg","waiting","bytes"}
//   GET /bundle/plan                     what an import will do, once it is READY
//   POST /bundle/export   epoch=S        the loaded project to the card. S: seconds since 1970, for its name and date.
//                                       &takes=0: without the sampler's takes that nothing names
//   POST /bundle/verify   path=P         a bundle looked through and an import planned; nothing is written
//   POST /bundle/import                  ... and done
//   POST /bundle/cancel
// One job at a time, a bounded bite a step, the card's work by the runtime's file jobs.
//
// Messages (7-bit bytes; an item is two, low first, 0x3FFF none):
//   to the mod    'I' 'G' kind, from, make low, make high     the items of eight patterns (kind 0) or kits (1), from .. from + 7.
//                 make: those that are to have one, a bit each (four and four)
//                 'I' 'K' kit                               what the Rytm's own kit has of its INSERT settings
//                 'I' 'K' kit, 36 values                    ... and is to have (ins_text.h's struct Kit as it stands)
//   from the mod  'I' 'N' kind, from, eight items             once the runtime has been told of those it made
//                 'I' 'K' kit, 36 values                    as they are now: the answer to both
//   to Play       'B' 'S'      -> 'B' 'S' bits: 1 edits are not in the records yet (they go there now), 2 a song take is recorded
//   to Play and Modulation     'B' 'R': an import is over, read the records and the takes again
#pragma once
#include "../common/web.h"
#include "bundlefile.h"
#include "index.h"
#include "instruments.h"
#include "kit_texts.h"
#include "old_text.h"
#include "pools.h"
#include "preset_lists.h"
#include "user_slots.h"

namespace bundle {

constexpr int kIo = 256 * 1024;                       // a read or a write of the card
constexpr char kFolder[] = "library/bundle";         // while a job runs, in the mod's own folder
constexpr char kExtra[] = "library/bundle/extra";     // an export's patterns and kits as files, one after the other
constexpr uint32_t kTexts = 3u << 20;                 // the project's lists as text
constexpr int kAsks = 4, kAnswer = 24 * 1024;

struct Bundles {
  // Told of a file this put into the shared folder
  void (*came)(void* ctx, const char* path);
  void* ctx;
  bool held;                                          // an old project's settings are on their way in (old_settings.h): no new job

  void init(pools::Pools* l, presets::Lists* p, user::Slots* u, card::Index* i);
  void start() { if (!swept_) swept_ = true, st_ = kTidy; }   // the card is there: what a power cut left goes
  void project();                                     // EXB_EV_PROJECT, after the lists' reload()
  static bool mine(const web::Msg& m);
  void ask(web::Page* web, const web::Msg& m);
  void closed(int page);
  bool done(const struct exb_event& e);               // EXB_EV_DONE: false: not one of its jobs
  void step(web::Page* web, uint64_t now, bool playing);
  uint32_t due(uint64_t now) const;                   // as pools::Pools::due
  bool waiting() const { return n_asks_ > 0; }
  bool msg(bool mod, const uint8_t* d, int n);        // from the mod, or from Play: false: not one of the above

  // The PROJECT page's (project_page.h): the job as it is, and what it is asked, null or why not
  enum What : uint8_t { kStatus, kShow, kExport, kVerify, kImport, kCancel };
  enum Phase : uint8_t { pIdle = 0, pCollect, pHash, pWrite, pVerify, pPlan, pReady, pStage, pCommit, pLink, pDone, pFailed, pCancelled };
  struct Shown {
    Phase phase;
    bool import;
    uint64_t done, total, new_bytes, old_bytes;       // the last two at READY, and what follows
    const char *name, *msg, *waits, *from;            // from: the project the bundle is of
    uint32_t slots, absent;                           // the user slots it sets, a bit each; those whose plugin is not here
  };
  bool runs() const { return st_ != kIdle && st_ != kReady; }
  Shown shown() const;
  const char* ask_now(What w, const char* path, uint32_t epoch, bool playing, bool takes = true);

 private:
  enum St : uint8_t { kIdle = 0, kTidy,
    kSweep, kSettle, kItems, kRows, kMembers, kUsed, kPresets, kKits, kSeqs, kSongs, kTakes, kSum, kHead, kWrite, kPlace,   // export
    kFind, kTail, kDir, kFirst, kManText, kRead, kMatch, kTable, kCheck, kTry, kParts, kGroups, kLook, kSort, kPlan, kChange, kReady,   // import
    kClear, kSettleIn, kStage, kMove, kRowsIn, kPresetsIn, kItemsIn, kPartsIn, kAgain };
  // Where an entry's bytes come from in an export: text_, the shared folder, kExtra, the project's folder of song takes
  enum Source : uint8_t { kInText = 0, kOnCard, kInExtra, kSongFile };
  // ... and what an entry is to an import, beside the lists and the files
  enum Part : uint8_t { pNone = 0, pKit, pTracks, pPattern, pSong, pCopy, pUnread };
  enum Act : uint8_t { kReuse = 0, kPut, kLeft };
  static constexpr int kKept = 9;                     // the texts an import reads: three lists, the used rows, JUNO, FM, the user slots' three
  struct Ask { web::Msg m; What what; uint32_t epoch; bool takes; char path[card::kPath]; };
  struct Place {
    int16_t group;                                    // the instrument it moves with, -1 none
    int16_t next;                                     // in its path's chain
    uint8_t act;
    bool same, open;                                  // on the card there already; the place is free
    int16_t literal;                                  // the last instrument that names it from the root on
    char to[card::kPath];
  };

  // jobs
  bool ran(int h, uint64_t now);
  bool ok(const char* what);                          // the job that ended did: else this fails
  void to(St s) { st_ = s, back_ = false, at_ = sub_ = 0, off_ = 0, left_ = 0; }
  void phase(Phase p, uint64_t total) { phase_ = p, done_ = 0, total_ = total; }
  void fail(const char* a, const char* b = "", const char* c = "");
  void finish(Phase p);
  void sum(uint32_t most);                            // a bite of the CRC of the left_ bytes at io_ + in_
  void halt();

  // export
  void begin_export(uint32_t epoch, bool takes);
  int need(const char* path, const uint8_t* sha, uint64_t size, int* at);
  int add_file(int at, int kind);
  void missing(const char* path);
  void reference(txt::Out* o, const uint8_t* sha, uint64_t size, const char* path);
  void rows();
  void members(uint64_t now);
  void used();
  void preset_texts();
  void slot_texts();
  bool text_entry(const char* name, const char* format);
  void sums(uint64_t now);
  void head();
  bool flush(uint64_t now);
  void changed(const Entry& x);
  void write(uint64_t now);
  void place(uint64_t now);
  void total();
  void source(int e, char p[card::kPath], uint32_t* base) const;

  // the patterns, the kits and the songs (bundle_parts.cpp)
  void settle(uint64_t now);
  void items(uint64_t now);
  bool box_kit(int k, const uint8_t* set, uint64_t now);   // true: the mod answered; what it has is in ins_text::kit
  int item(int kind, int k) const { return item_[kind][k]; }
  bool room(uint32_t n, uint64_t now);                // io_ has n bytes free; what is in it goes to kExtra first
  bool extra(const char* name, int kind, const char* format, int ver, uint32_t n);   // n bytes at io_ + in_ are an entry
  void kits_out(uint64_t now);
  void patterns_out(uint64_t now);
  void songs_out(uint64_t now);
  void takes_out();
  static Part part_of(const Entry& x, int* what, int* k);
  static bool song_name(const Entry& x);
  bool part_text(int e, uint64_t now);                // an entry of the archive whole in io_: false: not yet
  void look_parts(uint64_t now);
  void parts_in(uint64_t now);
  void refused(uint64_t now);
  void pattern_in(int e, int k, uint64_t now);
  void song_in(int e, uint64_t now);
  void again_all();

  bool absolute(const char* t, int n, int* at, int end, int* v, int* v_end, bool* folder);

  // import
  void begin_import(const char* path);
  void find(uint64_t now);
  void directory(uint64_t now);
  void match();
  void check(uint64_t now);
  void table();
  void groups(uint64_t now);
  void look();
  void sort();
  void plan();
  void change(uint64_t now);
  void again();
  void stage(uint64_t now);
  void move(uint64_t now);
  bool next_put();
  int path_at(const char* path) const;
  void rows_in(uint64_t now);                         // dry_: only looked at
  void row_in(const old::Line& o);
  bool keep(uint64_t now);
  void next_text();
  void presets_in();
  bool slots_in(rmp_slot_map* map, rmp_slot_entry fx[user::kFx]) const;
  void under(char* out, const char* path) const;      // in the project's own folder of samples
  void warn(const char* w);

  // the page
  void act(const Ask& a, bool playing, txt::Out* o);
  void status_json(txt::Out* o, const char* error);
  void plan_json(txt::Out* o);

  pools::Pools* lists_;
  presets::Lists* pre_;
  user::Slots* um_;
  card::Index* idx_;
  bool swept_, importing_, playing_, dry_;
  uint8_t st_, phase_;
  const char* waits_;                                 // what it waits for, "" nothing
  char msg_[240];
  uint32_t id_;                                       // the project's
  char name_[24], key_[old::kKey], file_[card::kPath];
  uint64_t done_, total_, bytes_;

  int job_, code_, len_, tries_;
  bool back_;                                         // the job this step's work asked for ended: code_, len_
  uint64_t retry_at_;

  int at_, sub_, list_, row_;                         // how far the state is
  uint32_t off_, left_, want_, in_, crc_;             // of an entry; in_ and left_: of io_
  uint8_t sum_[32];
  uint32_t text_n_, text_at_;
  bool got_, reading_, abs_;
  int kept_n_;
  uint8_t kept_[inst::kSamples * inst::kMember + 4];  // an instrument's samples' contents, as instruments.h keeps them
  // the archive being written
  Entry self_;
  ManifestWriter mw_;
  ManifestReader mr_;
  uint64_t pos_;
  uint32_t dos_, epoch_, cd_at_, cd_n_;
  bool appending_, headed_, closing_;
  // the archive being read
  uint64_t size_;
  Dir dir_;
  uint32_t cd_off_;
  int nz_, last_;
  uint32_t text_off_[kKept], text_len_[kKept];
  bool has_[kKept];
  core::lib::Sha256 sh_;
  old::List lines_;
  bool head_seen_;
  int inst_, inst_n_;
  uint8_t inst_sha_[32];
  bool inst_has_;
  int prefix_;
  int n_put_, n_reuse_, n_moved_, n_left_, n_rows_[pools::kLists];
  uint64_t new_bytes_, old_bytes_;
  char warn_[4][120];
  int n_warn_;

  // the parts
  uint16_t item_[2][128];                             // the box's item of each pattern and kit, kNoItem none
  uint8_t make_[2][16], src_[kEntries], part_[kEntries];
  int kit_asked_;                                     // of 'I' 'K', -1 none
  bool kit_said_;
  uint8_t kit_in_[36];                                // what an import has for it
  bool asked_, takes_, others_;                       // others_: the takes too that nothing names
  uint8_t said_;                                      // Play's 'B' 'S' + 1, 0 not yet
  int asks_n_;
  uint64_t asked_at_;
  uint8_t kits_seen_[17];                             // that the bundle has something of, a bit each; 128 the project's
  uint32_t extra_n_;                                  // kExtra's bytes
  int n_patterns_, n_kits_, n_songs_, n_decays_, n_copies_, n_unread_, n_unnamed_, n_locked_;
  bool tracks_in_, outs_left_;                        // outs_left_: the project's INSERT settings name an OUT, which only a kit has here
  int song_no_;                                       // the number a song's take is tried by, 0 its own name

  struct exb_file page_[16];
  Ask asks_[kAsks];
  int n_asks_;
  char answer_[kAnswer];
  uint32_t end_at_[kEntries];                         // an entry's text (export), or where the next begins (import)
  uint32_t new_off_[kEntries], new_len_[kEntries];    // an instrument's changed text, 0 none
  uint8_t fits_[kEntries];                            // an instrument and its samples: 1 at their own paths, 2 left out
  uint8_t copied_[kEntries];                          // an .sfz the card has, but not as this project needs it
  uint8_t old_sha_[kEntries][32];                     // the bundle's, of an .sfz that was changed
  Place pl_[kPaths];
  int16_t chain_[4096];
  Manifest man_;
  inst::Reader rd_;
  char text_[kTexts + kText + 1];
  uint8_t io_[kIo];
};

}  // namespace bundle
