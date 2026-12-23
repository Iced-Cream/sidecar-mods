// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/rec_page.cpp - see rec_page.h. In place of upstream's pi/engine/rec_pi.cpp RuiPoll (what the page asks for,
// and what it is told) and of the parts of core/ui/remote.cpp and page_scope.cpp (its meters) the page needs
// (sidecar-firmware ace19d7).
#include "rec_page.h"

#include <string.h>

#include "../common/box_keys.h"
#include "../common/list_turn.h"
#include "../common/rytm_font.h"
#include "ui/extra.h"
#include "ui/widgets.h"

using namespace core;

namespace {
constexpr int kFromMod = 0x3FFF;
constexpr int kCodeRec = 7;                  // UP + T7
constexpr uint8_t kTrigLeds = 0x34;
constexpr uint32_t kFrame = 70000;           // between two pictures, us: the meters move at each (upstream: 66 ms at least)
constexpr uint32_t kErrorShows = 3000000;
constexpr uint32_t kMeters = 1000000;        // RECORDER goes on for two seconds

box_keys::Table keys;
bool open_, func, masked, lit_on;
uint8_t lit[16];
uint64_t step_us, drawn_at, meters_at;
bool metered;
uint64_t rec_error_at, play_error_at;        // when a refusal came, 0 none
char rec_error[32], play_error[32];
uint32_t picture_ms;                         // step to draw()
uint32_t peak[ui::kTapCh];
bool fx_in;                                  // AUDIO IN has the FX return

void put(char* to, unsigned cap, const char* from) { sniprintf(to, cap, "%s", from); }
// A take's name as the page can show it: its last 11 characters, where the number is. Upstream's page has the first 11,
// "MYPROJECT_T": all takes of a project look the same
const char* tail(const char* take) {
  const size_t n = strlen(take);
  return n > 11 ? take + n - 11 : take;
}

void mask() {                                // the keys it takes: all it knows, but the pushes of E to H and LEVEL
  uint8_t m[box_keys::kKeys / 8] = {};
  for (int k = 0; k < box_keys::kKeys; ++k) {
    const int c = keys.code[k];
    if (c != box_keys::kNone && (c < box_keys::kPush + 4 || c > box_keys::kPush + 8)) m[k >> 3] |= (uint8_t)(1u << (k & 7));
  }
  masked = exb_keys(m, sizeof m, 1) == 0;
}
void leds(bool on) {
  uint8_t b[3 + 16] = {kTrigLeds, 1, on};
  if (!on) {
    if (lit_on) exb_tell(b, 3);
    lit_on = false;
  } else if (ui::kRecPage.leds_now(b + 3) && (!lit_on || memcmp(lit, b + 3, 16)) && exb_tell(b, sizeof b) == 0) {
    memcpy(lit, b + 3, 16), lit_on = true;
  }
}
void key(int code, bool down) {
  if (code == box_keys::kFunc) func = down;
  if (!down || code == box_keys::kFunc || ui::kRecPage.key(code)) return;
  if (code == box_keys::kNo) exb_page(0);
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
  i.secs = s.frames / 48000;                  // (the card's free space is not known: none is shown)
  i.in_mask = (uint16_t)((r.sources() >> rec::kIn & 0xFFF) | (r.sources() >> rec::kMaster & 1 ? 3 : 0));
  i.ch_select = true;
  put(i.take, sizeof i.take, tail(s.take));
  put(i.error, sizeof i.error, rec_error[0] ? rec_error : s.ready ? s.error : "THE RECORDER IS OFF");
  ui::remote_rec(i);
  __atomic_store_n(&fx_in, s.fx, __ATOMIC_RELAXED);
}
}  // namespace

namespace core {
uint32_t now_ms() { return (uint32_t)(step_us / 1000); }
namespace ui {
void tap_take_peaks(uint16_t out[kTapCh]) {
  for (int c = 0; c < kTapCh; ++c) out[c] = (uint16_t)__atomic_exchange_n(&peak[c], 0u, __ATOMIC_RELAXED);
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
  c.put_text(slot0 + 9, kRSmall, 118, y + h + 2, __atomic_load_n(&fx_in, __ATOMIC_RELAXED) ? "FX" : "IN", kAlignCentre);
}
}  // namespace ui
}  // namespace core

namespace rec_page {
void begin() {
  open_ = func = masked = lit_on = metered = false;
  drawn_at = meters_at = 0;
  rec_error[0] = play_error[0] = 0;
  keys.reset();
  ui::PlayInput in;                           // (what an instance before this one left)
  ui::remote_rec_take(), ui::remote_rec_toggles(), ui::remote_play_take(&in);
}

bool event(const struct exb_event& e) {
  switch (e.type) {
    case EXB_EV_PAGE:
      if (e.b && !open_) open_ = true, drawn_at = 0, metered = false;
      if (!e.b && open_) open_ = func = false, leds(false);
      return true;
    case EXB_EV_KEY:
      if (open_ && e.a < (uint32_t)box_keys::kKeys && keys.code[e.a] != box_keys::kNone) key(keys.code[e.a], e.b != 0);
      return true;
    case EXB_EV_ENCODER:
      if (open_ && e.a < 8 && ui::kRecPage.encs_now() >> e.a & 1) ui::kRecPage.enc((int)e.a, (int)(int32_t)e.b, func);
      return true;
    default:
      return false;
  }
}

bool msg(uint16_t who, const uint8_t* d, uint32_t n, const recorder::Recorder& r) {
  if (who == kFromMod && n >= 3 && d[0] == 'P' && d[1] == 'O') {
    if (d[2] == kCodeRec && !open_) exb_page(1);
    return true;
  }
  if (who == kFromMod && n >= 2 && d[0] == rytm_font::kOp && d[1] == 1) return rytm_font::take(d + 2, (int)n - 2), true;
  if (n < 2 + 2 * ui::kTapCh || d[0] != 'R' || d[1] != 'I' || who != r.recorder()) return false;
  for (int c = 0; c < ui::kTapCh; ++c) {
    const uint32_t v = d[2 + 2 * c] | (uint32_t)d[3 + 2 * c] << 8, now = __atomic_load_n(&peak[c], __ATOMIC_RELAXED);
    if (v > now) __atomic_store_n(&peak[c], v > 32767 ? 32767 : v, __ATOMIC_RELAXED);
  }
  return true;
}

void step(uint64_t now, recorder::Recorder& r) {
  step_us = now;
  if (keys.reading()) keys.read();
  else if (!masked) mask();
  if (!open_) return;
  requests(r);
  if (!metered || now - meters_at >= kMeters) metered = r.meters(), meters_at = now;
  if (drawn_at && now - drawn_at < kFrame) return;
  state(r);
  leds(true);
  drawn_at = now;
  __atomic_store_n(&picture_ms, (uint32_t)(now / 1000), __ATOMIC_RELEASE);
  exb_page_dirty();
}
uint32_t due(uint64_t now) {
  if (keys.reading() || !masked) return 10000;
  if (!open_) return ~0u;
  return now - drawn_at >= kFrame ? 0 : (uint32_t)(kFrame - (now - drawn_at));
}

void draw(const struct exb_canvas* c) {      // beside the steps
  static ui::Canvas page;
  if (!rytm_font::fits(*c)) return;
  ui::kRecPage.draw(page, 0, 1, __atomic_load_n(&picture_ms, __ATOMIC_ACQUIRE));
  rytm_font::show(page, *c);
}
}  // namespace rec_page
