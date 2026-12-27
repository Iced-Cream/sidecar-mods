// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/touch_scope.cpp - the touchscreen's SCOPE page and the scope on its VOICE page (touch.h): sidecar-firmware
// ace19d7 pi/engine/scope_pi.cpp, and the scope of voice_pi.cpp's Fill. RECORDER hears the box's channels and gathers the
// columns (../common/rec_msg.h 'R' 'X'), in place of the tap on the USB audio in core/ui/page_scope.cpp.
#include <string.h>

#include "rec_page.h"
#include "touch.h"
#include "../common/rec_msg.h"

extern "C" int sniprintf(char* out, size_t cap, const char* f, ...);   // ../play/libc.cpp

namespace {
constexpr int kCols = SSC_COLS, kHist = 2 * SSC_COLS;
constexpr uint32_t kAsk = 1000000, kGone = 500000;   // asked for again; no columns for this long: no audio
constexpr int kVoiceShift = 2;               // VOICE's columns: four entries, so that 66 ms fill its scope
constexpr int kNone = -1;
// a track's stem, by the Rytm's voices in track order (BD SD RS/CP BT LT MT/HT CH/OH CY/CB)
constexpr uint8_t kTrackSrc[12] = {1, 2, 3, 3, 4, 5, 6, 6, 7, 7, 8, 8};
const char* const kNames[SSC_SOURCES] = {"MAIN", "BD", "SD", "RS/CP", "BT", "LT", "MT/HT", "CH/OH", "CY/CB", "IN L", "IN R"};

recorder::Recorder* rec_;
struct {
  int src, shift;                            // kNone: not asked for
  uint8_t tag;
  bool sent, heard;
  uint64_t asked, last;                      // when it was; when the last columns came
  int16_t hist[kHist][2];                    // the last ones, in a ring
  int hw, hn;
  int16_t sweep[kCols][2];                   // the slow timebases: the screen as written
  int cursor, sn;
} g;
int level;

void follow(int src, int shift, uint64_t now) {
  if (src != g.src || shift != g.shift) {    // start over: what came before is another source's
    g.src = src, g.shift = shift, ++g.tag, g.sent = false;
    g.hw = g.hn = g.cursor = g.sn = 0;
  }
  if (g.sent && now - g.asked < kAsk) return;
  const int left = src ? src + 1 : 0, right = src ? left : 1;
  const uint8_t m[6] = {'R', 'X', g.tag, (uint8_t)left, (uint8_t)right, (uint8_t)shift};
  g.sent = rec_->tell(m, sizeof m), g.asked = now;
}

// the newest kCols columns, started on a rising crossing of the middle searched over the window before; fewer known: from the left
int window(sidecar_scope_view_t* o) {
  const int n = g.hn < kCols ? g.hn : kCols;
  const auto at = [](int i) { return g.hist[(i + 2 * kHist) % kHist]; };
  int start = g.hw - n;
  if (g.hn >= kHist) {
    int peak = 0;
    for (const auto& h : g.hist) {
      const int a = h[1] > -h[0] ? h[1] : -h[0];
      if (a > peak) peak = a;
    }
    const int thr = peak / 8;
    for (int s = start; s > start - (kCols - 1); --s) {
      const int16_t *p = at(s - 1), *q = at(s);
      if ((p[0] + p[1]) / 2 < -thr && (q[0] + q[1]) / 2 >= 0) { start = s; break; }
    }
  }
  for (int i = 0; i < n; ++i) o->lo[i] = at(start + i)[0], o->hi[i] = at(start + i)[1];
  return n;
}
bool audio(uint64_t now) { return g.heard && now - g.last < kGone; }
}  // namespace

namespace touch_scope {
void begin(const touch::Parts& p) { rec_ = p.rec, memset(&g, 0, sizeof g), g.src = kNone, level = 0; }
void leave() { g.src = kNone; }              // (RECORDER stops by itself)
bool msg(uint16_t who, const uint8_t* d, uint32_t n) {
  if (n < 4 || d[0] != 'R' || d[1] != 'W' || who != rec_->recorder()) return false;
  if (g.src == kNone || d[2] != g.tag || n < 4u + 4u * d[3]) return true;
  g.heard = true, g.last = exb_now();
  for (int i = 0; i < d[3]; ++i) {
    int16_t c[2];
    memcpy(c, d + 4 + 4 * i, sizeof c);
    memcpy(g.hist[g.hw], c, sizeof c), g.hw = (g.hw + 1) % kHist, g.hn += g.hn < kHist;
    memcpy(g.sweep[g.cursor], c, sizeof c), g.cursor = (g.cursor + 1) % kCols, g.sn += g.sn < kCols;
  }
  return true;
}
void fill(sidecar_scope_view_t* o, int want, int tb, int track, uint64_t now) {
  const int src = want >= 0 && want < SSC_SOURCES ? want : track >= 0 ? kTrackSrc[track] : 1;
  tb = tb < 0 ? 0 : tb >= SSC_TBS ? SSC_TBS - 1 : tb;
  follow(src, tb, now);                      // (upstream's entries a column are 1 << tb)
  o->valid = audio(now), o->src = src, o->track = track, o->tb = tb;
  if (tb >= SSC_TRIG_TBS) {
    for (int i = 0; i < kCols; ++i) o->lo[i] = g.sweep[i][0], o->hi[i] = g.sweep[i][1];
    o->ncols = g.sn, o->cursor = g.cursor;   // the first lap: from the left; the next column written, where the page leaves a gap
  } else {
    o->ncols = window(o), o->cursor = -1;
  }
  const bool fx = rec_->shown().fx;
  for (int s = 0; s < SSC_SOURCES; ++s) sniprintf(o->name[s], sizeof o->name[s], "%s", fx && s >= 9 ? s == 9 ? "FX L" : "FX R" : kNames[s]);
  uint16_t in[SSC_CH];
  rec_page::touch_peaks(in);
  for (int c = 0; c < SSC_CH; ++c) o->peak[c] = (unsigned)((uint64_t)in[c] * SSC_FS / 32767);
}
void voice(sidecar_voice_view_t* v, uint64_t now) {
  if (v->track < 0) return;
  const int src = kTrackSrc[v->track];
  follow(src, kVoiceShift, now);
  for (int c = 0, n = g.hn < SVV_COLS ? g.hn : SVV_COLS; c < n; ++c) {
    const int16_t* h = g.hist[(g.hw - n + c + kHist) % kHist];
    v->smin[SVV_COLS - n + c] = (signed char)((h[0] < 0 ? h[0] : 0) / 258), v->smax[SVV_COLS - n + c] = (signed char)((h[1] > 0 ? h[1] : 0) / 258);
  }
  v->ncols = g.hn ? SVV_COLS : 0;
  uint16_t in[SSC_CH];
  rec_page::touch_peaks(in);
  const int now_at = in[src + 1] * 127 / 32767;
  level = now_at > level - 6 ? now_at : level - 6;   // rises at once, falls about 90 a second
  v->level = level;
}
}  // namespace touch_scope
