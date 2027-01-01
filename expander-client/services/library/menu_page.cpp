// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/menu_page.cpp - see menu_page.h.
#include "menu_page.h"

#include <string.h>

#include "../common/requests.h"
#include "status_page.h"
#include "ui/page_keys.h"

namespace {
constexpr int kMost = 64;
sc_page_key_t page_rows[16];
sc_combo_t combo_rows[kMost];
sc_keymap_t keymap;

// Upstream's row for a key that only says there what comes in a later release: the port has no such key
bool missing(const sc_combo_t& c) { return sc_streq(c.id, "gen"); }
const sc_keymap_t* port_keymap() { return &keymap; }
}  // namespace

// Upstream's file, with the port's table of keys. CORE_POLY: with a row for FILL; CORE_MSAMP: for SAMPLE EDIT
#define CORE_POLY 1
#define CORE_MSAMP 1
#define sc_keymap port_keymap
#include "../../upstream/core/ui/page_menu.cpp"
#undef sc_keymap

namespace core {
namespace ui {
// (Play opens it: the MENU asks for the page itself right after)
void poly_page_open(int, bool) {}

bool remote_display_present() {
  int first, count;
  return exb_part(req::kDisplay, -1, &first, &count) == 0;
}
bool remote_display_owned(int page) { return (1u << 6 | 1u << 7 | 1u << 9 | 1u << 10 | 1u << 12 | 1u << 13) >> page & 1 && remote_display_present(); }

// ---- USB-C: the runtime's setting, the web page's Settings has it too. It counts from the next start on
namespace {
int wish;                                    // what YES set, until the runtime has it stored; 0 none
int usb_mode() {
  const struct exb_board b = status_page::board();
  if (wish == b.usb_c) wish = 0;
  const int m = wish ? wish : b.usb_c;
  return m == EXB_USB_C_CLASS ? 0 : m == EXB_USB_C_MIRROR ? 1 : b.usb_c_now ? b.usb_c_now != EXB_USB_C_SHOWS_DEVICE : -1;   // (the card's own word: what it came to)
}
unsigned usb_modes() { return 3; }
int usb_now() {                              // (the one that is either is a box: this page is on its screen)
  const int s = status_page::board().usb_c_now;
  return s == EXB_USB_C_SHOWS_NOTHING ? -1 : s == EXB_USB_C_SHOWS_DEVICE ? 0 : 1;
}
void usb_set(int m) {
  const int to = m ? EXB_USB_C_MIRROR : EXB_USB_C_CLASS;
  if (exb_usb_c(to) == 0) wish = to;
}
bool usb_os() { return status_page::board().usb_c_os; }
const RemoteUsb kUsbC = {usb_mode, usb_modes, usb_now, usb_set, nullptr, usb_os};
}  // namespace
const RemoteUsb* remote_usb() { return status_page::board().usb_c ? &kUsbC : nullptr; }
}  // namespace ui
}  // namespace core

namespace menu_page {
void begin() {
  const sc_keymap_t& all = *sc_keymap();
  keymap = all;
  int n = 0;
  for (int i = 0; i < all.npages && n < (int)(sizeof page_rows / sizeof page_rows[0]); ++i)
    if (!all.pages[i].rytm || core::ui::extra_for_box(all.pages[i].rytm)) page_rows[n++] = all.pages[i];
  keymap.pages = page_rows, keymap.npages = n, n = 0;
  for (int i = 0; i < all.ncombos && n < kMost; ++i)
    if (!missing(all.combos[i])) combo_rows[n++] = all.combos[i];
  keymap.combos = combo_rows, keymap.ncombos = n;
  core::ui::menu_reset();
}
const pages::Page kMenu = {&core::ui::kMenuPage, 0, 200000, nullptr, nullptr, nullptr};
const pages::Page kUsb = {&core::ui::kUsbPage, 0, 200000, nullptr, nullptr, nullptr};
const pages::Page kKeys = {&core::ui::kKeysPage, 0, 1000000, nullptr, nullptr, nullptr};
}  // namespace menu_page
