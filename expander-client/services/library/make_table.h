// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/make_table.h - a wavetable made from a sample (MAKE WT of the sample editor), a bite a step. The maths is
// upstream's Maker (../../upstream/core/wavetable/wt_make.cpp, whose head says how a table is made), operation for operation,
// so the table is the same to the bit. Upstream does up to 400,000 multiply-adds in a step, which holds a control service up
// for longer than it may (../../tests/library/make_check.cpp compares the two).
//
// It has upstream's name and its functions: sedit.cpp finds it as "wt_make.h" (shim/wavetable/wt_make.h).
#pragma once
#define Maker WholeMaker
#include "../../upstream/core/wavetable/wt_make.h"
#undef Maker
#include "levels.h"

namespace core {
namespace wt {
namespace make {

class Maker {
 public:
  int begin(const float* x, int ch, uint32_t n, uint32_t rate, int nframes, float* out);   // 0, kErrShort, kErrArg
  int step() {                             // 1 more to do, 0 done, kErrSilent
    int left = kWork;
    return run(&left);
  }
  int run(int* left);                      // as much as `left` allows, in multiply-adds; takes what it did off it
  int progress() const;                    // 0..100
  Method method() const { return method_; }
  float period() const { return period_; }
  float voiced() const { return voiced_; }

 private:
  static constexpr int kWork = 4096, kSeg = 8192, kNear = 32;   // kNear: the harmonics two frames are matched by
  enum Stage : uint8_t { kIdle, kTrig, kPeak, kDetect, kDecide, kSort, kBuild, kLoudest, kGain, kDone };
  // The parts of a frame's period, then those of the frame itself
  enum Part : uint8_t { kStart, kDecimate, kLevel, kYin, kDip, kLoad, kCentre, kLag, kWindow, kWeigh, kHarmonics, kPower, kMatch, kTurn, kSpectrum, kFft };
  float mono(uint32_t i) const { return ch_ == 1 ? x_[i] : 0.5f * (x_[2 * (size_t)i] + x_[2 * (size_t)i + 1]); }
  int64_t place(int f) const { return nf_ > 1 ? (int64_t)((uint64_t)f * (n_ - 1) / (nf_ - 1)) : n_ / 2; }
  bool voiced_at(int f) const;
  bool detect(int* left);                  // true: this frame's period is known
  void dip();
  bool refine();
  void decide();
  bool sort(int* left);
  bool build(int* left);                   // true: the frame is there
  void window();
  void spectral();
  bool harmonics(int* left);
  void power();
  void best();

  const float* x_;
  float* out_;
  int ch_, nf_;
  uint32_t n_, rate_, pos_;
  Stage st_ = kIdle;
  Part part_;
  Method method_ = kNone;
  float peak_, period_, voiced_, gain_, emax_;
  int f_, i_, k_;                          // the frame; the places in the part's loops
  float T_[kMaxFrames], conf_[kMaxFrames], sorted_[kMaxFrames];
  // the period
  int D_, tmin_, tmax_, W_, lo_, hi_, Lr_, lags_;
  int64_t from_;
  double sum_, sum2_, run_, T0_, num_, den_;
  double dn_[64];
  // the frame
  int h_, hmax_, len_, hc_, bs_;
  uint32_t start_;
  double per_, sumw_, en_, th_;
  double wr_, wi_, zr_, zi_;
  float mean_;
  float c_[2 * 513], prev_[2 * 513], ar_[kNear + 1], ai_[kNear + 1], r_[kFrameLen];
  float xw_[kSeg], dec_[2200], cmnd_[1100];
  float cs_[kFrameLen], sn_[kFrameLen], re_[kFrameLen], im_[kFrameLen];
  levels::Fft fft_;
};

}  // namespace make
}  // namespace wt
}  // namespace core
