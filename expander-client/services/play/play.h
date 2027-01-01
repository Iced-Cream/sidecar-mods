// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/play.h - the Play service's own parts, behind upstream's seq.h and arp.h: play_svc.cpp (the runtime's
// side: events, clock, wakes), seq.cpp (the sequencer), voice.cpp (the tracks' render instances), store.cpp (the
// patterns as records), live.cpp (pads and trigs), midi.cpp (the MIDI machine), fill.cpp (FILL), song.cpp (SONG),
// page_svc.cpp (the pages' keys and opening: page.h). README.md has the messages.
#pragma once
#include <stdint.h>

#include "arp/arp.h"
#include "machines.h"
#include "platform.h"
#include "seq/seq.h"

namespace core {

// ---- play_svc.cpp
int64_t stream_next();                       // the first frame of the render instances' next block, as this step began
int64_t stream_now();                        // the box's stream frame now
void tell(const uint8_t* m, int n);          // bytes to the mod
bool stock_out(const uint8_t* m, int n);     // a message for the Rytm's own OS; false: not taken, try again
constexpr int kRequest0 = 0;                 // track r's render instances: part 0 of the mod's request r (Play's own is 12)
constexpr int kAhead = 96;                   // frames the sequencer works ahead of that block: 2 ms, two late steps
constexpr int kNoItem = 0x3FFF;              // the box named no item (exb_live)

// What Play adds to upstream's numbers on the way to the mod: <op> 01 ...
enum : uint8_t { kEditLine = 0x60, kNameMe = 0x61, kRytmLock = 0x62, kSong = 0x64, kFillJob = 0x65, kTrackVoices = 0x66 };
// The 64's kinds, both ways (README.md)
enum : uint8_t { kSongProject = 1, kSongFx = 2, kSongFxOne = 3, kSongState = 4, kDumpBack = 5 };

// ---- voice.cpp
namespace voice {
void reset();
void machines(const uint8_t* b, int n);      // the 33: a byte a track
void grants();                               // an instance count may have changed
void at(int64_t frame);                      // what follows is sent for this stream frame
void track(int vi, int r);                   // voice vi's next notes are track r's
int on(int vi);                                 // the track whose notes voice vi plays, -1 none
int part(int r, int* first);                 // track r's instances now
int sounds(int r);                           // how many of track r's instances a held note sounds on
int held(int r, int k);                      // machine parameter k as the box holds it, 0..16383, -1 none
int playing(int r, int k);                   // the same, a lock over it
const char* label(int r, int k, char* b, int cap);   // machine parameter k's name on the Rytm (labels.cpp), "" unused
bool grain(int r);                                    // DSP SAMPLE or SAMPLER in its GRAIN mode, whose knobs have other names
void lock(int r, uint16_t mask, const uint16_t* val);   // parameters 0..15 locked now (mask 0: none, the box's back)
void fx_lock(int j, int value);              // send FX j / 4's P3..P6 (j % 4) locked now, 0..127, or -1: the box's back
void insert_lock(int vi, int j, int value);  // the same for voice vi's INSERT slot j / 4, P1..P4
void trig(int r, int note, int vel);         // the box's own trig, its CHD as the sound has it
void trig_off(int r);
void own_trigs(int r);                       // the box's own trigs reach track r's instances without Play: their CHD counts
bool busy(int vi, uint32_t ms);              // a note, or its tail, may sound
void release_all();
}  // namespace voice

// ---- store.cpp
namespace store {
struct Meta {
  int item;                                  // the pattern's item, -1 none known
  bool locked;                               // a record of it this build cannot read: never written over
  bool ready;                                // loaded (or empty) as the records have it
  uint32_t head;                             // the records' checksums as last read or written, 0 none
  uint32_t page[seq::kRytmTracks][seq::kMaxPages];
};
struct Pos {
  int track, page;                           // -1: the pattern's own record is next
};
// One record a call. true: the last one is done.
bool load(seq::Pattern& p, Meta& m, Pos& at);
bool save(const seq::Pattern& p, Meta& m, Pos& at);
void begin(seq::Pattern& p, Meta& m, Pos& at, int index, int item);
// Track r of another pattern item (what the Rytm keeps for RELOAD), all its records at once.
bool get_track(seq::Track& t, int item, int r);   // false: not to be had (one of its records is locked, or they are not read yet)
bool put_track(const seq::Track* t, int item, int r);   // t null: none. false: nothing written over a locked one, or no room
struct Stats {
  uint32_t loads, saves, fails, locked, dropped;
};
extern Stats st;
}  // namespace store

// ---- midi.cpp: the MIDI machine (upstream core/midim), whose notes are messages and not a render instance's
namespace midi {
void reset();
bool on(int r);                                 // track r plays the MIDI machine
void grants();                                  // Modulation may have come or gone
bool modulated(int who, const uint8_t* d, int n);   // what it moves the words by (../common/midi_mod.h); false: another's message
void realtime(int status);                      // the Rytm's own F8, FA, FB or FC
void machine(int r, bool midi, int vi);         // the 33 said what track r plays, and on which voice
void words(int r, const uint8_t* p);            // P1..P16 as the box has them: 16 x two bytes, high then low
void coming(int r, const uint8_t* p);           // ... the coming pattern's, from its first step on
void coming_kit();                              // ... and its kit_switched
void switched();                                // the box plays the coming pattern: what still waits for that, now
void said(int r, int64_t f);                    // ... to the voice, if no note of the track's takes them there first
int word(int r, int k);                         // 0..16383
// What follows goes out when frame f is the next to be rendered, as upstream's does (midim.h has what each one means).
// The voice's words are track r's from its first note or lock on.
void lock(int r, uint16_t mask, const uint16_t* val, int64_t f);
void trig(int r, int note, int vel, int64_t f);
void trig_off(int r, int64_t f);
bool play_on(int r, int note, int vel, const seq::PolyCfg& cfg, int64_t f);   // the sequencer's and the arpeggiator's
void play_off(int r, int note, int64_t f);      // note -1: all of them
void live_on(int r, int note, int vel, int64_t f);   // a pad's or key's: STOP does not end it
void live_off(int r, int note, int64_t f);
void leave(int vi);                             // the voice plays another machine now
void stop();                                    // the transport left PLAY
void kit_switched();
void link_lost(bool lost);                      // the Rytm starts over: every note ends, every value goes again; lost: messages were too
void refused();                                 // a message for the Rytm's MIDI OUT did not go
void tick(uint32_t ms);                         // each step: what is due, what the byte budget held back
bool sounding(int vi);
bool work();                                    // something waits for its time
bool command(const char* line, char* out, int cap);   // upstream's console line "midim"
}  // namespace midi

// ---- fill.cpp: FILL, the Rytm's own p-locks written through its pattern dump
namespace fill {
enum : uint8_t { kValues = 1, kClear = 2, kUndo = 3 };   // a job
enum : uint8_t { kRunning = 0, kIsDone = 1, kNot = 2 };  // how it stands, in what the mod is told
void reset();
void request(const uint8_t* b, int n);          // the 65's body (README.md)
void answer(const uint8_t* m, int n);           // a SysEx the box sent
void project();                                 // EXB_EV_PROJECT
bool project_loading();                         // its records are away
void link_lost();
void tick(uint32_t ms);
uint32_t wake_us();                             // the next step at the latest, 0 nothing runs
}  // namespace fill
void to_box(const uint8_t* m, int n);           // a stock SysEx for the box's own OS, whole or a piece of one

// ---- song.cpp: SONG (upstream's song.h has the take, the replay and the undo)
namespace song {
struct Take;
constexpr size_t kBytes = 5u << 20;             // its memory, out of the instance's
void begin(void* mem);                          // the first step: everything from the start
void stepped(uint32_t ms);                      // a step begins
void transport(int state, bool fresh);          // 0 stop, 1 play, 2 pause
void mark(int64_t s16, int64_t f);              // as seq's
void tempo(uint32_t tenths);
void state(const uint8_t* a, int n);            // a 2D's body
void midi(int status, int d1, int d2);          // the Rytm's own channel messages (a note route's)
void sysex(const uint8_t* m, int n);
void message(const uint8_t* b, int n);          // the 64's body
void done(int h, int code, int n);              // EXB_EV_DONE
void link_lost();
void tick(uint32_t ms);
bool recording();                               // a take is being recorded, or its file not whole yet
void list_again();                              // the takes in the folder changed
bool idle();                                    // a piece of card work; true: more at once
uint32_t wake_us();                             // the next step at the latest, 0 nothing runs
bool command(const char* line, char* out, int cap);   // upstream's console line "song"
void show();                                    // its page is asked for
const Take* shown(uint32_t* gen);               // the take recorded or loaded (null: none); *gen is another when it changed
}  // namespace song

// ---- touch.cpp: the touchscreen's SEQ and SONG pages (Display, ../display/)
namespace touch {
void reset();
bool command(const char* line, char* out, int cap);   // "seqed=...": the SEQ page's edits
bool from(int inst);                            // Display is that instance
void message(const uint8_t* d, int n);          // ... and this its message
void tick(uint32_t ms, bool (*time_left)(uint32_t us));
uint32_t wake_us();                             // the next step at the latest, 0 nothing is due
}  // namespace touch

// ---- live.cpp
namespace live {
void reset();
void note(int r, bool on, int note, int vel);   // a pad or key on track r
void trig(int r, int note, int vel);            // the box's 04 for a track whose notes go through Play
void trig_off(int r);
void struck(int r, int note);                   // ... or not through Play: the root its chord picture has
int view(int r, uint8_t* m);                    // for that picture (../common/look.h 'V' 'P'), from its flags on: its length
void tick(uint32_t ms);
bool open();                                    // a chord window waits for its end
void hello();                                   // the mod forgot how many instances each track plays (66)
void written(const uint8_t* b, int n);          // the mod's answer to a chord's write-back (28 02)
// A MIDI key's note on track r (keys.cpp), ch its source and channel (poly::kKeysCh0 on)
bool chords(int r);                             // its machine plays a hand's notes together
bool together(int r);                           // ... and it has the instances for that: the mod gives its pads to Play
void key_on(int r, int note, int vel, int ch);
void key_off(int r, int note, int ch, bool keep);   // keep: another key still holds the note
void key_chord(int r, const uint8_t* notes, int n, bool write);   // what the keys hold, for the picture; write: to the Rytm's step too
void key_tracks_clear();                        // no track is played by channel now
}  // namespace live

// ---- keys.cpp: MIDI keyboards on the Pi and the computer's notes
namespace kbd {
void reset();
void stop();                                    // every key up, nothing sounded
void mode(bool channel);                        // KEYS: channel n plays track n, else every key the selected one
void midi(int dev, int status, int d1, int d2); // EXB_EV_MIDI from a device but the box
bool take_trig(int r);                          // a trig or pad's note the Rytm played for a key sent to it: no note of its own
bool take_trig_off(int r);                      // ... and its end
void tick(uint32_t ms);
bool open();                                    // a gesture waits for its end
}  // namespace kbd

namespace seq {
void set_latency_now(int frames);
void set_bpm(double b);
void transport_to(int state, bool fresh);    // the CLOCK's: fresh a new start
void mark(int64_t s16, int64_t f);           // sixteenth s16 since the start falls on box frame f
void state(const uint8_t* a, int n);         // a 2D's body from the kind on (README.md)
void live_item(int item);                    // the box's pattern item (exb_live)
void project();                              // the project changed: every record again
int64_t switch_frame();                      // where the notes of a predicted pattern change start, -1 none
void rewind();                               // the clock back to the stream's next block, when nothing sounds
bool behind();                               // frames() is short of the horizon
bool waiting();                              // the pattern to play is still being read
bool save_all_now();                         // what is edited, without the usual wait; true: nothing is left to save
uint16_t pins();                             // the tracks whose notes are Play's
bool jobs();                                 // one piece of loading or saving; true: more to do
bool watch();                                // a pinned track's silence is not told yet
bool work();                                 // something plays, waits or is to be saved: wake again soon

// The SEQ page (seq_page.h; seq.h has ui_key, ui_enc, view_request, selected_track, page_closed)
void page_hello();                           // the box forgot its LEDs
bool page_busy();                            // a time runs on the page that no event ends: wake again soon
bool picture(uint32_t ms, bool all);         // what the page shows into page::back() (page.h); false: as before

bool edit(const char* line, char* out, int cap);   // an edit line (upstream's console: seq=...)
}  // namespace seq
}  // namespace core
