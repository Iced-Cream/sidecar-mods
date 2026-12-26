// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/nam_file.cpp - see nam_file.h.
#include "nam_file.h"

#include <string.h>

#include "core_port.h"

extern "C" {
#include "../../upstream/third_party/nam/embedded/namb/namb_reader.h"
}

namespace nam_file {
namespace {
bool finite(double v) { return v - v == 0.0; }

// A JSON number, or NaN and Infinity, which are not finite. False: no number
bool number(const char* s, double* out) {
  bool neg = false;
  if (*s == '-' || *s == '+') neg = *s == '-', ++s;
  if (!strcmp(s, "NaN") || !strcmp(s, "Infinity") || !strcmp(s, "nan") || !strcmp(s, "inf")) return *out = __builtin_inf(), true;
  uint64_t m = 0;
  int ex = 0, nd = 0;
  bool any = false;
  for (; *s >= '0' && *s <= '9'; ++s, any = true)
    if (nd < 19) m = m * 10 + (uint64_t)(*s - '0'), nd += m != 0;
    else ++ex;
  if (*s == '.')
    for (++s; *s >= '0' && *s <= '9'; ++s, any = true)
      if (nd < 19) m = m * 10 + (uint64_t)(*s - '0'), nd += m != 0, --ex;
  if (!any) return false;
  if (*s == 'e' || *s == 'E') {
    ++s;
    bool down = false;
    if (*s == '-' || *s == '+') down = *s == '-', ++s;
    if (*s < '0' || *s > '9') return false;
    int e = 0;
    for (; *s >= '0' && *s <= '9'; ++s)
      if (e < 10000) e = e * 10 + (*s - '0');
    ex += down ? -e : e;
  }
  if (*s) return false;
  static const double p10[23] = {1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
                                 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
  double v = (double)m;
  if (m) {
    while (ex > 22) v *= 1e22, ex -= 22;
    while (ex < -22) v /= 1e22, ex += 22;
    v = ex >= 0 ? v * p10[ex] : v / p10[-ex];
  }
  *out = neg ? -v : v;
  return true;
}
bool plain(char c) {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-' || c == '+';
}
}  // namespace

Result namb(const uint8_t* d, uint32_t n, float* w) {
  namb_model_t m;
  namb_status_t s = namb_parse(d, n, &m);
  if (s == NAMB_OK) s = namb_verify_crc(d, n);
  if (s == NAMB_ERR_TRUNCATED || s == NAMB_ERR_SIZE) return kTruncated;
  if (s == NAMB_ERR_CRC) return kCrc;
  if (s == NAMB_ERR_ARCH || s == NAMB_ERR_SHAPE) return kNotLite;
  if (s != NAMB_OK) return kFormat;
  if (namb_check_a2lite(&m) != NAMB_OK) return kNotLite;
  if (m.sample_rate > 0 && m.sample_rate != 48000.0) return kRate;
  for (int i = 0; i < kWeights; ++i)
    if (!finite(w[i] = m.weights[i])) return kNotFinite;
  return kOk;
}

// A model object: the top one (root 1), or a SlimmableContainer's submodel (top.config.submodels[i].model, root 5). Its
// fields are found at depths relative to it (o = root - 1)
bool Json::open(char c) {
  if (depth_ >= (int)sizeof stack_) return false;
  if (depth_ == 0 && (c != '{' || top_)) return false;   // one object at the top
  const int o = root_ - 1;
  if (depth_ == 2 + o && !strcmp(key_[o], "config") && !strcmp(key_[o + 1], "condition_dsp")) cond_ = true;
  if (depth_ == 3 + o && stack_[2 + o] == '[' && !strcmp(key_[o], "config") && !strcmp(key_[o + 1], "layers") && c == '{') ++layers_;
  if (depth_ == 4 && c == '{' && stack_[2] == '[' && !strcmp(key_[0], "config") && !strcmp(key_[1], "submodels") && !strcmp(key_[3], "model")) {
    root_ = 5;                                  // a submodel: a candidate of its own
    wavenet_ = other_ = cond_ = rate_bad_ = false, finite_ = true, wn_ = 0, layers_ = 0, channels_ = -1;
  }
  stack_[depth_] = c, want_key_[depth_] = c == '{', key_[depth_][0] = 0;
  ++depth_;
  return true;
}
Result Json::verdict() const {
  if (!wavenet_ && !other_) return kFormat;     // no "architecture": not a NAM model
  if (other_ || cond_ || layers_ != 1 || (channels_ != -1 && channels_ != 3) || wn_ != kWeights) return kNotLite;
  return !finite_ ? kNotFinite : rate_bad_ ? kRate : kOk;
}
void Json::close_model() {                      // a submodel's object closed (depth back to 4)
  if (!locked_) {
    const Result p = verdict();
    if (p == kOk) locked_ = true;               // its weights stay
    else if (sub_res_ == kFormat || p == kNotLite) sub_res_ = p;
  }
  ++subs_;
  root_ = 1;
}
void Json::value(const char* t, bool str) {
  const int d = depth_;
  if (d < 1) return void(bad_ = true);
  const char* k = stack_[d - 1] == '{' ? key_[d - 1] : "";
  const bool null = !str && !strcmp(t, "null"), lit = !str && (null || !strcmp(t, "true") || !strcmp(t, "false"));
  double v = 0;
  if (!str && !lit && !number(t, &v)) return void(bad_ = true);
  if (d == 1 && !strcmp(k, "architecture") && str) slim_ = !strcmp(t, "SlimmableContainer");
  const int o = root_ - 1, r = d - o;           // r: the depth within the model object
  if (r < 1) return;
  if (r == 1 && !strcmp(k, "architecture") && str) {
    if (!(o == 0 && slim_)) wavenet_ = !strcmp(t, "WaveNet"), other_ = !wavenet_;
  } else if (r == 1 && !strcmp(k, "sample_rate") && !str && !lit) {
    if (v > 0 && v != 48000.0) rate_bad_ = true;
  } else if (r == 2 && stack_[1 + o] == '[' && !strcmp(key_[o], "weights")) {
    if (str || lit) return void(bad_ = true);
    if (locked_) return;                        // a submodel is taken: the rest only checked for syntax
    if (!finite(v)) finite_ = false;
    if (wn_ < kWeights) w_[wn_] = (float)v;
    if (wn_ < 1 << 30) ++wn_;
  } else if (r == 2 && !strcmp(key_[o], "config") && !strcmp(k, "condition_dsp") && !null) {
    cond_ = true;
  } else if (r == 4 && stack_[2 + o] == '[' && stack_[3 + o] == '{' && !strcmp(key_[o], "config") && !strcmp(key_[o + 1], "layers") &&
             layers_ == 1 && !strcmp(k, "channels") && !str && !lit) {
    channels_ = (int)v;
  }
}

bool Json::more(const char* text, uint32_t n) {
  if (failed_) return false;
  for (uint32_t i = 0; i < n && !over_; ++i) {
    const char ch = text[i];
    if (in_str_) {
      if (esc_ || (ch != '\\' && ch != '"')) {
        esc_ = false;
        if (tl_ < (int)sizeof tok_ - 1) tok_[tl_++] = ch;
      } else if (ch == '\\') {
        esc_ = true;
      } else {
        in_str_ = false, tok_[tl_] = 0;
        if (depth_ > 0 && stack_[depth_ - 1] == '{' && want_key_[depth_ - 1]) {
          sniprintf(key_[depth_ - 1], sizeof key_[0], "%.15s", tok_);
          want_key_[depth_ - 1] = false;
        } else if (value(tok_, true); bad_) {
          return fail(kFormat);
        }
      }
      continue;
    }
    if (in_tok_) {
      if (plain(ch)) {
        if (tl_ >= (int)sizeof tok_ - 1) return fail(kFormat);
        tok_[tl_++] = ch;
        continue;
      }
      in_tok_ = false, tok_[tl_] = 0;
      if (value(tok_, false); bad_) return fail(kFormat);
    }
    const char in = depth_ ? stack_[depth_ - 1] : 0;
    switch (ch) {
      case ' ': case '\t': case '\n': case '\r': break;
      case '"':
        if (!in) return fail(kFormat);
        in_str_ = true, tl_ = 0;
        break;
      case '{': case '[':
        if (!open(ch)) return fail(kFormat);
        break;
      case '}': case ']':
        if (in != (ch == '}' ? '{' : '[')) return fail(kFormat);
        if (--depth_ == 0) ++top_;
        if (root_ == 5 && depth_ == 4) close_model();
        break;
      case ':':
        if (in != '{' || want_key_[depth_ - 1]) return fail(kFormat);
        break;
      case ',':
        if (!in) return fail(kFormat);
        if (in == '{') want_key_[depth_ - 1] = true;
        break;
      case 0:
        if (in) return fail(kTruncated);
        over_ = true;                           // a NUL after the object: the end
        break;
      default:
        if (!in || !((ch >= '0' && ch <= '9') || ch == '-' || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'))) return fail(kFormat);
        in_tok_ = true, tl_ = 0, tok_[tl_++] = ch;
        break;
    }
  }
  return true;
}
Result Json::end() {
  if (failed_) return res_;
  if (in_str_ || depth_) return kTruncated;
  if (in_tok_ || top_ != 1) return kFormat;
  if (slim_) return locked_ ? kOk : subs_ ? sub_res_ : kFormat;
  return verdict();
}

}  // namespace nam_file
