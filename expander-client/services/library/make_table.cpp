// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/make_table.cpp - see make_table.h.
#include "make_table.h"

// Upstream's file: its table_wav_header() is used, the rest is left out by the linker
#define Maker WholeMaker
#include "../../upstream/core/wavetable/wt_make.cpp"
#undef Maker

namespace core {
namespace wt {
namespace make {

namespace {
constexpr int kTrigCost = 32;              // a cos and a sin, in multiply-adds
int upto(int at, int end, int left, int cost) {   // how far a loop may go, one at least
  const int n = left / cost > 1 ? left / cost : 1;
  return end - at < n ? end : at + n;
}
}  // namespace

int Maker::begin(const float* x, int ch, uint32_t n, uint32_t rate, int nframes, float* out) {
  if (!x || !out || (ch != 1 && ch != 2) || !rate || nframes < 1 || nframes > kMaxFrames) return kErrArg;
  if (n < (uint32_t)kMinSelection) return kErrShort;
  x_ = x, ch_ = ch, n_ = n, rate_ = rate, nf_ = nframes, out_ = out;
  method_ = kNone, period_ = voiced_ = peak_ = emax_ = 0, gain_ = 1, pos_ = 0, f_ = i_ = 0;
  memset(T_, 0, sizeof T_), memset(conf_, 0, sizeof conf_), memset(prev_, 0, sizeof prev_);
  st_ = kTrig;
  return 0;
}

int Maker::progress() const {
  switch (st_) {
    case kPeak: return (int)(5ull * pos_ / n_);
    case kDetect: return 5 + 15 * f_ / nf_;
    case kDecide:
    case kSort: return 20;
    case kBuild: return 20 + 75 * f_ / nf_;
    case kLoudest: return 95 + (int)(2ull * pos_ / ((uint64_t)nf_ * kFrameLen));
    case kGain: return 97 + (int)(3ull * pos_ / ((uint64_t)nf_ * kFrameLen));
    case kDone: return 100;
    default: return 0;
  }
}

// ---- the period at frame f_'s place: YIN on a decimated copy, then the same at the full rate around what that found

bool Maker::detect(int* left) {
  switch (part_) {
    case kStart: {
      D_ = (int)(rate_ / 12000);
      if (D_ < 1) D_ = 1;
      const int rd = (int)(rate_ / D_);
      tmin_ = rd / 2000;
      if (tmin_ < 4) tmin_ = 4;
      tmax_ = rd / 40;
      if (tmax_ > 2700 / D_) tmax_ = 2700 / D_;
      if (tmax_ > 1099) tmax_ = 1099;
      const int avail = (int)(n_ / (uint32_t)D_);
      if (2 * tmax_ > avail) tmax_ = avail / 2;
      if (tmax_ < tmin_ + 3) return true;
      W_ = 2 * tmax_;
      from_ = clamp64(place(f_) - (int64_t)W_ * D_ / 2, 0, (int64_t)n_ - (int64_t)W_ * D_);
      sum_ = sum2_ = 0, i_ = 0, part_ = kDecimate;
      return false;
    }
    case kDecimate: {
      const int to = upto(i_, W_, *left, 2 * D_);
      *left -= (to - i_) * 2 * D_;
      for (; i_ < to; ++i_) {
        float a = 0;
        for (int k = 0; k < D_; ++k) a += mono((uint32_t)(from_ + (int64_t)i_ * D_ + k));
        dec_[i_] = a / D_;
        sum_ += dec_[i_];
      }
      if (i_ == W_) sum_ /= W_, part_ = kLevel;
      return false;
    }
    case kLevel:
      *left -= 2 * W_;
      for (int i = 0; i < W_; ++i) dec_[i] -= (float)sum_, sum2_ += (double)dec_[i] * dec_[i];
      if (sum2_ < 1e-9 * W_) return true;
      cmnd_[0] = 1, run_ = 0, i_ = 1, k_ = 0, sum_ = 0, part_ = kYin;
      return false;
    case kYin: {                           // i_: the lag
      const int to = upto(k_, tmax_, *left, 1);
      *left -= to - k_;
      double d = sum_;
      for (; k_ < to; ++k_) {
        const float e = dec_[k_] - dec_[k_ + i_];
        d += (double)e * e;
      }
      sum_ = d;
      if (k_ < tmax_) return false;
      run_ += d;
      cmnd_[i_] = run_ > 0 ? (float)(d * i_ / run_) : 1.0f;
      k_ = 0, sum_ = 0;
      if (++i_ > tmax_) part_ = kDip;
      return false;
    }
    case kDip:
      *left -= 2 * tmax_;
      dip();
      if (!refine()) return true;
      i_ = 0, sum_ = 0, part_ = kLoad;
      return false;
    case kLoad: {
      const int n = Lr_ + hi_ + 1, to = upto(i_, n, *left, 1);
      *left -= to - i_;
      for (; i_ < to; ++i_) xw_[i_] = mono((uint32_t)(from_ + i_)), sum_ += xw_[i_];
      if (i_ == n) sum_ /= n, i_ = 0, part_ = kCentre;
      return false;
    }
    case kCentre: {
      const int n = Lr_ + hi_ + 1, to = upto(i_, n, *left, 1);
      *left -= to - i_;
      for (; i_ < to; ++i_) xw_[i_] -= (float)sum_;
      if (i_ == n) i_ = k_ = 0, num_ = 0, den_ = 1e-20, part_ = kLag;
      return false;
    }
    default: {                             // kLag, i_ of them
      const int t = lo_ + i_, to = upto(k_, Lr_, *left, 3);
      *left -= (to - k_) * 3;
      double num = num_, den = den_;
      for (; k_ < to; ++k_) {
        const float a = xw_[k_], b = xw_[k_ + t], e = a - b;
        num += (double)e * e, den += (double)a * a + (double)b * b;
      }
      num_ = num, den_ = den;
      if (k_ < Lr_) return false;
      dn_[i_] = num / den;
      num_ = 0, den_ = 1e-20, k_ = 0;
      if (++i_ < lags_) return false;
      double best = 1e30;
      int kb = 0;
      for (int k = 0; k < lags_; ++k)
        if (dn_[k] < best) best = dn_[k], kb = k;
      double r = lo_ + kb;
      if (kb > 0 && kb < lags_ - 1) {
        const double dm = dn_[kb - 1], db = dn_[kb], dp = dn_[kb + 1], d = dm - 2 * db + dp;
        if (d > 1e-15) r += 0.5 * (dm - dp) / d;
      }
      T_[f_] = (float)r;
      return true;
    }
  }
}
void Maker::dip() {                        // the first under 0.15, else the lowest
  int tau = -1;
  for (int t = tmin_; t < tmax_; ++t)
    if (cmnd_[t] < 0.15f) {
      while (t + 1 < tmax_ && cmnd_[t + 1] < cmnd_[t]) ++t;
      tau = t;
      break;
    }
  if (tau < 0) {
    tau = tmin_;
    for (int t = tmin_; t < tmax_; ++t)
      if (cmnd_[t] < cmnd_[tau]) tau = t;
  }
  float cf = 1.0f - cmnd_[tau];
  cf = cf < 0 ? 0 : cf > 1 ? 1 : cf;
  double tf = tau;
  if (tau > 1 && tau < tmax_) {
    const double a = cmnd_[tau - 1], b = cmnd_[tau], d = cmnd_[tau + 1], den = a - 2 * b + d;
    if (den > 1e-12) tf += 0.5 * (a - d) / den;
  }
  T0_ = tf * D_;
  conf_[f_] = cf, T_[f_] = (float)T0_;
}
bool Maker::refine() {                     // false: the sample is too short for it
  lo_ = (int)floor(T0_) - D_ - 1, hi_ = (int)ceil(T0_) + D_ + 1;
  if (lo_ < 2) lo_ = 2;
  Lr_ = 4 * (int)T0_;
  if (Lr_ > (int)n_ - hi_ - 1) Lr_ = (int)n_ - hi_ - 1;
  if (Lr_ > kSeg - hi_ - 2) Lr_ = kSeg - hi_ - 2;
  if (Lr_ < (int)T0_ || Lr_ < 16) return false;
  from_ = clamp64(place(f_) - (int64_t)(Lr_ + hi_) / 2, 0, (int64_t)n_ - Lr_ - hi_ - 1);
  lags_ = hi_ - lo_ + 1 < 64 ? hi_ - lo_ + 1 : 64;
  return true;
}

// ---- the periods, kept in step with each other from the clearest on; then their median

bool Maker::voiced_at(int f) const { return T_[f] > 0 && conf_[f] >= kVoicedConf; }
void Maker::decide() {                     // next: kSort for a pitch, else kBuild
  int nv = 0, anchor = 0;
  for (int f = 0; f < nf_; ++f) {
    nv += voiced_at(f);
    if (conf_[f] > conf_[anchor]) anchor = f;
  }
  voiced_ = (float)nv / nf_;
  method_ = kSpectral, period_ = 0, st_ = kBuild;
  if (voiced_ < 0.5f || !voiced_at(anchor)) return;
  const auto pick = [](float t, float prev) {   // t, 2t or t / 2: an octave jump mended
    float best = t, bd = fabsf(logf(t / prev));
    const float cand[2] = {2 * t, 0.5f * t};
    for (float cd : cand) {
      const float d = fabsf(logf(cd / prev));
      if (d < bd - 0.05f) best = cd, bd = d;
    }
    return best;
  };
  for (int dir = 1; dir >= -1; dir -= 2) {
    float prev = T_[anchor];
    for (int f = anchor + dir; f >= 0 && f < nf_; f += dir) {
      if (voiced_at(f)) prev = pick(T_[f], prev);
      T_[f] = prev;
    }
  }
  st_ = kSort, i_ = 0;
}
bool Maker::sort(int* left) {
  for (; i_ < nf_; ++i_) {
    if (*left <= 0) return false;
    const float v = T_[i_];
    int j = i_;
    while (j > 0 && sorted_[j - 1] > v) sorted_[j] = sorted_[j - 1], --j;
    sorted_[j] = v;
    *left -= 4 + 2 * (i_ - j);
  }
  period_ = sorted_[nf_ / 2];
  if (period_ < 4.0f || (float)n_ < 1.5f * period_) period_ = 0;   // (too short for a cycle or two)
  else method_ = kPitched;
  return true;
}

// ---- a frame

void Maker::window() {
  const double T = T_[f_];
  int L = (int)floor(3.0 * T + 0.5);
  if (L > kSeg) L = kSeg;
  if (L > (int)n_) L = (int)n_;
  len_ = L, start_ = (uint32_t)clamp64(place(f_) - L / 2, 0, (int64_t)n_ - L), per_ = T;
  hmax_ = clampi((int)ceil(T / 2.0 - 1e-6) - 1, 1, 512);
  sumw_ = sum_ = 0;
}
void Maker::spectral() {
  int W = n_ >= 2560 ? kFrameLen : (int)(n_ * 4 / 5);
  if (W < 32) W = 32;
  const int Lx = W / 4, span = W + Lx;
  const uint32_t s = (uint32_t)clamp64(place(f_) - span / 2, 0, (int64_t)n_ - span);
  double mean = 0;
  for (int k = 0; k < W; ++k) {
    float v;
    if (k < Lx) {                          // the start fades in from what follows the end
      const float a = (k + 0.5f) / Lx;
      v = mono(s + (uint32_t)k) * sqrtf(a) + mono(s + (uint32_t)(W + k)) * sqrtf(1.0f - a);
    } else {
      v = mono(s + (uint32_t)k);
    }
    xw_[k] = v, mean += v;
  }
  mean /= W;
  for (int k = 0; k < W; ++k) xw_[k] -= (float)mean;
  len_ = W, sumw_ = W, per_ = W;
  hmax_ = clampi((W - 1) / 2, 1, 512);
}
bool Maker::harmonics(int* left) {         // k_: the sample harmonic h_ has come to
  while (h_ <= hmax_) {
    if (*left <= 0) return false;
    if (!k_) {
      const double w = 2.0 * kPi * h_ / per_;
      wr_ = cos(w), wi_ = -sin(w);
      zr_ = cos(w * len_ / 2.0), zi_ = sin(w * len_ / 2.0), sum_ = sum2_ = 0;
      *left -= 2 * kTrigCost;
    }
    const int to = upto(k_, len_, *left, 2);
    *left -= (to - k_) * 2;
    double zr = zr_, zi = zi_, sr = sum_, si = sum2_;
    for (; k_ < to; ++k_) {
      sr += xw_[k_] * zr, si += xw_[k_] * zi;
      const double t = zr * wr_ - zi * wi_;
      zi = zr * wi_ + zi * wr_, zr = t;
    }
    zr_ = zr, zi_ = zi, sum_ = sr, sum2_ = si;
    if (k_ < len_) return false;
    c_[2 * h_] = (float)(2.0 * sr / sumw_), c_[2 * h_ + 1] = (float)(2.0 * si / sumw_);
    ++h_, k_ = 0;
  }
  return true;
}
void Maker::power() {                      // and what this frame is matched with: the one before, the first with a sine
  en_ = 0;
  for (int h = 1; h <= hmax_; ++h) en_ += (double)c_[2 * h] * c_[2 * h] + (double)c_[2 * h + 1] * c_[2 * h + 1];
  float sine[2 * (kNear + 1)] = {0, 0, 0, -1.0f};
  const float* pr = f_ == 0 || emax_ == 0 ? sine : prev_;
  hc_ = hmax_ < kNear ? hmax_ : kNear;
  for (int h = 1; h <= hc_; ++h) {
    ar_[h] = c_[2 * h] * pr[2 * h] + c_[2 * h + 1] * pr[2 * h + 1];
    ai_[h] = c_[2 * h + 1] * pr[2 * h] - c_[2 * h] * pr[2 * h + 1];
  }
}
void Maker::best() {                       // the turn that matches best
  double d = 0;
  const float a = r_[(bs_ + kFrameLen - 1) & (kFrameLen - 1)], b = r_[bs_], cc = r_[(bs_ + 1) & (kFrameLen - 1)];
  const float den = a - 2 * b + cc;
  if (den < -1e-12f) d = 0.5 * (a - cc) / den;
  th_ = 2.0 * kPi * (bs_ + d) / kFrameLen;
}
bool Maker::build(int* left) {
  float* const to_f = out_ + (size_t)f_ * kFrameLen;
  switch (part_) {
    case kStart:
      h_ = 1, i_ = k_ = 0;
      if (method_ == kPitched) return window(), part_ = kWindow, false;
      spectral(), part_ = kHarmonics;
      *left -= 4 * len_;
      if (len_ != kFrameLen) return false;
      memcpy(to_f, xw_, sizeof(float) * kFrameLen);   // (a cycle already)
      return true;
    case kWindow: {
      const int to = upto(i_, len_, *left, kTrigCost);
      *left -= (to - i_) * kTrigCost;
      for (; i_ < to; ++i_) {
        const float w = 0.5f - 0.5f * (float)cos(2.0 * kPi * (i_ + 0.5) / len_);
        xw_[i_] = w;
        sumw_ += w, sum_ += (double)w * mono(start_ + (uint32_t)i_);
      }
      if (i_ == len_) mean_ = (float)(sum_ / sumw_), i_ = 0, part_ = kWeigh;
      return false;
    }
    case kWeigh: {
      const int to = upto(i_, len_, *left, 2);
      *left -= (to - i_) * 2;
      for (; i_ < to; ++i_) xw_[i_] *= mono(start_ + (uint32_t)i_) - mean_;
      if (i_ == len_) part_ = kHarmonics;
      return false;
    }
    case kHarmonics:
      if (harmonics(left)) part_ = method_ == kPitched ? kPower : kSpectrum;
      return false;
    case kPower:
      *left -= 2 * hmax_;
      power();
      i_ = bs_ = 0, part_ = kMatch;
      return false;
    case kMatch: {
      const int to = upto(i_, kFrameLen, *left, 3 * hc_);
      *left -= (to - i_) * 3 * hc_;
      for (; i_ < to; ++i_) {
        float acc = 0;
        for (int h = 1; h <= hc_; ++h) {
          const int m = (h * i_) & (kFrameLen - 1);
          acc += ar_[h] * cs_[m] - ai_[h] * sn_[m];
        }
        r_[i_] = acc;
        if (acc > r_[bs_]) bs_ = i_;
      }
      if (i_ == kFrameLen) best(), i_ = 1, part_ = kTurn;
      return false;
    }
    case kTurn: {                          // c_h e^(i h th)
      const int to = upto(i_, hmax_ + 1, *left, kTrigCost);
      *left -= (to - i_) * kTrigCost;
      for (; i_ < to; ++i_) {
        const double cr = cos(i_ * th_), ci = sin(i_ * th_);
        const float re = c_[2 * i_], im = c_[2 * i_ + 1];
        c_[2 * i_] = (float)(re * cr - im * ci), c_[2 * i_ + 1] = (float)(re * ci + im * cr);
      }
      if (i_ <= hmax_) return false;
      if (en_ > emax_) emax_ = (float)en_;
      if (en_ >= 1e-4 * emax_) {           // (a quiet frame is no reference)
        memset(prev_, 0, sizeof prev_);
        memcpy(prev_ + 2, c_ + 2, sizeof(float) * 2 * hc_);
      }
      part_ = kSpectrum;
      return false;
    }
    case kSpectrum:
      *left -= kFrameLen;
      memset(re_, 0, sizeof re_), memset(im_, 0, sizeof im_);
      for (int h = 1; h <= hmax_; ++h) {
        re_[h] = 0.5f * c_[2 * h], im_[h] = 0.5f * c_[2 * h + 1];
        re_[kFrameLen - h] = re_[h], im_[kFrameLen - h] = -im_[h];
      }
      fft_.start(re_, im_, kFrameLen, +1), part_ = kFft;
      return false;
    default:
      if (!fft_.run(left)) return false;
      memcpy(to_f, re_, sizeof(float) * kFrameLen);
      return true;
  }
}

int Maker::run(int* left) {
  while (*left > 0) {
    switch (st_) {
      case kTrig: {
        const int to = upto(i_, kFrameLen, *left, kTrigCost);
        *left -= (to - i_) * kTrigCost;
        for (; i_ < to; ++i_) {
          const double a = 2.0 * kPi * i_ / kFrameLen;
          cs_[i_] = (float)cos(a), sn_[i_] = (float)sin(a);
        }
        if (i_ == kFrameLen) st_ = kPeak;
        break;
      }
      case kPeak: {
        const uint32_t to = n_ - pos_ < (uint32_t)*left ? n_ : pos_ + (uint32_t)*left;
        *left -= (int)(to - pos_);
        for (; pos_ < to; ++pos_) {
          const float a = fabsf(mono(pos_));
          if (a > peak_) peak_ = a;
        }
        if (pos_ < n_) break;
        if (!(peak_ > 1e-5f)) return st_ = kIdle, kErrSilent;
        st_ = kDetect, f_ = 0, part_ = kStart;
        break;
      }
      case kDetect:
        if (!detect(left)) break;
        part_ = kStart;
        if (++f_ == nf_) st_ = kDecide;
        break;
      case kDecide:
        *left -= 32 * nf_;
        f_ = 0, emax_ = 0;
        decide();
        break;
      case kSort:
        if (sort(left)) st_ = kBuild;
        break;
      case kBuild:
        if (!build(left)) break;
        part_ = kStart;
        if (++f_ == nf_) st_ = kLoudest, pos_ = 0, peak_ = 0;
        break;
      case kLoudest:
      case kGain: {
        const uint32_t total = (uint32_t)nf_ * kFrameLen, to = total - pos_ < (uint32_t)*left ? total : pos_ + (uint32_t)*left;
        *left -= (int)(to - pos_);
        if (st_ == kGain) {
          for (; pos_ < to; ++pos_) out_[pos_] *= gain_;
          if (pos_ == total) return st_ = kDone, 0;
          break;
        }
        for (; pos_ < to; ++pos_) {
          const float a = fabsf(out_[pos_]);
          if (a > peak_) peak_ = a;
        }
        if (pos_ == total) st_ = kGain, pos_ = 0, gain_ = peak_ > 1e-9f ? 0.95f / peak_ : 0.0f;
        break;
      }
      default:
        return 0;
    }
  }
  return 1;
}

}  // namespace make
}  // namespace wt
}  // namespace core
