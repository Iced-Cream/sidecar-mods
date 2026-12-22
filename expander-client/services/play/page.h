// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/page.h - Play's pages through SCREEN (docs/BLOBS.md "SCREEN pages" of expander-runtime).
//
// Upstream draws the page and changes the pattern in one thread. Here draw() runs beside step(), and is set aside at any
// instruction, so it never looks at the sequencer: the step copies what the page shows into a Picture when that has
// changed (seq.cpp picture(), song_page.cpp's), and draw() works on the newest whole one (page_draw.cpp). Three pictures, handed over by
// one exchange each, so neither side ever waits.
#pragma once
#include "inst_alloc.h"
#include "play.h"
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
enum Which : uint8_t { kSeq, kSong };       // the page
struct Picture {
  Which which;
  song::Status song;                         // the SONG page: its state, and the MIDI CONFIG's how-to instead
  int song_question;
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

// ---- page_svc.cpp
void begin();
bool event(const struct exb_event& e);       // true: it was the page's
bool from_mod(int op, const uint8_t* b, int n);
void tick(uint32_t ms);
bool busy();                                 // wake again soon
void hello();                                // the box forgot its LEDs
int selected_track();                        // the track selected on the box, -1 not said
uint32_t steps();                            // counts the ticks

// ---- song_page.cpp
bool song_picture(uint32_t ms, bool all);    // as seq::picture
}  // namespace page
}  // namespace core
