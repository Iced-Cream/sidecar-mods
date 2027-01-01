/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/up_map.c - UP held alone shows the map of Sidecar's shortcuts, and TRK's LED says who has the keys (port plan WP6.1).
 * Included by sidecar.c after src_view.c.
 *
 * Replaces the 1044 and 1050 parts of upstream 0.5.3's remote UI (sidecar-mods a24720d mods/0026-remote-ui/rui.c: k44, dp_tick,
 * trk_tick; 49 01 04 and 49 01 05). Library draws the map (services/library/pages.h) as a page of its own:
 *
 *   'P' 'M' 1         UP has been held alone for 400 ms, on the Rytm's screen or over a page of Sidecar's
 *   'P' 'M' 0         it is let go
 *
 * UP stays the Rytm's. There is no map with FUNC, after another key, and where UP is a cursor: in stock's menus and lists, and in
 * the Expander's. While a page of Sidecar's has the keys, TRK's LED blinks white, once a second.
 *
 * All of this runs in the UI task: a compare a key, and a few a tick (50 ms). The LED's number is looked up once, in 193 words.
 */
#define UM_HOLD 8                                       /* ticks */
#define UM_BLINK 10                                     /* ticks a half */
#define UM_WHITE 0x6f
#define UM_TRK 55                                       /* TRK's LED as the panel numbers it (rui.c's TRK_LED) */
#define UM_LEDS 193
#ifndef SC_HOST
#define UM_PANEL ((const volatile int32_t *)0x4192056cu)   /* stock's LED numbers to the panel's, < 0 none (core-ar2 pads.c) */
#endif

static struct {
  uint8_t down, alone, said;                            /* UP is held; nothing came with it; Library was told */
  uint8_t held, ticks;
  int16_t led;                                          /* stock's number of TRK's LED + 1, 0 not known yet */
  uint16_t lib;                                         /* the Library that was told */
} um;

int32_t um_key(void *brain, void *ev);
int32_t um_key(void *brain, void *ev) {                 /* ev_key before all others: it only looks */
  const uint32_t *e = (const uint32_t *)ev;
  unsigned code = e[3] & 0xff;
  (void)brain;
  if (e[4] & KEY_REPEAT) return 0;
  if (!(e[4] & KEY_PRESS)) { if (code == PL_K_UP) um.down = 0; return 0; }
  if (code != PL_K_UP) { um.alone = 0; return 0; }
  um.down = 1;
  um.alone = !(e[4] & KEY_FUNC) && !pp.fn && !pp.down;
  um.held = 0;
  return 0;
}
static int um_page(void) {                              /* a page of Sidecar's has the keys */
  return (xb_page_on_top(&rec_page) || xb_page_on_top(&pl_page) || xb_page_on_top(&md_page)) && !core_stock_overlay();
}
static int um_say(uint8_t on) {
  uint8_t m[3] = { 'P', 'M', on };
  return usr_send(m, 3);
}
/* ev_tick, after sv_tick */
void um_tick(void *ctrl);
void um_tick(void *ctrl) {
  (void)ctrl;
  if (++um.ticks >= 2 * UM_BLINK) um.ticks = 0;
  if (um.said && um.lib != lib.inst) um.said = 0;       /* (one that starts over shows no map) */
  if (um.down && um.held < UM_HOLD) um.held++;
  if (!sc_decl.on || lib.inst == XW_NONE14 || xl_state(&xb_link) != XL_OPEN) return;
  if (um.said) {
    if (!um.down && um_say(0)) um.said = 0;
    return;
  }
  if (!um.down || !um.alone || um.held < UM_HOLD) return;
  if (!um_page() && (xb_screen_state() || core_stock_overlay())) um.alone = 0;   /* a cursor there, until UP is pressed again */
  else if (um_say(1)) { um.said = 1; um.lib = lib.inst; }
}
void um_leds(void);
void um_leds(void) {                                    /* ev_leds; no LED is set elsewhere: stock's own colours are back by themselves */
  int i;
  if (!um_page()) return;
  for (i = 0; !um.led && i < UM_LEDS; i++)
    if (UM_PANEL[i] >= 0 && (UM_PANEL[i] & 0xff) == UM_TRK) um.led = (int16_t)(i + 1);
  if (um.led) core_led(um.led - 1, um.ticks < UM_BLINK ? UM_WHITE : 0);
}
