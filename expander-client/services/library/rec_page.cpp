// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/rec_page.cpp - see rec_page.h. In place of upstream's pi/engine/rec_pi.cpp RuiPoll (what the page asks for,
// and what it is told) and of page_scope.cpp's meters (sidecar-firmware ace19d7).
#include "rec_page.h"

#include <string.h>

#include "status_page.h"
#include "ui/extra.h"
#include "ui/widgets.h"

using namespace core;

namespace {
constexpr uint32_t kFrame = 70000;           // between two pictures, us: the meters move at each (upstream: 66 ms at least)
constexpr uint32_t kErrorShows = 3000000;
constexpr uint32_t kMeters = 1000000;        // RECORDER goes on for two seconds

recorder::Recorder* rec_;
uint64_t step_us, meters_at;
bool metered;
uint64_t rec_error_at, play_error_at;        // when a refusal came, 0 none
char rec_error[32], play_error[32];
uint16_t peak[ui::kTapCh], touch_peak[ui::kTapCh];
bool fx_in;                                  // AUDIO IN has the FX return

void put(char* to, unsigned cap, const char* from) { sniprintf(to, cap, "%s", from); }
// A take's name as the page can show it: its last 11 characters, where the number is. Upstream's page has the first 11,
// "MYPROJECT_T": all takes of a project look the same
const char* tail(const char* take) {
  const size_t n = strlen(take);
  return n > 11 ? take + n - 11 : take;
}

// What the page asked for, in the console's words
bool run(recorder::Recorder& r, const char* line, char* error, uint64_t* at) {
  char text[200];
  txt::Out o(text, sizeof text);
  const bool ok = r.command(line, &o) > 0;
  if (ok) return error[0] = 0, true;
  const char* why = txt::find(text, ' ');     // ("rec: why")
  put(error, sizeof rec_error, why ? why + 1 : text), *at = step_us;
  return false;
}
void requests(recorder::Recorder& r) {
  const unsigned pressed = ui::remote_rec_toggles();
  if (pressed) {                              // T1..T8 the tracks' channels, T9 MASTER, T10 and T11 IN L and R
    uint32_t m = r.sources();
    for (int k = 0; k < 11; ++k)
      if (pressed >> k & 1) m ^= 1u << (k < 8 ? rec::kIn + 2 + k : k == 8 ? rec::kMaster : rec::kIn + k + 1);
    const char* why = "";
    if (!r.choose(m, &why)) put(rec_error, sizeof rec_error, why), rec_error_at = step_us;
  }
  ui::PlayInput in;
  char line[32];
  if (ui::remote_play_take(&in)) {
    const recorder::Shown s = r.shown();
    const auto to = [&](const char* what, int v) {
      sniprintf(line, sizeof line, "play=%s:%d", what, v < 0 ? 0 : v);
      run(r, line, play_error, &play_error_at);
    };
    if (in.level) to("level", s.level + in.level);
    if (in.take) to("take", s.take_i + in.take);   // right: an older one
    if (in.channel) to("ch", r.shown().ch_i + in.channel);
    if (in.toggle) run(r, s.play >= recorder::kPlaying ? "play=stop" : "play=start", play_error, &play_error_at);
  }
  const int ask = ui::remote_rec_take();
  if (ask) run(r, ask == ui::kRecStart ? "rec=start" : ask == ui::kRecArm ? "rec=arm" : "rec=stop", rec_error, &rec_error_at);
}
void state(const recorder::Recorder& r) {
  if (rec_error[0] && step_us - rec_error_at > kErrorShows) rec_error[0] = 0;
  if (play_error[0] && step_us - play_error_at > kErrorShows) play_error[0] = 0;
  const recorder::Shown s = r.shown();
  ui::PlayInfo p = {};
  p.state = s.play, p.level = (uint8_t)s.level, p.ch_i = (uint8_t)s.ch_i, p.channels = (uint8_t)s.chs;
  p.take_i = (uint8_t)s.take_i, p.takes = (uint8_t)(s.takes > 255 ? 255 : s.takes), p.pos_ms = s.pos / 48, p.len_ms = s.len / 48;
  put(p.take, sizeof p.take, tail(s.sel)), put(p.channel, sizeof p.channel, s.channel);
  put(p.error, sizeof p.error, play_error[0] ? play_error : s.play_error);
  ui::remote_play(p);
  ui::RecInfo i = {};
  i.state = (uint8_t)(s.state + ui::kRecIdle);
  i.secs = s.frames / 48000;
  const struct exb_board b = status_page::board();
  i.free_mb = b.card_free_mb, i.total_mb = b.card_mb, i.need_kbps = s.need;
  i.in_mask = (uint16_t)((r.sources() >> rec::kIn & 0xFFF) | (r.sources() >> rec::kMaster & 1 ? 3 : 0));
  i.ch_select = true;
  put(i.take, sizeof i.take, tail(s.take));
  put(i.error, sizeof i.error, rec_error[0] ? rec_error : s.ready ? s.error : "THE RECORDER IS OFF");
  ui::remote_rec(i);
  fx_in = s.fx;
}
void step(uint64_t now) {
  step_us = now;
  requests(*rec_);
  rec_page::meters(now);
  state(*rec_);
}
}  // namespace

namespace core {
namespace ui {
void tap_take_peaks(uint16_t out[kTapCh]) {
  for (int c = 0; c < kTapCh; ++c) out[c] = peak[c], peak[c] = 0;
}

// ---- upstream core/ui/page_scope.cpp, the meters: MAIN L R, the 8 voices in track order, IN L R
static const char* const kChName[8] = {"BD", "SD", "RS", "BT", "LT", "MT", "CH", "CY"};

// dB x 2 below full scale: 12.04 x (log2 32767 - log2 p), log2 from the leading bit and the next 8 (within 0.1 dB)
static int db2_below(uint32_t p) {
  if (p == 0) return kMeterFloor;
  if (p > 32767) p = 32767;
  int e = 31 - __builtin_clz(p);
  int frac = e >= 8 ? (int)((p >> (e - 8)) & 0xFF) : (int)((p << (8 - e)) & 0xFF);
  // log2(1 + f) ~ f + 0.343 f (1 - f) (within 0.004)
  int l = e * 256 + frac + (frac * (256 - frac) * 88 >> 16);
  int d = ((15 * 256 - l) * 3082) >> 16;   // log2 32767 ~ 15
  return d < 0 ? 0 : d > kMeterFloor ? kMeterFloor : d;
}
void Meters::reset() {
  for (int c = 0; c < kTapCh; ++c) level[c] = hold[c] = kMeterFloor, hold_ms[c] = 0;
  last_ms = 0;
}
void Meters::update(const uint16_t peaks[kTapCh], uint32_t ms) {
  uint32_t dt = last_ms ? ms - last_ms : 0;
  last_ms = ms;
  int fall = (int)(dt * 48 / 1000);   // 24 dB a second
  for (int c = 0; c < kTapCh; ++c) {
    int d = db2_below(peaks[c]), l = level[c] + fall;
    level[c] = (uint8_t)(d < l ? d : l > kMeterFloor ? kMeterFloor : l);
    if (d <= hold[c]) hold[c] = (uint8_t)d, hold_ms[c] = ms;
    else if (ms - hold_ms[c] > 1000) {
      int h = hold[c] + fall;
      hold[c] = (uint8_t)(h > level[c] ? level[c] : h);
    }
  }
}
int Meters::x(int i) { return i < 2 ? 3 + 8 * i : i < 10 ? 24 + 11 * (i - 2) : 112 + 8 * (i - 10); }
int Meters::pos(int i) const {
  if (!main_right) return x(i);
  return i < 2 ? 90 + 8 * i : i < 10 ? 2 + 11 * (i - 2) : 112 + 8 * (i - 10);
}
void Meters::draw(Canvas& c, int y, int h, int slot0) const {
  for (int i = 0; i < kTapCh; ++i) {
    int x = pos(i);
    int fill = (kMeterFloor - level[i]) * h / kMeterFloor, hv = (kMeterFloor - hold[i]) * h / kMeterFloor;
    c.hline(x, x + 4, y + h - 1, kDither);   // the floor
    if (fill > 0) c.fill(Rect{(int16_t)x, (int16_t)(y + h - fill), 5, (int16_t)fill}, kOn);
    if (hv > 0 && hv > fill) c.hline(x, x + 4, y + h - hv, kOn);
  }
  c.put_text(slot0, kRSmall, pos(0) + 7, y + h + 2, "MAIN", kAlignCentre);
  for (int v = 0; v < 8; ++v) c.put_text(slot0 + 1 + v, kRSmall, pos(2 + v) + 2, y + h + 2, kChName[v], kAlignCentre);
  c.put_text(slot0 + 9, kRSmall, 118, y + h + 2, fx_in ? "FX" : "IN", kAlignCentre);
}
}  // namespace ui
}  // namespace core

namespace rec_page {
const pages::Page kPage = {&ui::kRecPage, 7, kFrame, rec_page::opened, nullptr, ::step};

void opened() { metered = false, memset(peak, 0, sizeof peak); }   // (what an earlier page left)

void meters(uint64_t now) {
  if (!metered || now - meters_at >= kMeters) metered = rec_->meters(), meters_at = now;
}
void begin(recorder::Recorder* r) {
  rec_ = r, step_us = exb_now(), metered = false, meters_at = 0;
  rec_error[0] = play_error[0] = 0;
  ui::PlayInput in;                           // (what an instance before this one left)
  ui::remote_rec_take(), ui::remote_rec_toggles(), ui::remote_play_take(&in);
  state(*r);                                  // (without one the page is not there)
}

bool msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (n < 2 + 2 * ui::kTapCh || d[0] != 'R' || d[1] != 'I' || who != rec_->recorder()) return false;
  for (int c = 0; c < ui::kTapCh; ++c) {
    const uint16_t v = (uint16_t)(d[2 + 2 * c] | d[3 + 2 * c] << 8);
    if (v > peak[c]) peak[c] = v > 32767 ? 32767 : v;
    if (v > touch_peak[c]) touch_peak[c] = v > 32767 ? 32767 : v;
  }
  return true;
}
void touch_peaks(uint16_t out[12]) {
  static_assert(ui::kTapCh == 12, "the box's channels");
  memcpy(out, touch_peak, sizeof touch_peak), memset(touch_peak, 0, sizeof touch_peak);
}
}  // namespace rec_page
