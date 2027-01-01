// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/page.h - Play's pages through SCREEN (docs/BLOBS.md "SCREEN pages" of expander-runtime).
//
// Upstream draws the page and changes the pattern in one thread. Here draw() runs beside step(), and is set aside at any
// instruction, so it never looks at the sequencer: the step copies what the page shows into a Picture when that has
// changed (seq.cpp picture(), and those of song_page.cpp,
// fill_page.cpp, arp_page.cpp and poly_page.cpp), and draw() works on the newest whole one (page_draw.cpp). Three pictures, handed over by one exchange
// each, so neither side ever waits.
#pragma once
#include "arp/arp.h"
#include "inst_alloc.h"
#include "play.h"
#include "seq/filltargets.h"
#include "song/song.h"

struct exb_event;
struct exb_canvas;

namespace core {
namespace ui {
class Canvas;
}
namespace page {
struct Lock {                                // encoder e of the lock page shown
  int param;                                 // -1 none
  int value, base, cond;                     // the held step's lock and its condition, -1 none; what it starts from
  bool slide;
};
struct Range {
  bool on;
  int lo, hi;
};
enum Which : uint8_t { kSeq, kSong, kFill, kArp, kPoly };   // the page
struct FillPicture {                         // the FILL page
  int track, nd, cur;                        // its track, -1 none; how many targets that has, and the one shown
  filltargets::Def def;
  int from, to;
  char from_name[48], to_name[48];
  lockfill::Options o;                       // with the target's ORDER
  bool func;
  int turned;                                // the encoder whose turn still shows, -1 none
  bool noted, read;                          // `note` shows; the pattern was read:
  char note[28];
  int slots, trigs;                          // ... its lock slots in use, the trigs a fill writes
};
struct ArpPicture {                          // the ARP page
  int track, machine;                        // its track, and what that plays (remote_track_machine)
  arp::Cfg cfg;
  int touched;                               // the encoder whose value the bottom line names, -1 none
};
struct PolyPicture {                         // the POLY CONFIG page
  int track, machine;
  bool poly;                                 // Play sequences the track
  seq::PolyCfg cfg;
  int touched;
  bool resolved;                             // what the config comes to on the machine
  inst::Resolved notes;
};
struct Picture {
  Which which;
  FillPicture fill;
  ArpPicture arp;
  PolyPicture poly;
  song::Status song;                         // the SONG page: its state, and the MIDI CONFIG's how-to instead
  int song_question;
  int song_page, song_pages;                 // its place among the pages
  // the SEQ page
  seq::View w;                               // its pointers are the step's: has_track and has_msg say what is here
  bool has_track, has_msg;
  char msg[28];
  seq::Track track;                          // the track shown
  seq::NoteEdit ne;
  uint32_t ne_sel[seq::kMaxSteps][4];        // NOTE EDIT's selection: a bit a pitch
  Range range[5];                            // its values, A..E
  Lock lock[8];
  int key, scale, qnt, seed, seed_offset;    // the pattern's
  bool seed_fixed;
  uint32_t loads;                            // counts patterns read (the held step's keyboard starts again)
  int voice[seq::kRytmTracks], machine[seq::kRytmTracks];
  char label[16][8];                         // the track's P1..P16
  bool sampler, grain;                       // it plays SAMPLER (machine[] says DSP SAMPLE); its MOD or PLAY is GRAIN
  bool resolved;                             // the MAKE prompt's: the notes at once
  inst::Resolved notes;
};

// ---- page_draw.cpp
Picture& back();                             // the step's own, to be filled
void publish();                              // and handed over
const Picture& front();                      // draw()'s own, the newest
void draw(const struct exb_canvas* c);
void draw_song(ui::Canvas& c, uint32_t ms);  // song_draw.cpp
void draw_fill(ui::Canvas& c, uint32_t ms);  // fill_draw.cpp
void draw_arp(ui::Canvas& c, uint32_t ms);   // arp_draw.cpp
void draw_poly(ui::Canvas& c, uint32_t ms);  // poly_draw.cpp

// ---- page_svc.cpp
void begin();
bool event(const struct exb_event& e);       // true: it was the page's
bool from_mod(int op, const uint8_t* b, int n);
void tick(uint32_t ms);
bool busy();                                 // wake again soon
void hello();                                // the box forgot its LEDs
void grants();                               // LIBRARY may be there now, or another
bool from_library(int who, const uint8_t* d, int n);   // ../common/library_link.h. false: another message
void key_played(int track, bool here);       // a keyboard's
int selected_track();                        // the track selected on the box, -1 not said
uint32_t steps();                            // counts the ticks

// ---- song_page.cpp
bool song_picture(uint32_t ms, bool all);    // as seq::picture

// ---- fill_page.cpp
void open_fill();                            // on the track selected on the box
void fill_reset();
void fill_poll();                            // the pattern writer may have ended a job of the page's
bool fill_picture(uint32_t ms, bool all);

// ---- arp_page.cpp, poly_page.cpp
bool arp_picture(bool all);
bool poly_picture(bool all);
}  // namespace page

// ---- pool_rows.cpp: Library's POOL lists as FILL reads them (shim/lib/pools.h)
namespace pools {
void reset();
void grants();                               // Library may be there now, or another
void message(const uint8_t* d, int n);       // from a service of this mod
void tick(uint32_t ms);
bool ready();                                // every list is in as Library said last
bool busy();                                 // an answer is awaited
void ask_again();                            // however often it was asked in vain
uint32_t changes();                          // counts what came in
struct Batch { int kind, first, last; };
Batch batch(int track);                      // the last quick load on a track's list (Library's), kind -1 none
}  // namespace pools

// ---- user_slots.cpp: what FILL has of the machine in a user slot
namespace um {
void reset();
void grants();
bool message(int who, const uint8_t* d, int n);   // Library's 'U' 'F'; false: another message
void tick(uint32_t ms);
void opened();                               // FILL's page opens: the names of the presets it needs are asked for again
uint32_t changes();
bool busy();                                 // an answer is awaited
}  // namespace um
}  // namespace core
