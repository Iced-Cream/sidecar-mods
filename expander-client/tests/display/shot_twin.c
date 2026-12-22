// SPDX-License-Identifier: GPL-3.0-or-later
// tests/display/shot_twin.c - upstream's screenshot run as it is (SHOT_C: its pi/ui/host/shot.c with a call to
// twin_frame where it writes a picture, display.mk), with each call to the pages also said to the service.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zlib.h>

#include "lvgl.h"
#include "src/core/lv_obj_draw_private.h"
#include "src/widgets/label/lv_label_private.h"

#include "sidecar_chop.h"
#include "sidecar_dot.h"
#include "sidecar_insfx.h"
#include "sidecar_loop.h"
#include "sidecar_mfx.h"
#include "sidecar_morph.h"
#include "sidecar_preset.h"
#include "sidecar_project.h"
#include "sidecar_rec.h"
#include "sidecar_rytmpat.h"
#include "sidecar_scope.h"
#include "sidecar_sedit.h"
#include "sidecar_seqed.h"
#include "sidecar_song.h"
#include "sidecar_status.h"
#include "sidecar_theme.h"
#include "sidecar_ui.h"
#include "sidecar_voice.h"
#include "sidecar_wgview.h"
#include "sidecar_xy.h"

#include "hooks.h"
#include "twin.h"

#define HOOK(n, count, ...) twin_hook(n, count, (const int[]){0, ##__VA_ARGS__} + 1)
// (functions first: the macros below take their names)
#define H0(i, f) static inline void hook_##f(void) { HOOK(i, 0); }
#define H1(i, f) static inline void hook_##f(int a) { HOOK(i, 1, a); }
#define H2(i, f) static inline void hook_##f(int a, int b) { HOOK(i, 2, a, b); }
#define H4(i, f) static inline void hook_##f(int a, int b, int c, int d) { HOOK(i, 4, a, b, c, d); }
#define H5(i, f) static inline void hook_##f(int a, int b, int c, int d, int e) { HOOK(i, 5, a, b, c, d, e); }
#define H6(i, f) static inline void hook_##f(int a, int b, int c, int d, int e, int g) { HOOK(i, 6, a, b, c, d, e, g); }
HOOKS

#define BOTH(f, ...) (hook_##f(__VA_ARGS__), f(__VA_ARGS__))
#define sidecar_ui_style(...) BOTH(sidecar_ui_style, __VA_ARGS__)
#define sidecar_ui_touch(...) BOTH(sidecar_ui_touch, __VA_ARGS__)
#define sidecar_ui_touch_cal_start() BOTH(sidecar_ui_touch_cal_start)
#define sidecar_ui_banner_reopen() BOTH(sidecar_ui_banner_reopen)
#define sidecar_ui_latenet(...) BOTH(sidecar_ui_latenet, __VA_ARGS__)
#define sidecar_ui_latenet_take() BOTH(sidecar_ui_latenet_take)
#define sidecar_ui_page_enable(...) BOTH(sidecar_ui_page_enable, __VA_ARGS__)
#define sidecar_seqed_debug(...) BOTH(sidecar_seqed_debug, __VA_ARGS__)
#define sidecar_seqed_debug_drag(...) BOTH(sidecar_seqed_debug_drag, __VA_ARGS__)
#define sidecar_seqed_debug_key(...) BOTH(sidecar_seqed_debug_key, __VA_ARGS__)
#define sidecar_seqed_debug_rowh(...) BOTH(sidecar_seqed_debug_rowh, __VA_ARGS__)
#define sidecar_rytmpat_page(...) BOTH(sidecar_rytmpat_page, __VA_ARGS__)
#define sidecar_rytmpat_select(...) BOTH(sidecar_rytmpat_select, __VA_ARGS__)
#define sidecar_rytmpat_playhead(...) BOTH(sidecar_rytmpat_playhead, __VA_ARGS__)
#define sidecar_wgview_list(...) BOTH(sidecar_wgview_list, __VA_ARGS__)
#define sidecar_wgview_set_bank(...) BOTH(sidecar_wgview_set_bank, __VA_ARGS__)
#define sidecar_wgview_pool_page(...) BOTH(sidecar_wgview_pool_page, __VA_ARGS__)
#define sidecar_wgview_set_page_list(...) BOTH(sidecar_wgview_set_page_list, __VA_ARGS__)
#define sidecar_morph_add(...) BOTH(sidecar_morph_add, __VA_ARGS__)
#define sidecar_morph_add_step(...) BOTH(sidecar_morph_add_step, __VA_ARGS__)
#define sidecar_morph_add_value(...) BOTH(sidecar_morph_add_value, __VA_ARGS__)
#define sidecar_morph_add_go() BOTH(sidecar_morph_add_go)
#define sidecar_morph_del(...) BOTH(sidecar_morph_del, __VA_ARGS__)
#define sidecar_morph_undo() BOTH(sidecar_morph_undo)
#define sidecar_xy_setup(...) BOTH(sidecar_xy_setup, __VA_ARGS__)
#define sidecar_xy_pick(...) BOTH(sidecar_xy_pick, __VA_ARGS__)
#define sidecar_xy_hold_key() BOTH(sidecar_xy_hold_key)
#define sidecar_scope_debug(...) BOTH(sidecar_scope_debug, __VA_ARGS__)
#define sidecar_chop_debug(...) BOTH(sidecar_chop_debug, __VA_ARGS__)
#define lv_timer_set_period(t, ms) (hook_display_test_read_period((int)(ms)), lv_timer_set_period(t, ms))
#define lv_indev_wait_release(i) (hook_display_test_wait_release(), lv_indev_wait_release(i))

// Views, by their feed (services/common/display_feed.h)
#define sidecar_ui_status(v) (twin_status(v), sidecar_ui_status(v))
#define sidecar_seqed_view(v) (twin_view(2, v), sidecar_seqed_view(v))
#define sidecar_rytmpat_set(p, i, pr, k, w) (twin_pattern(p, i, pr, k, w), sidecar_rytmpat_set(p, i, pr, k, w))
#define sidecar_rytmpat_where(w, s) (twin_where(w, s), sidecar_rytmpat_where(w, s))
#define sidecar_voice_set(v) (twin_view(4, v), sidecar_voice_set(v))
#define sidecar_insfx_set(v) (twin_view(5, v), sidecar_insfx_set(v))
#define sidecar_mfx_set(v) (twin_view(6, v), sidecar_mfx_set(v))
#define sidecar_morph_set(v) (twin_view(7, v), sidecar_morph_set(v))
#define sidecar_loop_set(v) (twin_view(8, v), sidecar_loop_set(v))
#define sidecar_xy_set(v) (twin_view(9, v), sidecar_xy_set(v))
#define sidecar_wgview_set(v) (twin_view(10, v), sidecar_wgview_set(v))
#define sidecar_preset_set(v) (twin_view(11, v), sidecar_preset_set(v))
#define sidecar_chop_set(v) (twin_view(12, v), sidecar_chop_set(v))
#define sidecar_sedit_set(v) (twin_view(13, v), sidecar_sedit_set(v))
#define sidecar_song_set(v) (twin_view(14, v), sidecar_song_set(v))
#define sidecar_rec_set(v) (twin_view(15, v), sidecar_rec_set(v))
#define sidecar_scope_set(v) (twin_view(16, v), sidecar_scope_set(v))
#define sidecar_status_set(v) (twin_view(17, v), sidecar_status_set(v))
#define sidecar_project_set(v) (twin_view(18, v), sidecar_project_set(v))

static void say_show(int page) { twin_message((const uint8_t[]){0x72, 1, (uint8_t)page}, 3); }
static void say_map(int on) { twin_message((const uint8_t[]){0x73, 1, (uint8_t)on}, 3); }
static void say_playhead(int at) {
  uint8_t m[6] = {0x71, 1};
  memcpy(m + 2, &at, 4);
  twin_message(m, 6);
}
#define sidecar_ui_show(p) (say_show(p), sidecar_ui_show(p))
#define sidecar_ui_combo_map(on) (say_map(on), sidecar_ui_combo_map(on))
#define sidecar_seqed_playhead(at) (say_playhead(at), sidecar_seqed_playhead(at))
static int sx(int x), sy(int y);
#define sidecar_seqed_touch2(on, x, y) (twin_finger2(on, sx(x), sy(y)), sidecar_seqed_touch2(on, x, y))

// Time, the finger, frames, commands
static int s_Px, s_Py, s_Down;
#define lv_display_create(w, h) (twin_size(w, h), lv_display_create(w, h))
#define lv_tick_inc(ms) (twin_tick((int)(ms)), lv_tick_inc(ms))
#define lv_timer_handler() (twin_handler(s_Down, s_Px, s_Py), lv_timer_handler(), twin_handled())
#define lv_refr_now(d) (lv_refr_now(d), twin_refresh())
// The service has the pages laid out before their first view; the run's first status would come before, and HOME's text for
// the XY pad be cut to a width of nothing until the next.
#define sidecar_ui_create() (sidecar_ui_create(), lv_obj_update_layout(lv_screen_active()))
static sidecar_ui_command_t s_Theirs;
static void both_command(const char* c, void* p) { twin_command(c), s_Theirs(c, p); }
#define sidecar_ui_set_command(f, p) (s_Theirs = (f), sidecar_ui_set_command(both_command, p))

#define main shot_main
#include SHOT_C
#undef main

int main(int argc, char** argv) {
  if (argc < 3) return fprintf(stderr, "usage: shot_twin DISPLAY.exb <shot's arguments>\n"), 2;
  twin_open(argv[1]);
  argv[1] = argv[0];
  int theirs = shot_main(argc - 1, argv + 1);
  int ours = twin_close();
  return theirs ? 3 : ours;
}
