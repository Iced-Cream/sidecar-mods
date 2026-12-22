// SPDX-License-Identifier: GPL-3.0-or-later
// services/display/pipe.h - between step() (the control core) and draw() (the drawing lane, which may stop at any
// instruction while step() goes on): nobody waits. Whole views go through three buffers each, what has an order
// through a ring each way.
#pragma once
#include <stdint.h>
#include <string.h>

#include "display_feed.h"
#include "touch_cal.h"

namespace pipe {

template <class T> inline T load(const T* p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
template <class T> inline void store(T* p, T v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }

// One writer, one reader: messages of up to 255 bytes, a kind before each.
template <uint32_t N>
class Ring {
 public:
  uint32_t room() const { return N - (w_ - load(&r_)); }
  bool put(uint8_t kind, const void* data, int n) {
    if (n > 255 || room() < (uint32_t)n + 2) return false;
    uint32_t w = w_;
    b_[w++ % N] = kind, b_[w++ % N] = (uint8_t)n;
    for (int i = 0; i < n; ++i) b_[w++ % N] = ((const uint8_t*)data)[i];
    store(&w_, w);
    return true;
  }
  int get(uint8_t* kind, uint8_t* data) {   // the length, -1 nothing there; data: 256 bytes
    uint32_t r = r_;
    if (r == load(&w_)) return -1;
    *kind = b_[r++ % N];
    const int n = b_[r++ % N];
    for (int i = 0; i < n; ++i) data[i] = b_[r++ % N];
    data[n] = 0;
    store(&r_, r);
    return n;
  }

 private:
  uint8_t b_[N];
  uint32_t w_, r_;
};

// The newest whole view: the writer fills back(), then publish(); the reader's take() is true when there is a newer
// one than front().
class Triple {
 public:
  void init(uint8_t* mem, uint32_t bytes) {
    for (int i = 0; i < 3; ++i) b_[i] = mem + i * bytes;
    back_ = 0, mid_ = 1, front_ = 2;
  }
  uint8_t* back() { return b_[back_]; }
  void publish() { back_ = __atomic_exchange_n(&mid_, (uint8_t)(back_ | kNew), __ATOMIC_ACQ_REL) & 3; }
  bool take() {
    if (!(load(&mid_) & kNew)) return false;
    front_ = __atomic_exchange_n(&mid_, front_, __ATOMIC_ACQ_REL) & 3;
    return true;
  }
  const uint8_t* front() const { return b_[front_]; }

 private:
  static constexpr uint8_t kNew = 4;
  uint8_t* b_[3];
  uint8_t back_, mid_, front_;
};

enum ToDraw : uint8_t {
  kView,        // <feed>: a newer one is there
  kTouch,       // struct Touch
  kShow,        // <page>
  kKeyMap,      // <0 or 1>
  kBlank,       // <1 the screen saver, 0 its end>
  kRedraw,      // the canvas is black: all of it
  kHook,        // tests only (tests/display/hooks.c)
};
struct Touch {
  int16_t x, y;                       // the canvas's pixels
  uint8_t what, finger;               // 0 down, 1 move, 2 up
};
enum ToStep : uint8_t { kLine, kWants };

// Display's own settings, kept in a record: upstream's /.rytm/display.txt
struct Settings {
  uint8_t version;                    // kVersion
  uint8_t style, look, contrast;      // uistyle=, uilook=, uicontrast=
  uint8_t bright;                     // brightness=: percent
  uint8_t touch_hidden;               // touchtest=0
  uint16_t saver;                     // screensaver=: minutes, 0 never
  uint16_t w, h;                      // res=: the pages' size, 0 by the display's
  uint32_t calibrated;                // touchcal=
  touch_cal_t cal;
  static constexpr uint8_t kVersion = 1;
};

struct Pipe {
  Triple view[dpy::kFeeds];
  Triple settings;
  Ring<8192> down;                    // to draw()
  Ring<4096> up;                      // to step()
  uint32_t tick;                      // step(): now, milliseconds, for the draw asked for
  int32_t playhead;                   // step(): SEQ's
  uint32_t drawn;                     // draw(): how many have ended
  uint32_t due;                       // draw(): milliseconds from `tick` until the pages move by themselves, kNever
};
constexpr uint32_t kNever = 0xFFFFFFFF;

constexpr uint32_t kBytes[dpy::kFeeds] = {0,
#define F(n, id, T) sizeof(T),
  DISPLAY_FEEDS(F)
#undef F
};

}  // namespace pipe
