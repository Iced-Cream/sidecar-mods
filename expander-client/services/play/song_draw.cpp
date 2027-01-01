// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/song_draw.cpp - draws the SONG page with upstream's own code (../../upstream/core/ui/page_song.cpp,
// unchanged) from the Picture the step handed over (page.h). In draw() only.
#include "page.h"
#include "song/song.h"
#include "ui/extra.h"

namespace core {
static uint32_t drawn_ms() {                 // (upstream asks for the state once a millisecond: here once a picture)
  static uint32_t n = 0;
  return ++n;
}
namespace song {
static Status drawn_status() { return page::front().song; }
static int drawn_question() { return page::front().song_question; }
}  // namespace song
}  // namespace core

#define now_ms drawn_ms
#define status drawn_status
#define ui_question drawn_question
#define kSongPage kSongDrawn
namespace core {
namespace ui {
extern const ExtraPage kSongDrawn;
}
}  // namespace core
#include "ui/page_song.cpp"

namespace core {
namespace page {
void draw_song(ui::Canvas& c, uint32_t ms) { ui::kSongDrawn.draw(c, front().song_page, front().song_pages, ms); }
}  // namespace page
}  // namespace core
