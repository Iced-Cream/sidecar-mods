// SPDX-License-Identifier: GPL-3.0-or-later
// services/play/song_page.cpp - the SONG page's half in the step: upstream's page code (../../upstream/core/ui/
// page_song.cpp, unchanged) for its keys and LEDs, and the picture that song_draw.cpp draws.
#include <string.h>

#include "page.h"
#include "song/song.h"
#include "ui/extra.h"

#define now_ms page::steps                   // (its state once a step, not once a millisecond)
#include "ui/page_song.cpp"
#undef now_ms

namespace core {
namespace page {
bool song_picture(uint32_t ms, bool all) {
  static song::Status last;
  static int asked = 0;
  static uint32_t events = 0, events_ms = 0;
  song::Status s = song::status();
  const int q = song::ui_question();
  // Upstream's page moves about once a second while a take runs: whole bars, and the events counted once a second
  if (s.state == song::kRec || s.state == song::kReplaying) {
    s.t_now = s.t_now / song::kBar * song::kBar;
    if (s.state == song::kRec) s.length = s.t_now;
    if (ms - events_ms >= 1000 || s.events < events) events = s.events, events_ms = ms;
    s.events = events;
  } else {
    s.t_now = 0, events = s.events, events_ms = ms;
  }
  if (!all && q == asked && s.state == last.state && s.t_now == last.t_now && s.length == last.length && s.events == last.events &&
      s.tempo == last.tempo && s.pattern == last.pattern && s.takes == last.takes && s.problems == last.problems &&
      s.settings == last.settings && s.recovered == last.recovered && s.undo == last.undo && !strcmp(s.name, last.name) &&
      !strcmp(s.msg, last.msg))
    return false;
  last = s, asked = q;
  Picture& p = back();
  p.which = kSong, p.song = s, p.song_question = q;
  return true;
}
}  // namespace page
}  // namespace core
