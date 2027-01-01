// SPDX-License-Identifier: GPL-3.0-or-later
// services/library/shim/ui/remote.h - of upstream core/ui/remote.h (sidecar-firmware ace19d7), what the pages of LIBRARY ask of
// the rest: which page shows (../../pages.cpp), the user slots (../../slots_page.cpp), the MENU's rows (../../menu_page.cpp).
#pragma once
#include <stdint.h>

namespace core {
namespace ui {
inline constexpr const char kStatusTitle[] = "SIDECAR";
void remote_show_page(const char* title);    // shown if a page is, else asked of the box
void remote_request(bool on);
bool remote_open();
int remote_track_machine(int t);              // its voice byte, -1 none of Sidecar's (../../samp_page.cpp)
int remote_selected_track(uint32_t* gen);     // -1: a page that is a track's is told which (../../chop_page.cpp)
int remote_track_voice(int t);                // the port's voices are the tracks'
int remote_param_write(int vi, int machine, int k, int value, int lo = 0);   // the Rytm's P(k + 1) of track vi, by the mod
const char* remote_page_title();             // null: none
bool remote_voice_smpl(int vi);              // SAMPLER is on the track whose SRC page shows (../../src_page.cpp)
inline bool remote_rytm_040() { return true; }

const char* remote_pair_code_now();          // "1234 5678" while a code is shown, else ""
struct RemoteWebUi {                         // upstream's WEB UI page's; here only: there is such a page (../../pair_page.cpp)
  bool (*on)();
  void (*set_on)(bool on);
  int (*gate)();
  int (*devices)();
  bool (*new_code)();
  void (*forget)();
};
const RemoteWebUi* remote_webui();
struct RemoteUsb {                           // the USB-C page's: the runtime's setting (../../menu_page.cpp)
  int (*mode)();
  unsigned (*modes)();
  int (*shown)();
  void (*set_mode)(int mode);
  const char* (*no_ob)();
  bool (*os)();                              // the port's: an OS update passes to the box
};
const RemoteUsb* remote_usb();               // null: the runtime has no settings
bool remote_display_present();               // there is a touchscreen
bool remote_display_owned(int page);         // it has that page, so UP + T(page) turns it there (box/display.c)

struct RemoteSlots {
  int (*machines)();                         // the installed ones, the newest of each
  bool (*machine)(int i, char* name, int cap, const char** id);
  const char* (*slot)(int s, char* name, int cap);          // what slot 0..4 plays, as a row says it; its id, "" none
  bool (*command)(const char* c, char* out, int cap);       // a console line; false: not one
  int (*effects)();                          // the same for UFX1..UFX4
  bool (*effect)(int i, char* name, int cap, const char** id);
  const char* (*ufx)(int u, char* name, int cap);
};
void remote_slots(const RemoteSlots* h);
const RemoteSlots* remote_slots();
// The list on knob A (../../bank_list.h)
constexpr uint32_t kCapsBrowseFunc = 1;       // its keys with FUNC: the mod has them
inline uint32_t remote_caps() { return kCapsBrowseFunc; }
bool remote_track_write(int t, int k, int value, int lo, int held);   // ../../sedit_live.cpp
void to_rytm(const uint8_t* m, int n);
inline int remote_src_track() { return -1; }  // (the names of its rows: ../../row_names.h)
inline int remote_track_src14(int) { return -1; }
inline bool remote_track_names_p13(int) { return false; }
inline int remote_track_src_word(int, int) { return -1; }
}  // namespace ui
}  // namespace core
