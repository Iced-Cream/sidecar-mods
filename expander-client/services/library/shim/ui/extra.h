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
extern const ExtraPage kMenuPage, kKeysPage, kUsbPage, kSlotsPage;
void keys_map(bool on);                      // page_menu.cpp's: KEYS as the map of the shortcuts, while UP is held alone
bool keys_map_on();
bool keys_map_over(bool on);
void keys_map_drop();
void menu_open();
// Pages the MENU opens by a call of their own: FILL and POLY CONFIG are PLAY's
void fill_page_open(int track);
void poly_page_open(int track, bool from_menu);
void midi_page_open();
void sedit_page_open(int list, int code);

// The trig keys' LEDs a page sets: the Rytm's palette
enum : uint8_t { kLedOff = 0, kLedBlueDim = 43, kLedBlue = 47, kLedOrange = 52, kLedA = kLedBlue, kLedB = kLedOrange };

// The peaks of the box's channels since the last call, 0..32767: MAIN L R, the voices in track order, AUDIO IN L R
constexpr int kTapCh = 12;
void tap_take_peaks(uint16_t out[kTapCh]);
const char* tap_source_name(int src);     // SCOPE's sources: MAIN, the tracks' 1..8, AUDIO IN's 9 and 10 (../../scope_page.cpp)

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

// CHOP's editor (../../chop_page.cpp)
extern const ExtraPage kChopPage;
void chop_page_open(int track);

// ---- the pictures over the Rytm's SRC page (../../src_page.h): upstream's pages.cpp, page_gfx.cpp, page_wave.cpp,
// page_wavegrain.cpp and the end of page_chop.cpp
enum DrawId : uint8_t {
  kDrawSample, kDrawGrain, kDrawEnv, kDrawFm, kDrawCloud, kDrawPatch, kDrawChord, kDrawInst, kDrawGran, kDrawWt,
  kDrawGrList, kDrawWtList, kDrawMsList, kDrawBankList, kDrawChop,
};
uint32_t draw_key(const Cell& c, const Source& s);
void draw_custom(Canvas& cv, const Rect& r, const Cell& c, const Source& s, int slot);
// A picture that moves by itself is another at most every kLiveMs; `id`, what it shows, at once
constexpr uint32_t kLiveMs = 100;
struct LiveKey {
  uint32_t ms = 0, id = 0, live = 0, gen = 0;
  bool set = false, pend = false;
  uint32_t get(uint32_t i, uint32_t l, uint32_t now) {
    if (!set || i != id) {
      set = true, id = i, live = l, ms = now, pend = false, ++gen;
    } else if (l != live || pend) {
      if (now - ms >= kLiveMs) live = l, ms = now, pend = false, ++gen;
      else pend = true;
    }
    return (id ^ gen * 2654435761u) | 1;
  }
};
const Page* code_page_for_machine(int machine);
const Page* gfx_page_for_machine(int machine);
const Page* wavegrain_page_for_machine(int machine);
uint32_t wavegrain_key(const Cell& c, const Source& s);
void wavegrain_draw(Canvas& cv, const Rect& r, const Cell& c, const Source& s, int slot);
uint32_t gfx_key(const Cell& c, const Source& s);
void gfx_draw(Canvas& cv, const Rect& r, const Cell& c, const Source& s, int slot);
uint32_t chop_key(const Cell& c, const Source& s);
void chop_draw(Canvas& cv, const Rect& r, const Cell& c, const Source& s, int slot);
extern const Page kChopSrcPage;
void chop_src_screen(Canvas& c, const Page& p, const Source& s, const char* right, int page, int npages, int touched, bool src_view);
bool voice_screen(Canvas& c, PageView& view, const Page& p, const Source& s, const char* right, int page, int npages, int touched,
                  bool src_view, int* drawn);   // SAMPLER's, GRAIN's and CHOP's, drawn whole. false: another page
// The page of a machine, then what the SRC view has in its place: its own knobs, a chord that plays, the list P1 turns in
const Page* page_for_voice(int machine, int vi, int mod = -1);
const Page* src_view_page(const Page* p);
const Page* chord_view_page(const Page* p, const Source& s);
constexpr uint32_t kListMs = 2000, kSettleMs = 300;
const Page* src_list_page(const Page* p, const Source& s);
void src_list_quiet();                       // P1's next value is no turn: a kit's, or another track's
const char* src_value_name(const Page& p, int param, const Source& s);   // P1's row by name, null: no list's
// The list that knob A opens in its place (../../bank_list.h)
struct BankListState {
  bool on;
  int track, machine, bank, row, commits;
  bool browse;
  int cur, assigns, refusals, menu, param;
};
void src_bank_list(int t, int vi, int machine, int code, int on, int why, int param = 0);   // on: 1 opens, 0 closes (why 1: with YES), 3 its files
bool src_bank_key(int code, int down);
bool src_bank_enc(int e, int delta, bool func);
const Page* src_bank_page(int t, int machine);   // null: none is open there
BankListState src_bank_state();
bool fill_batch(int t, int kind, int* first, int* last);   // the rows its last quick loads went to
// A file's overview, a column a call
void wave_idle(uint32_t ms);
uint32_t wave_take_us();
void wave_reset();
const void* wave_of_slot(int slot, int* state, int* progress);
const void* wave_of_voice(int vi, int* state, int* progress);
void wave_column(const void* w, int c, int* lo, int* hi);
struct FmInfo {
  char name[11];
  int alg, fb, fb_src, fb_dst, ncols, nlev;
  int8_t col[6], lev[6];
  uint8_t mod[6], car;
  uint8_t out[6];
  uint16_t freq[6];
  bool fixed[6];
};
bool fm_info(int pat, FmInfo* o);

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
