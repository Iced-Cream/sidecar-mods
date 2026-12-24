// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/menu_page.cpp - see menu_page.h.
#include "menu_page.h"

#include <string.h>

#include "ui/page_keys.h"

namespace {
constexpr int kMost = 64;
sc_page_key_t page_rows[16];
sc_combo_t combo_rows[kMost];
sc_keymap_t keymap;

bool begins(const char* s, const char* with) { return !strncmp(s, with, strlen(with)); }
// Upstream's rows that name a page or a list the port does not have yet. As one comes, its row goes from here
bool missing(const sc_combo_t& c) {
  static const char* const kIds[] = {"srclist", "lfo", "ins", "arp", "gen", "poly", "chop"};
  static const char* const kKeys[] = {"SRC: PUSH B", "LIST:", "FILE:", "CHOP:", "SEDIT:", "MENU: MIDI"};
  for (const char* i : kIds)
    if (sc_streq(c.id, i)) return true;
  for (const char* k : kKeys)
    if (begins(c.keys, k)) return true;
  return false;
}
const sc_keymap_t* port_keymap() { return &keymap; }
}  // namespace

// Upstream's file, with the port's table of keys. CORE_POLY: with a row for FILL
#define CORE_POLY 1
#define sc_keymap port_keymap
#include "../../upstream/core/ui/page_menu.cpp"
#undef sc_keymap

namespace core {
namespace ui {
// (their rows are not in the MENU: extra_for_box)
void poly_page_open(int, bool) {}
void midi_page_open() {}
void sedit_page_open(int, int) {}
}  // namespace ui
}  // namespace core

namespace menu_page {
void begin() {
  const sc_keymap_t& all = *sc_keymap();
  keymap = all;
  int n = 0;
  for (int i = 0; i < all.npages && n < (int)(sizeof page_rows / sizeof page_rows[0]); ++i)
    if (all.pages[i].rytm && core::ui::extra_for_box(all.pages[i].rytm)) page_rows[n++] = all.pages[i];
  keymap.pages = page_rows, keymap.npages = n, n = 0;
  for (int i = 0; i < all.ncombos && n < kMost; ++i)
    if (!missing(all.combos[i])) combo_rows[n++] = all.combos[i];
  keymap.combos = combo_rows, keymap.ncombos = n;
  core::ui::menu_reset();
}
const pages::Page kMenu = {&core::ui::kMenuPage, 0, 200000, nullptr, nullptr, nullptr};
const pages::Page kKeys = {&core::ui::kKeysPage, 0, 1000000, nullptr, nullptr, nullptr};
}  // namespace menu_page
