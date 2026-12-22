// SPDX-License-Identifier: GPL-3.0-or-later
// tests/display/hooks.c - the test build's side of hooks.h, called from draw() in the order the messages came.
#include <string.h>

#include "lvgl.h"

#include "sidecar_chop.h"
#include "sidecar_morph.h"
#include "sidecar_rytmpat.h"
#include "sidecar_scope.h"
#include "sidecar_seqed.h"
#include "sidecar_ui.h"
#include "sidecar_wgview.h"
#include "sidecar_xy.h"

#include "hooks.h"

int display_test_refresh_only;        // the next draw is lv_refr_now alone, as shot.c's own is
static void display_test_refresh(void) { display_test_refresh_only = 1; }
static void display_test_read_period(int ms) { lv_timer_set_period(lv_indev_get_read_timer(lv_indev_get_next(NULL)), (uint32_t)ms); }
static void display_test_wait_release(void) { lv_indev_wait_release(lv_indev_get_next(NULL)); }

void display_test_hook(const uint8_t* d, int n) {
  int a[6] = {0};
  if (n < 1 || n > 25) return;
  memcpy(a, d + 1, (size_t)n - 1);
  switch (d[0]) {
#define H0(i, f) case i: f(); break;
#define H1(i, f) case i: f(a[0]); break;
#define H2(i, f) case i: f(a[0], a[1]); break;
#define H4(i, f) case i: f(a[0], a[1], a[2], a[3]); break;
#define H5(i, f) case i: f(a[0], a[1], a[2], a[3], a[4]); break;
#define H6(i, f) case i: f(a[0], a[1], a[2], a[3], a[4], a[5]); break;
    HOOKS
  }
}
