// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/nam_file.h - a NAM A2-Lite capture's 1,871 weights out of its file, a .namb or a .nam. The checks and the
// JSON reader are sidecar-firmware ace19d7 core/fx/amp.cpp's parse_namb and JsonScan. That one has the whole text in memory;
// this one is given it in pieces, so that a control service needs no room for half a megabyte.
#pragma once
#include <stdint.h>

namespace nam_file {

constexpr int kWeights = 1871;                  // the only shape the engine runs, at 48 kHz
constexpr uint32_t kFileMax = 512 * 1024;       // larger: not A2-Lite (a .nam of one has 40 to 60 KB)
constexpr uint32_t kNambMax = 16 * 1024;        // the same of a .namb, which has 7,980 bytes

enum Result : int8_t { kOk = 0, kFormat, kTruncated, kCrc, kNotLite, kRate, kNotFinite };

Result namb(const uint8_t* data, uint32_t size, float* w);   // data 4-byte aligned

// A "WaveNet" of one layer array of 3 channels with no condition DSP, or TONE3000's "SlimmableContainer", whose first such
// submodel is taken
class Json {
 public:
  void begin(float* w) { *this = Json(), w_ = w; }
  bool more(const char* text, uint32_t n);      // false: it is no capture (end() says why); the rest need not be read
  Result end();

 private:
  bool open(char c);
  void value(const char* t, bool str);
  bool fail(Result r) { return res_ = r, failed_ = true, false; }
  Result verdict() const;
  void close_model();

  float* w_ = nullptr;
  int wn_ = 0, depth_ = 0, layers_ = 0, channels_ = -1, top_ = 0, tl_ = 0, root_ = 1, subs_ = 0;
  char stack_[24];
  bool want_key_[24];
  char key_[24][16];
  char tok_[48];
  bool in_str_ = false, esc_ = false, in_tok_ = false, wavenet_ = false, other_ = false, cond_ = false, rate_bad_ = false,
       finite_ = true, bad_ = false, failed_ = false, slim_ = false, locked_ = false, over_ = false;
  Result sub_res_ = kFormat, res_ = kFormat;
};

}  // namespace nam_file
