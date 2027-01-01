// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/web_voice.h - the web page's Tracks and Voice pages (upstream's web-next, Voices), over ../common/web.h:
//   topic "voices"   the touchscreen's VOICE page (touch_voice.cpp) as upstream's pi/engine/voiceview_json.h writes it, without
//                    its "gen" and, as upstream's web page, without the pattern's locks. Each 200 ms while a page wants it, sent
//                    when it is another than the last
// The machines themselves ("machines", "src"; status_page.h) are members of the status, pushed on their own as they change, so the
// recorder's and sampler's part does not carry them twice a second. So are the runtime's figures (status_page.h figures()), once a
// second while a page is open and when they are others than the last.
//
//   to the mod:  'P' 'Y' 0|1   a page shows the selected track: 'P' 'K' (touch.h) is wanted though VOICE does not show. Said again
//                each 5 s while one does
#pragma once
#include "../common/web.h"
#include "../common/web_json.h"
#include "status_page.h"
#include "text.h"
#include "touch.h"

namespace web_voice {

inline const char* const kTopics[] = {"voices"};

inline void json(const sidecar_voice_view_t& v, web::Json& o) {
  if (!v.valid) return (void)o.s("{\"valid\":false}");
  o.s("{\"valid\":true,\"track\":").i(v.track).s(",\"machine\":").i(v.machine).s(",\"sidecar\":").flag(v.sidecar).s(",\"name\":").str(v.name);
  o.s(",\"val\":").list(v.val, 8).s(",\"label\":[");
  for (int k = 0; k < 8; ++k) o.s(k ? "," : "").str(v.label[k]);
  static const char* const kMode[] = {"plain", "fm", "multi", "daisy"};
  o.s("],\"pattern\":-1,\"locks\":[],\"trig\":[],\"mode\":\"").s(kMode[v.mode & 3]).s("\"");
  if (v.mode == SVV_FM) {
    o.s(",\"fm\":{\"name\":").str(v.fm_name).s(",\"alg\":").i(v.fm_alg).s(",\"fb\":").i(v.fm_fb).s(",\"cols\":").i(v.fm_ncols).s(",\"levels\":").i(v.fm_nlev);
    o.s(",\"col\":").list(v.fm_col, 6).s(",\"lev\":").list(v.fm_lev, 6).s(",\"mod\":").list(v.fm_mod, 6).s(",\"car\":").i(v.fm_car);
    o.s(",\"fbSrc\":").i(v.fm_fb_src).s(",\"fbDst\":").i(v.fm_fb_dst).s(",\"out\":").list(v.fm_out, 6).s(",\"freq\":[");
    for (int k = 0; k < 6; ++k) o.s(k ? "," : "").str(v.fm_freq[k]);
    o.s("]}");
  } else if (v.mode == SVV_MULTI) {
    const int n = v.ms_nz < 0 ? 0 : v.ms_nz > SVV_ZONES ? SVV_ZONES : v.ms_nz;
    o.s(",\"multi\":{\"inst\":").str(v.ms_inst).s(",\"ready\":").flag(v.ms_ready).s(",\"lo\":").list(v.ms_lo, n).s(",\"hi\":").list(v.ms_hi, n);
    o.s(",\"root\":").list(v.ms_root, n).s(",\"vel\":").list(v.ms_vel, n).s(",\"keys\":").list(v.ms_keys, 16).s("}");
  } else if (v.mode == SVV_DAISY) {
    const int n = v.dz_n < 0 ? 0 : v.dz_n > SVV_MODES ? SVV_MODES : v.dz_n;
    o.s(",\"daisy\":{\"model\":").i(v.dz_model).s(",\"ratio\":").list(v.dz_ratio, n).s(",\"ring\":").list(v.dz_ring, n).s("}");
  }
  o.s("}");
}

class Voice {
 public:
  web::Topics<1> topics;
  void init() { topics.init(kTopics), n_ = 0, side_ = 0, filling_ = on_ = false, other_ = true, at_ = said_ = told_ = 0, figures_[0] = 0; }
  void machines() { other_ = true; }               // they may be others
  void step(web::Page* web, uint64_t now) {
    if (topics.opened()) other_ = true, told_ = 0, figures_[0] = 0;
    if (other_ && topics.any() && !web->busy()) {
      txt::Out o(status_, sizeof status_);
      status_page::json(&o);
      if (!o.full && web->push(0, "status", status_, o.n)) other_ = false;
    }
    if (topics.any() && (!told_ || now - told_ >= kFiguresUs) && !web->busy()) {
      txt::Out o(status_, sizeof status_);
      status_page::figures(&o);
      if (txt::same(status_, figures_) || o.full) told_ = now;
      else if (web->push(0, "status", status_, o.n)) told_ = now, txt::copy(figures_, sizeof figures_, status_);
    }
    const bool on = topics.every(0, kLeastMs, kMs) != 0;
    if (on != on_ || (on && now - said_ >= kSayUs)) {
      const uint8_t m[3] = {'P', 'Y', on};
      if (exb_tell(m, sizeof m) == 0) said_ = now, on_ = on;
    }
    if (!on || (!filling_ && !due(now))) return;
    if (!filling_) at_ = now, filling_ = true;
    const sidecar_voice_view_t* v = touch::web_voice();
    if (!v || web->busy()) return;                 // (the last one may be on its way still)
    filling_ = false;
    web::Json o(text_[side_ ^ 1], sizeof text_[0]);
    json(*v, o);
    if (o.cut) return;                             // (does not happen: the fullest is 32 zones)
    const bool news = o.n != n_ || memcmp(text_[0], text_[1], (size_t)o.n) != 0;
    if (topics.push(*web, 0, o.b, o.n, news)) side_ ^= 1, n_ = o.n;
  }
  uint32_t until(uint64_t now) const {             // microseconds until step() has work, ~0u none
    const uint32_t every = topics.every(0, kLeastMs, kMs) * 1000;
    if (topics.any() && (other_ || !told_ || now - told_ >= kFiguresUs)) return kFillUs;
    const uint32_t a = voice_until(now, every), b = topics.any() ? (uint32_t)(kFiguresUs - (now - told_)) : ~0u;
    return a < b ? a : b;
  }

 private:
  uint32_t voice_until(uint64_t now, uint32_t every) const {
    return !every ? (on_ ? 0 : ~0u) : filling_ ? kFillUs : due(now) ? 0 : (uint32_t)(every - (now - at_));
  }
  static constexpr uint32_t kLeastMs = 100, kMs = 200, kSayUs = 5000000, kFiguresUs = 1000000, kFillUs = 1000;
  bool due(uint64_t now) const { return !at_ || topics.due(0) || now - at_ >= topics.every(0, kLeastMs, kMs) * 1000ull; }
  char text_[2][2048], status_[768], figures_[320];            // figures_: as they went out last
  int n_, side_;                                   // of the last that went out, and which of the two it is
  bool filling_, on_, other_;                      // other_: the status's members are to be sent
  uint64_t at_, said_, told_;                       // told_: when the figures went out last
};

}  // namespace web_voice
