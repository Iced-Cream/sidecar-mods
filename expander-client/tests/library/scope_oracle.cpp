// SPDX-License-Identifier: GPL-3.0-or-later
// tests/library/scope_oracle.cpp - upstream 0.5.3's SCOPE page (sidecar-firmware ace19d7 core/ui/page_scope.cpp, unchanged) on the
// sound, turns and waits of golden/scope.script: golden/scope.txt, a line a picture, its name and its rows. It needs upstream's
// page, canvas and widgets and nothing else of its core, so none of that is built (oracle.mk, build/scope_oracle):
//   build/scope_oracle < golden/scope.script > golden/scope.txt
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../services/common/list_turn.h"
#include "ui/page_scope.cpp"

namespace rec { bool fxin() { return false; } }

namespace core {
namespace {
uint32_t g_ms = 1000;
}
uint32_t now_ms() { return g_ms; }
namespace device { Link g_link; const Profile& active() { static Profile p = {}; return p; } }
namespace ui {
// what the page's file has beside the page
const RemoteStats& remote_stats() { static RemoteStats st = {}; return st; }
#define PAGE(x) extern const ExtraPage x; const ExtraPage x = {}
PAGE(kLfoPage); PAGE(kRecPage); PAGE(kMenuPage); PAGE(kKeysPage); PAGE(kWebUiPage); PAGE(kUsbPage); PAGE(kMorphPage);
}  // namespace ui
}  // namespace core

using namespace core;

int main() {
  const ui::ExtraPage& page = ui::kScopePage;
  ui::Canvas c;
  int period = 0, at = 0;
  double amp = 0;
  const auto run = [&](int ms) {
    for (; ms > 0; --ms) {
      int32_t f[48][ui::kTapCh] = {};
      for (int i = 0; i < 48; ++i, ++at)
        for (int ch = 0; ch < ui::kTapCh && period && at % period == 0; ++ch) f[i][ch] = (int32_t)(amp * (ch + 8) / 64 * 2147483647);
      ui::tap_in(f[0], 48, ui::kTapCh);
      if (++g_ms % 25 == 0) page.draw(c, 0, 1, g_ms);   // (remote.cpp's kTickMs)
    }
  };
  ui::tap_enable(true);
  char line[200], what[20], a[40];
  while (fgets(line, sizeof line, stdin)) {
    double v = 0;
    if (line[0] == '#' || sscanf(line, "%19s %39s %lf", what, a, &v) < 2) continue;
    if (!strcmp(what, "click")) period = atoi(a), amp = v;
    else if (!strcmp(what, "turn")) page.enc(a[0] - 'A', (int)v, false), run(400);
    else if (!strcmp(what, "wait")) run(atoi(a));
    else if (!strcmp(what, "show")) {
      uint8_t fb[ui::kBytes];
      ui::preview(c, fb);
      printf("%s ", a);
      for (int y = 0; y < ui::kH; ++y)
        for (int x = 0; x < ui::kW; x += 8) {
          int b = 0;
          for (int k = 0; k < 8; ++k) b = b << 1 | (fb[(7 - y / 8) + 8 * (x + k)] >> (y % 8) & 1);
          printf("%02x", b);
        }
      printf("\n");
    }
  }
  return 0;
}
