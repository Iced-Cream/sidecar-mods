/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/scene_lock.c - MORPH's scenes locked from the Rytm's own pages (port plan WP3.2b, WP6.1). Included by sidecar.c after
 * modulation.c, whose service has the scenes (services/modulation/scene_edit.h).
 *
 * Replaces 0026's "ms" (sidecar-mods a24720d mods/0026-remote-ui/rui.c, design.md "ms"): PAGE + T15 held is scene A, PAGE +
 * T16 scene B. A knob turned meanwhile locks its parameter in that scene and changes nothing else; pushed, it takes the lock
 * out; T1..T12 choose which scene that side is. What goes to Modulation, a message a tick at most for a turn:
 *
 *   'M' 'E' ev side n                       ev 1 the side (0 A, 1 B) held, 0 let go, 2 scene n (0..11) picked for it
 *   'M' 'T' side track p delta func v(2)    a turn: whole steps (FUNC: 1/16), and the kit's value x 128, its lower byte first
 *   'M' 'X' side track p                    a push
 *
 * track 0..11, 12 the FX track; p the Rytm's sound word 1..41, or 80 + the number of a parameter of the Sidecar's machine on it.
 * It answers with a line for the header, 5A 01 08 n text, which stays a second.
 *
 * PAGE alone is stock's: its press waits until it is let go, another key comes or 300 ms are over. Upstream's two
 * detours are core-ar2's events here, std_param_turn and ev_knob_key. The knobs that are a mod's never reach the first:
 * sl_enc stops their turns at the encoder, before core-ar2 asks core_params (the linker lets no entry of ours there have their
 * ids, and a turn taken there would mark the project as changed).
 *
 * Not lockable, as upstream: the TRIG page, a mod's own pages (SEND FX, AMPLITUDE 2) and what picks a thing from a list (a table, a
 * patch, a sample of a Sidecar's machine), which a fader would sweep through. The Rytm's own SMP is lockable, as upstream's. Not here: INSERT OUT, a page of the expander's.
 */
#include <analog-rytm-mk2/params.h>

#define SL_WAIT 6                                       /* ticks: 300 ms */
#define SL_SHOWN 20                                     /* a second */
#define SL_T15 14
#define SL_BLUE 47                                      /* T15's and T16's colours while PAGE is held */
#define SL_YELLOW 60
#define SL_QN 8
#define SL_FIELD_W 70                                   /* the header's left field, stock's TRK LEVEL's */
#define SL_OWN 0x80                                     /* a parameter of the Sidecar's */
#ifndef SC_HOST
#define SL_CODE(id) (((int32_t (*)(int32_t))0x40006ea8u)(id))   /* a parameter's word in the sound, stock's */
typedef int32_t (*sl_get_fn)(void *, int32_t);
typedef uint32_t (*sl_set_fn)(void *, int32_t);         /* a pointer: stock has it in d0, GCC here looks for one in a0 */
#define SL_CALL(o, at) ((*(uint32_t **)(o))[(at) / 4])
static int32_t sl_value(void *view, int32_t id) {       /* what the view's kit has, 8.8: the FX track's too */
  void *set = (void *)((sl_set_fn)SL_CALL(view, 160))(view, -1);
  return ((sl_get_fn)SL_CALL(set, 0x28))(set, id);
}
/* the parameter knob k has on the page that shows, as stock's own knob set looks it up (0026's design.md, "ms"); 0 none. Only the
   two classes of page that a mod's pages come on are asked: the tracks' AMP, FLTR and LFO, the FX track's DELAY and REVERB.
   core_top_view is of no use here, the main screen has views over its page */
extern void *core_view_of(uint32_t vtable);             /* core-ar2's screen.c; no header has it. The core's pointers are in a0 */
static int32_t sl_knob(int k) {
  void *view = core_view_of(0x401e3574u);
  if (!view) view = core_view_of(0x401e1590u);
  return view ? ((sl_get_fn)SL_CALL(view, 156))(view, k) : 0;
}
#endif

static struct {
  uint32_t ev[CORE_KEY_EVENT_SIZE / 4];                 /* PAGE's press */
  uint32_t tick, since, until;                          /* PAGE went down; the line goes. 0 none */
  int32_t turn;                                         /* a turn not yet said, 1/256 step */
  uint16_t base, eat;                                   /* the kit's value when it began; trig keys whose releases are nobody's */
  uint8_t page, waits, late, eat_page;                  /* PAGE is held; its press waits; stock has had it; its release is nobody's */
  uint8_t side, track, p, func;                         /* 1 A, 2 B; what turns, p 0 none */
  uint8_t pushed;                                       /* knobs whose push was taken */
  uint8_t n, q[SL_QN][9];                               /* what waits for the link */
  char line[20];
} sl;

static void sl_say(const char *s) {
  int k;
  for (k = 0; k < 16 && s[k]; k++) sl.line[k] = s[k];
  sl.line[k] = 0;
  sl.until = sl.tick + SL_SHOWN;
  core_redraw();
}
static int sl_put(const uint8_t *m) {                   /* the last place is a let-go's: the service would lock on */
  int k, last = m[1] == 'E' && !m[2];
  if (sl.n >= (last ? SL_QN : SL_QN - 1)) return 0;
  for (k = 0; k < 9; k++) sl.q[sl.n][k] = m[k];
  sl.n++;
  return 1;
}
static void sl_flush(void) {
  int k = 0, i, j;
  while (k < sl.n && md_send(sl.q[k], sl.q[k][1] == 'T' ? 9 : 5)) k++;
  for (i = k; k && i < sl.n; i++)
    for (j = 0; j < 9; j++) sl.q[i - k][j] = sl.q[i][j];
  sl.n = (uint8_t)(sl.n - k);
}
static void sl_turned(void) {                           /* its whole steps; the rest waits for the next */
  int32_t u = sl.func ? 16 : 256, d = sl.turn / u;
  uint8_t m[9] = { 'M', 'T', (uint8_t)(sl.side - 1), sl.track, sl.p, 0, sl.func, (uint8_t)sl.base, (uint8_t)(sl.base >> 8) };
  if (!sl.p || !d) return;
  d = d > 63 ? 63 : d < -63 ? -63 : d;
  m[5] = (uint8_t)d;
  if (sl_put(m)) sl.turn -= d * u;
}
static void sl_event(int ev, int n) {
  uint8_t m[9] = { 'M', 'E', (uint8_t)ev, (uint8_t)(sl.side - 1), (uint8_t)n };
  sl_turned();
  sl.p = 0;
  sl_put(m);
  sl_flush();
}
static void sl_let_go(void) {
  if (sl.side) sl_event(0, 0);
  sl.side = 0;
}
static void sl_lost(void) {                             /* no Modulation: nothing is owed to it */
  if (sl.page && !sl.late) { sl.eat_page = 1; sl.waits = 0; }
  sl.page = sl.side = sl.p = sl.n = 0;
}

/* --- the keys ---------------------------------------------------------------------------------------------------------------- */

static int sl_ready(void) {                             /* a parameter page of the Rytm's has the screen */
  return sc_decl.on && md.inst != XW_NONE14 && xl_state(&xb_link) == XL_OPEN && xb_screen_state() != 1 && !pp_steps() &&
         !(core_stock_overlay() & (CORE_OVERLAY_VIEW | CORE_OVERLAY_SCREEN));
}
static void sl_page_to_stock(int down) {                /* its press as it came, or a release */
  uint32_t ev[CORE_KEY_EVENT_SIZE / 4];
  int k;
  for (k = 0; k < (int)(sizeof ev / sizeof ev[0]); k++) ev[k] = sl.ev[k];
  if (!down) ev[4] = (ev[4] & ~(uint32_t)KEY_PRESS) | KEY_RELEASE;
  sl.late = (uint8_t)down;
  sl.waits = 0;
  core_stock_key(ev);
}
static int32_t sl_release(unsigned code) {
  if (sl.side && code == SL_T15 - 1u + sl.side) sl_let_go();
  if (code == PL_K_PAGE) {
    sl.page = 0;
    if (sl.waits) sl_page_to_stock(1);                  /* alone: both now */
    sl.late = 0;
    if (!sl.eat_page) return 0;
    sl.eat_page = 0;
    return 1;
  }
  if (code > 15 || !(sl.eat >> code & 1)) return 0;
  sl.eat &= (uint16_t)~(1u << code);
  return 1;
}
static int32_t sl_press(unsigned code, const uint32_t *e) {
  int k;
  if (sl.side && code < 16) {
    sl.eat |= (uint16_t)(1u << code);
    if (code < 12) sl_event(2, (int)code);
    return 1;
  }
  if (code == PL_K_PAGE && !(e[4] & KEY_FUNC) && sl_ready()) {   /* FUNC + PAGE: SCALE */
    for (k = 0; k < (int)(sizeof sl.ev / sizeof sl.ev[0]); k++) sl.ev[k] = e[k];
    sl.page = sl.waits = 1;
    sl.late = sl.eat_page = 0;
    sl.since = sl.tick;
    return 1;
  }
  if ((code == SL_T15 || code == SL_T15 + 1) && sl.page && md.inst != XW_NONE14) {
    if (sl.late) sl_page_to_stock(0);                   /* its popup goes */
    sl.waits = 0;
    sl.eat_page = 1;
    sl.eat |= (uint16_t)(1u << code);
    sl.side = (uint8_t)(code - SL_T15 + 1);
    sl_event(1, 0);
    return 1;
  }
  if (sl.waits) sl_page_to_stock(1);                    /* stock hears PAGE first */
  return 0;
}
int32_t sl_key(void *brain, void *ev);
int32_t sl_key(void *brain, void *ev) {                 /* before every other of the mod's but bl_key, which wants PAGE to close its list: order 3 */
  const uint32_t *e = (const uint32_t *)ev;
  unsigned code = e[3] & 0xff;
  (void)brain;
  if (!(e[4] & KEY_PRESS)) return sl_release(code);
  if ((code < 16 && sl.eat >> code & 1) || (code == PL_K_PAGE && (sl.waits || sl.eat_page))) return 1;
  return e[4] & KEY_REPEAT ? 0 : sl_press(code, e);
}

/* --- the knobs --------------------------------------------------------------------------------------------------------------- */

/* p for a parameter of track t, 0 not lockable */
static int sl_param(int t, int32_t id) {
  int w = id < 1 || id > PARAM_STOCK_LAST || (id >= 28 && id <= 38) ? 0 : (int)SL_CODE(id), m, k;   /* 28..38: the TRIG page's */
  if (t < 0 || t > 12 || w < 1 || w > 41 || !prm_word_ok((unsigned)t, (unsigned)w, 5)) return 0;
  if (t == 12 || w < 9 || w > 24) return w;
  m = sm_machine(sm_sound(t));
  for (k = 0; k < SC_NMACH; k++)
    if (sc_xr.machines[k].slot == m) {
      const struct xr_machine *x = &sc_xr.machines[k];
      unsigned p;
      if (w - 9 >= (x->nparam ? x->nparam : 8)) return w;   /* the SMPL page's: the Rytm's own sample plays there still */
      p = x->param[w - 9];
      /* a list: `jumps`, and P1 where it is one of patches */
      if (p == XR_PNONE || x->jumps >> (w - 9) & 1 || (p == 0 && (k == SC_JUNO || k == SC_FM))) return 0;
      return SL_OWN | (int)p;
    }
  if (m == MI_SLOT) return SL_OWN | (w == 9 ? 7 : w < 17 ? w - 10 : w - 9);   /* mi_word's other way: every knob of MIDI's */
  return xr_track(t, 0, 0) ? 0 : w;                     /* another mod's */
}
int sl_turn(void *view, int32_t id, int32_t delta, int32_t knob);
int sl_turn(void *view, int32_t id, int32_t delta, int32_t knob) {   /* ev_param_turn; delta 8.8 */
  int t = core_current_track(), p, func = pp.fn != 0;
  int32_t v;
  (void)knob;
  if (!sl.side) return 0;
  p = sl_param(t, id);
  if (!p) { sl_say("NOT LOCKABLE"); return 1; }
  if (sl.p != p || sl.track != t || sl.func != func) {
    sl_turned();
    v = sl_value(view, id) >> 1;
    sl.base = (uint16_t)(v < 0 ? 0 : v > 0x3fff ? 0x3fff : v);
    sl.turn = 0;
    sl.track = (uint8_t)t; sl.p = (uint8_t)p; sl.func = (uint8_t)func;
  }
  sl.turn += delta;
  return 1;
}
int32_t sl_enc(void *brain, void *ev);
int32_t sl_enc(void *brain, void *ev) {                 /* before every other of the mod's but bl_enc, which leaves it a held side: order 3. A..H */
  int k = ((const int32_t *)ev)[3];
  (void)brain;
  if (!sl.side || k < 0 || k > 7 || sl_knob(k) <= PARAM_STOCK_LAST) return 0;
  sl_say("NOT LOCKABLE");
  return 1;
}

int sl_push(void *view, int32_t id, int32_t knob, int32_t key, uint32_t flags, uint32_t held);
int sl_push(void *view, int32_t id, int32_t knob, int32_t key, uint32_t flags, uint32_t held) {   /* ev_knob_key */
  unsigned bit = 1u << (knob & 7);
  uint8_t m[9] = { 'M', 'X', (uint8_t)(sl.side - 1), 0, 0 };
  int t = core_current_track(), p;
  (void)view; (void)key; (void)held;
  if (!(flags & KEY_PRESS) || (flags & KEY_REPEAT)) {   /* to whoever had the press, the side held or not */
    int mine = (sl.pushed & bit) != 0;
    if (!(flags & KEY_PRESS)) sl.pushed &= (uint8_t)~bit;
    return mine;
  }
  sl.pushed &= (uint8_t)~bit;
  if (!sl.side) return 0;
  sl.pushed |= (uint8_t)bit;
  p = sl_param(t, id);
  if (!p) { sl_say("NOT LOCKABLE"); return 1; }
  sl_turned();                                          /* a turn before it goes first */
  sl.p = 0;
  m[3] = (uint8_t)t; m[4] = (uint8_t)p;
  sl_put(m);
  return 1;
}

/* --- the header's line and the LEDs ------------------------------------------------------------------------------------------- */

static int sl_msg(const uint8_t *b, int n) {            /* md_msg's: 5A 01 08 n text */
  char s[17];
  int k, len;
  if (n < 4 || b[0] != 0x5a || b[1] != 1 || b[2] != 8) return 0;
  len = b[3] > 16 ? 16 : b[3];
  if (len > n - 4) return 1;
  for (k = 0; k < len; k++) s[k] = (char)(b[4 + k] < 0x20 || b[4 + k] > 0x5f ? '?' : b[4 + k]);
  s[len] = 0;
  sl_say(s);
  return 1;
}
void sl_draw(void *bmp, void *ctrl);
void sl_draw(void *bmp, void *ctrl) {
  (void)ctrl;
  if (!sl.until || xb_screen_state() == 1) return;
  core_fill(bmp, 0, 0, SL_FIELD_W, CORE_LEVEL_FIELD_H, 1);
  core_text_draw(bmp, CORE_FONT_MAIN, 2, 64 - core_font_height(CORE_FONT_MAIN) - 2, CORE_ALIGN_LEFT | CORE_TEXT_INVERT, sl.line);
}
void sl_leds(void);
void sl_leds(void) {
  if (!sl.page || (!sl.side && xb_screen_state() == 1)) return;
  core_led(CORE_LED_TRIG(SL_T15), SL_BLUE);
  core_led(CORE_LED_TRIG(SL_T15 + 1), SL_YELLOW);
}
void sl_tick(void *ctrl);
void sl_tick(void *ctrl) {
  (void)ctrl;
  if (!++sl.tick) sl.tick = 1;
  if (sl.until && (int32_t)(sl.tick - sl.until) >= 0) { sl.until = 0; core_redraw(); }
  if (sl.waits && sl.tick - sl.since >= SL_WAIT) {
    if (sl_ready()) sl_page_to_stock(1);
    else { sl.waits = 0; sl.eat_page = 1; }             /* a page came meanwhile: PAGE is nobody's */
  }
  if (!sc_decl.on || md.inst == XW_NONE14 || xl_state(&xb_link) != XL_OPEN) { if (sl.page || sl.side || sl.n) sl_lost(); return; }
  if (sl.side) sl_turned();
  sl_flush();
}
