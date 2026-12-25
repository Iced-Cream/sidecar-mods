// SPDX-License-Identifier: GPL-3.0-or-later
// services/common/display_feed.h - what the mod's services and Display (request 15, display/) say to each other.
// A page shows a view: one of upstream's structs (../../upstream/pi/ui/sidecar_*.h), filled by the service that owns
// what it shows. The owner sends the bytes that changed (Sender), Display puts them together and draws. Display says
// which views it wants now (Wants), and hands the lines its keys make to the service they are for.
//
// Every message is <op> 01 <bytes>, as Play's (../play/README.md), bytes of eight bits, sent with exb_send as
// EXB_EV_MSG. Numbers are little endian. The structs go as they are in memory: sender and receiver are blobs of one
// mod, for one processor, and built from the same headers.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "exb.h"
#include "requests.h"

#include "sidecar_chop.h"
#include "sidecar_insfx.h"
#include "sidecar_loop.h"
#include "sidecar_mfx.h"
#include "sidecar_morph.h"
#include "sidecar_preset.h"
#include "sidecar_project.h"
#include "sidecar_rec.h"
#include "sidecar_rytmpat.h"
#include "sidecar_scope.h"
#include "sidecar_sedit.h"
#include "sidecar_seqed.h"
#include "sidecar_song.h"
#include "sidecar_status.h"
#include "sidecar_ui.h"
#include "sidecar_voice.h"
#include "sidecar_wgview.h"
#include "sidecar_xy.h"

namespace dpy {

enum Op : uint8_t {
  kLine = 0x60,     // text: a line of upstream's console. From Display: a key's, to the service it is for (route()).
                    // To Display: one of its own settings (uistyle=, brightness=, ...)
  kView = 0x70,     // <feed> <flags> <offset, two bytes> <bytes>: a piece of a view
  kPlayhead = 0x71, // <steps x 1000, four bytes, -1 stopped>: SEQ's play head
  kShow = 0x72,     // <page>: show it (sidecar_ui_show's number), as the Rytm's UP + T keys do
  kKeyMap = 0x73,   // <0 or 1>: the map of the UP keys over the page
  kWants = 0x74,    // from Display: struct Wants; to the mod in seven bits: <page> <feeds, five bytes, low first>
};
constexpr int kHead = 6;              // bytes of a kView before its piece
constexpr uint8_t kCommit = 1;        // kView flags: the view is whole with this piece (which may be empty): show it
constexpr uint8_t kClear = 2;         //   the piece is a length, two bytes: that many from the offset are as defaults()

// HOME, the header and the settings pages. The struct's own pointers stay null: the texts are here.
struct Status {
  sidecar_ui_status_t s;
  char track[SIDECAR_UI_TRACKS][16];  // a voice's machine, "" none
  char note[64];                      // "" none
  char box[12];                       // "" the Rytm
  char voice[SIDECAR_UI_TRACKS][12];  // "" the Rytm's name for it
};

// The Rytm's own pattern (the PAT page, and VOICE's locks are VOICE's)
struct Pattern {
  rytm_pattern_t pat;
  int index;                          // 0..127, -1
  char project[24], kit[24];
  char where[48];                     // "from the Rytm", "fetching..."
  int stale;                          // `where` is a warning
};

// What Display shows of a view nobody has sent yet, and what a sender takes it to have.
template <class T> inline void defaults(T* v) { memset(v, 0, sizeof *v); }
inline void defaults(Status* v) {     // -1: not known
  memset(v, 0, sizeof *v);
  for (int& l : v->s.load) l = -1;
  for (int& l : v->s.vload) l = -1;
  v->s.mac = v->s.drone = v->s.pattern = v->s.usb_shown = -1;
  v->s.screensaver = v->s.ui_style = v->s.ui_look = v->s.ui_contrast = -1;
}
inline void defaults(Pattern* v) { memset(v, 0, sizeof *v), v->index = -1; }

// Feed, its struct. Status is shared: each owner sends the fields it knows (Sender::only). The others have one owner.
#define DISPLAY_FEEDS(F)                                                                                         \
  F(1, kStatus, dpy::Status) F(2, kSeq, sidecar_seq_view_t) F(3, kPattern, dpy::Pattern) F(4, kVoice, sidecar_voice_view_t) \
  F(5, kInserts, sidecar_insfx_view_t) F(6, kMaster, sidecar_mfx_view_t) F(7, kMorph, sidecar_morph_view_t)      \
  F(8, kLoop, sidecar_loop_view_t) F(9, kXy, sidecar_xy_view_t) F(10, kMachine, sidecar_wg_view_t)               \
  F(11, kPreset, sidecar_preset_view_t) F(12, kChop, sidecar_chop_view_t) F(13, kSedit, sidecar_sedit_view_t)    \
  F(14, kSong, sidecar_song_view_t) F(15, kRec, sidecar_rec_view_t) F(16, kScope, sidecar_scope_view_t)          \
  F(17, kHealth, sidecar_status_view_t) F(18, kProject, sidecar_project_view_t)
enum Feed : uint8_t {
#define F(n, id, T) id = n,
  DISPLAY_FEEDS(F)
#undef F
  kFeeds = 19
};
template <class T> struct FeedOf;
#define F(n, id, T) template <> struct FeedOf<T> { static constexpr Feed value = id; };
DISPLAY_FEEDS(F)
#undef F

// What the pages want, sent to Play, Modulation, Library and the mod when it changes, and to one of them that is new.
struct Wants {
  uint32_t serial;            // another one: this Display has nothing yet, send every view whole again
  uint32_t feeds;             // bit n: feed n is on the screen now (Status, Seq and Sedit always are)
  int16_t page;               // sidecar_ui_page
  int16_t machine_voice;      // kMachine: the voice a tap picked, -1 the Rytm's; then what its lists show
  int16_t machine_bank, machine_list;
  uint8_t machine_flags;      // 1 the list, 2 the browser, 4 SELECT UNUSED, 8 the POOL page
  uint8_t xy;                 // kXy: 0 no, 1 a pad shows, 2 HOME's tile only: once a second will do
  int8_t xy_picking;          // the target picker's axis x 4 + slot, -1 closed
  int8_t loop_sel;            // kLoop: the grab shown
  int16_t morph_top;          // kMorph: the first row shown
  int16_t chop_voice;         // kChop: the voice a tap picked, -1 the Rytm's; and the frames its window shows
  uint32_t chop_a, chop_b;
  int16_t preset_kind, preset_folder;
  int32_t preset_first;
  uint8_t scope_source, scope_timebase;
  uint8_t reserved[2];
  bool wants(Feed f) const { return feeds >> f & 1; }
};

// The owner's end of one feed. Each step, while Display wants it: send(display's handle, view, budget). It sends what
// differs from what Display has, at most `budget` bytes (which it lowers), and says true once Display has all of it.
// All services of a box share one 16 KB ring for messages (blob/exb.h), so keep to about 1 KB a step over all feeds.
// A view that changes while its pieces are under way arrives mixed for that one time: keep a copy until send() is true
// where that matters.
template <class T>
class Sender {
 public:
  void reset() { fresh_ = false; }    // a new serial: Display has nothing
  // Only the bytes [from, to) are this owner's (kStatus). Unset: all.
  void only(size_t from, size_t to) { from_ = (uint32_t)from, to_ = (uint32_t)to; }

  // Display has another view than this one, or none
  bool differs(const T& now) const { return !fresh_ || dirty_ || memcmp((const uint8_t*)&now + from_, (const uint8_t*)&sent_ + from_, to_ - from_) != 0; }

  bool send(int display, const T& now, int& budget, bool always = false) {
    const uint8_t* n = (const uint8_t*)&now;
    uint8_t* s = (uint8_t*)&sent_;
    uint8_t m[kHead + kPiece];
    if (!fresh_) {                                   // both ends from the same start
      if (budget < kHead + 2) return false;
      head(m, kClear, from_);
      m[kHead] = (uint8_t)(to_ - from_), m[kHead + 1] = (uint8_t)((to_ - from_) >> 8);
      if (exb_send(display, EXB_EV_MSG, 0, 0, m, kHead + 2, 0)) return false;
      defaults(&sent_);
      budget -= kHead + 2, at_ = from_, dirty_ = fresh_ = true;
    }
    while (at_ < to_) {
      while (at_ + 8 <= to_ && memcmp(n + at_, s + at_, 8) == 0) at_ += 8;
      while (at_ < to_ && n[at_] == s[at_]) ++at_;
      if (at_ >= to_) break;
      uint32_t e = at_ + 1, same = 0;                // up to a gap longer than a head, or a full piece
      for (uint32_t k = e; k < to_ && k < at_ + kPiece && same <= kHead; ++k)
        if (n[k] != s[k]) e = k + 1, same = 0;
        else ++same;
      const int len = (int)(e - at_);
      if (budget < len + kHead) return false;
      head(m, 0, at_);
      memcpy(m + kHead, n + at_, (size_t)len);
      if (exb_send(display, EXB_EV_MSG, 0, 0, m, kHead + len, 0)) return false;   // its queue is full: next step
      memcpy(s + at_, n + at_, (size_t)len);
      budget -= len + kHead, at_ = e, dirty_ = true;
    }
    if (dirty_ || always) {                          // always: a meter's view, which moves by being shown again
      if (budget < kHead) return false;
      head(m, kCommit, 0);
      if (exb_send(display, EXB_EV_MSG, 0, 0, m, kHead, 0)) return false;
      budget -= kHead, dirty_ = false;
    }
    at_ = from_;
    return true;
  }

 private:
  static constexpr uint32_t kPiece = 500;
  static void head(uint8_t* m, uint8_t flags, uint32_t at) {
    m[0] = kView, m[1] = 1, m[2] = FeedOf<T>::value, m[3] = flags, m[4] = (uint8_t)at, m[5] = (uint8_t)(at >> 8);
  }
  T sent_;
  uint32_t from_ = 0, to_ = sizeof(T), at_ = 0;
  bool fresh_ = false, dirty_ = false;
  static_assert(sizeof(T) < 65536, "an offset has two bytes");
};

}  // namespace dpy
