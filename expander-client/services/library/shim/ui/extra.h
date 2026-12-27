// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/ui/extra.h - upstream core/ui/extra.h (sidecar-firmware ace19d7): what the pages of
// LIBRARY (../../pages.h) take from it. ../../rec_page.cpp has the REC page's functions that are not upstream's page's.
#pragma once
#include "ui/page.h"
#include "ui/ui.h"

namespace core {
namespace ui {
struct ExtraPage {   // (each page fills it by position)
  const char* title;
  bool (*shown)();
  void (*draw)(Canvas& c, int page, int npages, uint32_t ms);
  void (*enc)(int e, int delta, bool func);
  bool (*key)(int code);
  uint8_t encs;
  bool tap;
  uint8_t (*encs_now)();
  uint16_t (*trigs_now)();
  bool (*leds_now)(uint8_t c[16]);
  bool off_ring;                         // no neighbour of the others: LEFT and RIGHT do not come to it
  bool (*key_up)(int code);
  uint16_t (*enc_tid)(int e);            // (scenes: not in the port)
  bool updown;                           // UP and DOWN are its own (off the ring they are the box's otherwise)
};
// The pages there are, for the MENU's rows (../../pages.cpp); a title of a page of PLAY's counts as one
int extra_pages();
const ExtraPage& extra_page(int i);
bool extra_for_box(const char* title);
extern const ExtraPage kMenuPage, kKeysPage, kSlotsPage;
void menu_open();
// Pages the MENU opens by a call of their own: FILL is PLAY's; the others are not in the port, and the MENU has no row of them
void fill_page_open(int track);
void poly_page_open(int track, bool toggle);
void midi_page_open();
void sedit_page_open(int list, int code);

// The trig keys' LEDs a page sets: the Rytm's palette
enum : uint8_t { kLedOff = 0, kLedBlueDim = 43, kLedBlue = 47, kLedOrange = 52, kLedA = kLedBlue, kLedB = kLedOrange };

// The peaks of the box's channels since the last call, 0..32767: MAIN L R, the voices in track order, AUDIO IN L R
constexpr int kTapCh = 12;
void tap_take_peaks(uint16_t out[kTapCh]);

constexpr int kMeterFloor = 96;          // levels are in dB x 2 below full scale: -48 dB
struct Meters {
  uint8_t level[kTapCh], hold[kTapCh];
  uint32_t hold_ms[kTapCh], last_ms;
  Meters() { reset(); }
  void reset();
  void update(const uint16_t peaks[kTapCh], uint32_t ms);
  void draw(Canvas& c, int y, int h, int slot0) const;
  static int x(int i);
  bool main_right = false;               // MAIN between the voices and IN, under T9
  int pos(int i) const;
};

enum RecState : uint8_t { kRecNone, kRecIdle, kRecArmed, kRecRecording, kRecFinishing };
enum RecRequest : int { kRecNoRequest, kRecStart, kRecStop, kRecArm, kRecDisarm };
struct RecInfo {
  uint8_t state;
  uint32_t secs;                         // the take's length, this one or the last
  uint32_t free_mb, total_mb, need_kbps; // the card; what the selection writes
  uint16_t in_mask;                      // of the channels above those the take records
  char take[24];
  char error[32];
  bool usb_paused;                       // (the Teensy's)
  bool ch_select;                        // the trig keys pick the channels
};
void remote_rec(const RecInfo& i);
int remote_rec_take();                   // the page's request, taken
uint16_t remote_rec_toggles();           // the trig keys pressed since, a bit each

enum PlayState : uint8_t { kPlayNone, kPlayStopped, kPlayPlaying, kPlayStopping };
struct PlayInfo {
  uint8_t state;
  uint8_t level;                         // 0..127
  uint8_t ch_i, channels, take_i, takes;
  uint32_t pos_ms, len_ms;
  char take[24], channel[12];
  char error[32];
};
struct PlayInput { int toggle, channel, take, level; };
void remote_play(const PlayInfo& i);
bool remote_play_take(PlayInput* in);    // B pushed, B, C and D turned since; false: nothing
extern const ExtraPage kRecPage;

// CHOP's editor (../../chop_page.cpp), and what the rest of its file takes, its SRC view, which is not in the port: nothing calls it
// and the linker drops it
extern const ExtraPage kChopPage;
extern const Page kChopSrcPage;
void chop_page_open(int track);
constexpr int kDrawChop = 0;
struct LiveKey { uint32_t get(uint32_t id, uint32_t live, uint32_t now); };
const char* src_value_name(const Page& p, int param, const Source& s);

// SAMPLE EDIT (../../sedit_page.cpp). True once, when a table made for a voice has closed the editor
extern const ExtraPage kSeditPage;
bool sedit_page_leaves();
void pool_page_pick_sample();            // POOL, to pick a sample to make a table of (../../lists_page.cpp)

// The sampler's pages (../../samp_page.cpp): a source's level, in kSampPage's file
extern const ExtraPage kSampPage, kAutoPage;
int tap_channel_of_voice(int vi);        // a Sidecar voice's, by upstream's number of it
void source_meter_update(uint32_t ms);
int source_meter_level(int ch);          // 0..127
void source_meter_draw(Canvas& c, int y, int ch0, int n, int thr_db, int slot);
}  // namespace ui
}  // namespace core
