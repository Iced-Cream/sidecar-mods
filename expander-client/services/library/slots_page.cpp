// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/slots_page.cpp - see slots_page.h. The hooks are in place of those in sidecar-firmware ace19d7
// core/user/um.cpp (slot_shown and the installed list).
#include "slots_page.h"

#include <string.h>

#include "ui/ui.h"

using namespace core;

namespace {
user::Slots* um_;

int installed(bool effect) {
  int n = 0;
  for (int i = 0; i < um_->known.n; ++i) n += um_->known.p[i].effect == effect && !um_->known.p[i].older;
  return n;
}
bool entry(bool effect, int i, char* name, int cap, const char** id) {
  for (int k = 0; i >= 0 && k < um_->known.n; ++k) {
    const user::Plugin& p = um_->known.p[k];
    if (p.effect != effect || p.older || i--) continue;
    sniprintf(name, cap, "%s", p.name);
    *id = p.id;
    return true;
  }
  return false;
}
bool command(const char* c, char* out, int cap) {
  txt::Out o(out, cap);
  const int r = um_->command(c, &o);
  if (r < 0 && strstr(out, "again in a moment")) sniprintf(out, cap, "loading");   // the page's note goes by the word
  return r != 0;
}
const ui::RemoteSlots kHooks = {
    [] { return installed(false); },
    [](int i, char* name, int cap, const char** id) { return entry(false, i, name, cap, id); },
    [](int s, char* name, int cap) { return slots_page::shown(s, name, cap); },
    command,
    [] { return installed(true); },
    [](int i, char* name, int cap, const char** id) { return entry(true, i, name, cap, id); },
    [](int u, char* name, int cap) { return slots_page::shown(user::kU + u, name, cap); }};
}  // namespace

namespace core {
namespace ui {
void slots_page_reset();                     // page_slots.cpp's
}  // namespace ui
}  // namespace core

namespace slots_page {
const char* shown(int s, char* name, int cap) {
  const char* id = s < user::kU ? um_->map.slot[s].id : um_->fx[s - user::kU].id;
  const user::Slots::Offer& o = um_->offer[s];
  const user::Slots::Kept& k = um_->kept[s];
  if (!id[0]) return sniprintf(name, cap, "---"), id;
  const char* nm = o.state == user::Slots::kPlays ? o.name : k.has && !strcmp(k.id, id) ? k.name : id;
  const int said = um_->report[s];
  if (o.state != user::Slots::kPlays || said == user::Slots::kAbsent || said == user::Slots::kRefused) sniprintf(name, cap, "!%.10s", nm);
  else if (said != user::Slots::kReady) sniprintf(name, cap, "%.8s...", nm);
  else sniprintf(name, cap, "%s", nm);
  return id;
}
void begin(user::Slots* s) {
  um_ = s;
  ui::slots_page_reset();
  ui::remote_slots(&kHooks);
}
const pages::Page kPage = {&ui::kSlotsPage, 0, 200000, nullptr, nullptr, nullptr};
}  // namespace slots_page
