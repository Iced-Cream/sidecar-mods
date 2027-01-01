/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/msg_box.c - short messages over the Rytm's screen, included by sidecar.c after src_view.c.
 *
 * Replaces the popup of upstream 0.5.3's remote UI (sidecar-mods a24720d mods/0026-remote-ui: 29 over stock's screen with no page open).
 * Library draws the box (services/library/msg_box.h) and it shows as the SRC view's picture does, so every key stays the Rytm's. A page
 * of an expander's keeps the screen: the box is refused then, as upstream's. Without Library stock's own popup says why a shortcut
 * does nothing.
 *
 *   'P' 'Z'  from Library: a box is ready. To it: 'P' 'Z' 0 code what (0 the touchscreen turned to that page, 1 it is not there),
 *            'P' 'Z' 1 the box comes up, 'P' 'Z' 2 seen: it is gone, or refused
 *
 * All of this runs in the UI task: a few compares a tick (50 ms) while there is none. Nothing in the audio interrupt.
 */
#define MB_TICKS 16                                     /* 0.8 s, upstream's kPopupMs */
#define MB_WAIT 40                                      /* ticks for its first frame, or for what covers it */

static struct {
  uint8_t ask, on, ticks, wait;                         /* one is offered; one is up, for so long */
  uint8_t note, code, what;                             /* 'P' 'Z' 0 is owed */
  uint8_t owed, seen;                                   /* 'P' 'Z' 2 is */
  uint8_t stock;                                        /* a popup of stock's is: 1 no expander, 2 no such page on it */
  uint16_t lib;                                         /* the Library of all this */
} mb = { .lib = XW_NONE14 };

static int mb_open(void) { return sc_decl.on && xl_state(&xb_link) == XL_OPEN; }
static void mb_say(uint8_t code, uint8_t what) { mb.note = 1; mb.code = code; mb.what = what; }
/* a shortcut's page is on the touchscreen */
static void mb_touch(uint8_t code) { if (mb_open() && lib.inst != XW_NONE14) mb_say(code, 0); }
/* a shortcut does nothing now */
static void mb_no(uint8_t code) {
  if (!mb_open()) mb.stock = 1;
  else if (lib.inst == XW_NONE14) mb.stock = 2;
  else mb_say(code, 1);
}
static void mb_end(int seen) {
  mb.on = 0;
  mb.owed = 1;
  mb.seen = (uint8_t)seen;
  if (!sv.on) xb_picture_close(&sv_pic);
}
static int mb_up(void) { return mb.on; }
static int mb_msg(uint16_t inst, const uint8_t *packed, int len) {   /* 1: it was Library's box */
  uint8_t b[8];
  if (inst == XW_NONE14 || inst != lib.inst || len > 4) return 0;
  if (xw_unpack78(packed, len, b, sizeof b) < 2 || b[0] != 'P' || b[1] != 'Z') return 0;
  mb.ask = 1;
  return 1;
}

static void mb_tick(void *ctrl) {                       /* sv_tick's, first */
  uint8_t m[5] = { 'P', 'Z', 0, 0, 0 };
  if (mb.stock) {
    pp_popup_on(ctrl, mb.stock == 1 ? "NO SIDECAR" : "NOT HERE NOW");
    mb.stock = 0;
  }
  if (!mb_open() || mb.lib != lib.inst) {               /* (a Library that starts over knows of none) */
    if (mb.on && !sv.on) xb_picture_close(&sv_pic);
    mb.on = mb.owed = mb.ask = 0;
    mb.lib = mb_open() ? lib.inst : XW_NONE14;
    if (mb.lib == XW_NONE14) { mb.note = 0; return; }
  }
  if (mb.note) {
    m[3] = mb.code; m[4] = mb.what;
    if (usr_send(m, 5)) mb.note = 0;
  }
  if (mb.on) {
    if (xb_screen_state() == 1) mb_end(mb.ticks != 0);
    else if (xb_picture_shows(&sv_pic)) { if (++mb.ticks >= MB_TICKS) mb_end(1); }
    else if (++mb.wait >= MB_WAIT) mb_end(mb.ticks != 0);
  }
  if (mb.ask && xb_screen_state() == 1) { mb.ask = 0; mb.owed = 1; mb.seen = 0; }
  if (mb.owed) {
    m[2] = 2; m[3] = mb.seen;
    if (!usr_send(m, 4)) return;
    mb.owed = 0;
  }
  if (!mb.ask) return;
  m[2] = 1;
  if (!usr_send(m, 3)) return;                          /* before the picture is there: Library then knows what to draw */
  mb.ask = mb.ticks = mb.wait = 0;
  mb.on = 1;
  sv_pic.page.inst = lib.inst;
  if (!xb_picture_is_open(&sv_pic)) xb_picture_open(&sv_pic);
}
