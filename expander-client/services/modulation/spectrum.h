// SPDX-License-Identifier: GPL-3.0-or-later
// services/modulation/spectrum.h - the web page's topic "spectrum": a strip's sound after its POST EQ as 40 bands, by
// upstream's own Analyser (../../upstream/pi/engine/spectrum.h, sidecar-firmware ace19d7). In place of its Reader and of
// pi/engine/spectrum_pi.cpp: there every sound passes one place, here a strip's is in the instances that play it
// (../common/tap.h), and their samples are added up.
//
//   V1..V8   the TRACK OUTs of the voice's tracks, before OUT's LEV and PAN      B1 B2   the send FX's own return
//   B3       bus 3's chain                                                      M       MASTER's POST pair as it goes out; with
//                                        no MASTER there, all that goes on POST: the voices, the send FX and bus 3
//
// Where and how often: in the service's steps, 20 times a second at most and only while a page shows a strip. One analysis is
// a step for each instance (up to 14; 8 views), then one for the transform. One strip for all pages, the last one picked.
#pragma once
#include <new>

#include "../../upstream/pi/engine/spectrum.h"
#include "../common/tap.h"

namespace modsvc {

struct Spectrum {
  static constexpr int kMost = 16, kLag = 2;    // instances; chunks a block may be behind the box's frame
  static constexpr uint32_t kMs = 1000 / spectrum::kRateHz, kAskMs = 250;
  struct Source { int inst; uint8_t point; };
  spectrum::Analyser an;
  float x[spectrum::kN];
  Source src[kMost], asked[kMost];
  int strip;                                    // -1 none
  int n, n_asked, at;                           // the sources, and the next one read; at -1: no analysis is under way
  uint32_t first, ms, ask_ms;                   // the window's first chunk
  char text[2][240];                            // (what goes out is not copied)
  int side;                                     // of `text`, the one that went last

  void init() { new (&an) spectrum::Analyser, strip = at = -1; }
  // "spectrum 50 V3": its strip
  void pick(const char* t, int len) {
    int w = len;
    while (w > 0 && t[w - 1] != ' ') --w;
    char name[4] = {};
    if (len - w > 3) return;
    memcpy(name, t + w, (size_t)(len - w));
    if (const int s = spectrum::strip_index(name); s >= 0 && s != strip) strip = s, at = -1, ms = 0;
  }
  void begin(uint64_t frame, uint32_t now) {
    first = tap::number(frame) - kLag - spectrum::kN / tap::kChunk, at = n = 0, ms = now;
    memset(x, 0, sizeof x), memset(src, 0, sizeof src);
  }
  void add(int inst, tap::Point p) {
    if (inst >= 0 && n < kMost) src[n++] = {inst, p};
  }
  void ask(uint32_t now) {                      // an instance stops by itself
    if (n == n_asked && !memcmp(src, asked, sizeof src) && now - ask_ms < kAskMs) return;
    memcpy(asked, src, sizeof src), n_asked = n, ask_ms = now;
    for (int i = 0; i < n; ++i) {
      const uint8_t m[3] = {tap::kAsk[0], tap::kAsk[1], src[i].point};
      exb_send(src[i].inst, EXB_EV_MSG, 0, 0, m, sizeof m, 0);
    }
  }
  void read() {                                 // the next source's samples
    const int inst = src[at++].inst;
    for (int c = 0; c < spectrum::kN / tap::kChunk; ++c) {
      struct exb_view v;
      memset(&v, 0, sizeof v);
      v.columns = EXB_VIEW_COLUMNS, v.lines = EXB_VIEW_LINES;
      if (exb_view(inst, (int)((first + (uint32_t)c) & 0x7FFFFFFF), &v) == 0) tap::take(v, x + c * tap::kChunk);
    }
  }
  const char* whole(int* len) {                 // {"strip":"V3","hz":[20,20000],"db":[-90,0],"b":[..]}
    uint8_t b[spectrum::kBands];
    an.run(x, b), at = -1;
    Text o(text[side ^ 1], sizeof text[0]);
    o.s("{\"strip\":\"").s(spectrum::kStripName[strip]).s("\",\"hz\":[").d((int)spectrum::kLoHz).c(',').d((int)spectrum::kHiHz);
    o.s("],\"db\":[").d(spectrum::kFloorDb).s(",0],\"b\":");
    for (int k = 0; k < spectrum::kBands; ++k) o.c(k ? ',' : '[').d(b[k]);
    o.s("]}");
    return *len = o.n, o.b;
  }
  bool news() const { return strcmp(text[0], text[1]) != 0; }
};

}  // namespace modsvc
