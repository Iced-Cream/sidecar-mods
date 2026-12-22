// SPDX-License-Identifier: GPL-3.0-or-later
// tests/display/feeds.cpp - see twin.h. The sender is services/common/display_feed.h's, as the services use it.
#include <stdlib.h>

#include "display_feed.h"
#include "twin.h"

namespace {
template <class T> void give(const T& v) {
  static dpy::Sender<T>* s = new dpy::Sender<T>();
  int budget;
  do budget = 1024;                                         // a step's worth, until Display has it all
  while (!s->send(300, v, budget, true));
}
template <size_t N> void copy(char (&to)[N], const char* s) {
  memset(to, 0, N);
  if (s && strlen(s) >= N) abort();                         // (the message's field is too short for it)
  if (s) memcpy(to, s, strlen(s));
}
dpy::Pattern pattern;
}  // namespace

void twin_view(int feed, const void* v) {
  switch (feed) {
#define F(n, id, T) case n: return give(*(const T*)v);
    DISPLAY_FEEDS(F)
#undef F
  }
}
void twin_status(const void* p) {
  static dpy::Status v;
  memset(&v, 0, sizeof v);
  v.s = *(const sidecar_ui_status_t*)p;
  for (int i = 0; i < SIDECAR_UI_TRACKS; ++i) {
    copy(v.track[i], v.s.track[i]), copy(v.voice[i], v.s.voice[i]);
    v.s.track[i] = v.s.voice[i] = nullptr;
  }
  copy(v.note, v.s.note), copy(v.box, v.s.box);
  v.s.note = v.s.box = nullptr;
  give(v);
}
void twin_pattern(const void* pat, int index, const char* project, const char* kit, const char* where) {
  pattern.pat = *(const rytm_pattern_t*)pat;
  pattern.index = index;
  copy(pattern.project, project), copy(pattern.kit, kit), copy(pattern.where, where);
  pattern.stale = 0;
  give(pattern);
}
void twin_where(const char* where, int stale) {
  copy(pattern.where, where), pattern.stale = stale;
  give(pattern);
}
