// SPDX-License-Identifier: GPL-3.0-or-later
// tests/display/hooks.h - what upstream's screenshot run (pi/ui/host/shot.c) calls that no message or touch says: test
// doors of the pages, and calls whose message Display answers with more than the call. The test build of the service
// (DISPLAY_TEST) takes them as a message: 7F 01 <n> <arguments, four bytes each>. H<arguments>(n, function).
#define HOOKS                                                                                                  \
  H1(1, sidecar_ui_style) H5(2, sidecar_ui_touch) H0(3, sidecar_ui_touch_cal_start)                            \
  H0(4, sidecar_ui_banner_reopen) H1(5, sidecar_ui_latenet) H0(6, sidecar_ui_latenet_take)                     \
  H2(7, sidecar_ui_page_enable) H6(8, sidecar_seqed_debug) H4(9, sidecar_seqed_debug_drag)                     \
  H5(10, sidecar_seqed_debug_key) H1(11, sidecar_seqed_debug_rowh) H1(12, sidecar_rytmpat_page)                \
  H2(13, sidecar_rytmpat_select) H1(14, sidecar_rytmpat_playhead) H1(15, sidecar_wgview_list)                  \
  H1(16, sidecar_wgview_set_bank) H1(17, sidecar_wgview_pool_page) H1(18, sidecar_wgview_set_page_list)        \
  H1(19, sidecar_morph_add) H2(20, sidecar_morph_add_step) H1(21, sidecar_morph_add_value)                     \
  H0(22, sidecar_morph_add_go) H1(23, sidecar_morph_del) H0(24, sidecar_morph_undo) H1(25, sidecar_xy_setup)   \
  H2(26, sidecar_xy_pick) H0(27, sidecar_xy_hold_key) H4(28, sidecar_scope_debug) H4(29, sidecar_chop_debug)   \
  H1(30, display_test_read_period) H0(31, display_test_wait_release) H0(32, display_test_refresh)
