/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/play_pages.c - Play's pages on the Rytm: SEQ with NOTE EDIT, SONG, FILL, ARP and POLY CONFIG (port plan WP3.2a, WP6.1), included by
 * sidecar.c after play.c.
 *
 * Replaces, for the expander, the key, encoder, LED and page half of upstream 0.5.3's sequencer link: sidecar-mods
 * a24720d mods/0026-remote-ui (30, 31, 32, 34, 2F, 49, the held steps' 2D 0A and the track
 * menu's row). Which page shows is Play's to say
 * (services/play/page_svc.cpp), and expander-core's screen stack shows it (xb_screen.h): this file opens and closes
 * one page of the stack when Play asks, and sends Play
 *
 *   - the requests for a page: UP + TRIG the selected track's SEQ page (again: out), UP + T6 SONG, UP + RIGHT FILL,
 *     UP + FLTR ARP, and the row POLY CONFIG at the end of the Rytm's TRACK menu (FUNC + CHRO);
 *   - in SEQ mode, the keys and turns that are the steps' whether or not the page shows;
 *   - the copy, paste and clear of the held steps or of the page (FUNC, or UP with a step held, + RECORD, STOP, PLAY);
 *   - the Rytm's own font, once (services/common/rytm_font.h);
 *   - a note route from the Rytm's MIDI port, from which SONG records.
 *
 * pl_key and pl_enc run before the screen stack's own (mod.src.json's orders 5 and 4; expander-core's is 6), because RECORD, STOP
 * and PLAY never reach a page there.
 */
#include "xb_screen.h"
#include "xn_nav.h"
#include <analog-rytm-mk2/pads.h>
#include <analog-rytm-mk2/screen.h>

#define PL_K_TRIG 0x30                  /* the OS's key codes (0026, measured) */
#define PL_K_LFO 0x35
#define PL_K_FX 0x10
#define PL_K_RIGHT 0x41
#define PL_K_UP 0x42
#define PL_K_REC 0x50                   /* RECORD, PLAY, STOP */
#define PL_K_PLAY 0x51
#define PL_K_STOP 0x52
#define PL_K_PUSH 0x70                  /* A..H */
#define PL_K_PAGE 0x84
#define PL_P_FLTR 24
#define PL_P_TRIG 21                    /* the same keys in the profile's codes (expander-core box/ar2/profile.toml) */
#define PL_P_T6 5
#define PL_P_UP 29
#define PL_CODE_SONG 6                  /* 49 01 */
#define PL_CODE_FILL 16
#define PL_CODE_ARP 38                  /* services/common/page_codes.h */
#define PL_PAGE_POLY 0x20               /* 30, + the track */
#define PL_FONT_FIRST 0x20
#define PL_FONT_LAST 0x5f
#define PL_FONT_COLS 7
#define PL_FONT_EACH 4                  /* characters a message, one message a tick */
#define PL_QN 32
#define PL_REAL_ROUTE 3                 /* this mod's note route for the real-time bytes (1 and 2 are Modulation's) */
#define PL_REAL 0x7e                    /* as its channel: F8, FA, FB, FC and nothing else (expander-runtime docs/WIRE.md) */

static struct xb_page pl_page = { .inst = XW_NONE14, .page = XN_SCREEN };

static struct {
  uint32_t own[8], eat[8];              /* presses that are Play's, and presses that are nobody's: their releases too */
  uint16_t down, trigs;                 /* the trig keys held, and those of them that are steps of Play's */
  uint8_t up, up_said, fn, fn_said, page;   /* UP, FUNC held, and Play was told of them; PAGE held and Play's */
  uint8_t opening, seq_view;            /* opened, not yet on top; UP + TRIG brought the SEQ page */
  uint8_t lit, led[16], pled[4];        /* 34 and 2F */
  uint8_t font, route, real;            /* the next character of the font; the note route is due; the real-time route is made */
  uint8_t h, t, q[PL_QN][12];           /* what waits for room in the link: the length, then the bytes */
} pp = { .font = PL_FONT_LAST + 1, .pled = { PL_NONE, PL_NONE, PL_NONE, PL_NONE } };

#define PP_BIT(m, c) ((m)[(c) >> 5] >> ((c) & 31) & 1u)
#define PP_SET(m, c) ((m)[(c) >> 5] |= 1u << ((c) & 31))
#define PP_CLR(m, c) ((m)[(c) >> 5] &= ~(1u << ((c) & 31)))

/* --- to Play, in order -------------------------------------------------------------------------------------------------- */

static void pp_flush(void) {
  for (; pp.t != pp.h; pp.t++) {
    const uint8_t *m = pp.q[pp.t % PL_QN];
    if (hot.on && !pl_send(m + 1, m[0])) return;         /* no Play: dropped */
  }
}
/* 1: it is sent or waits. A press leaves room for the releases, of which there are fewer than keys that can be held */
static int pp_put(const uint8_t *m, int n, int room) {
  uint8_t *q = pp.q[pp.h % PL_QN];
  int k;
  if (PL_QN - (uint8_t)(pp.h - pp.t) <= room) return 0;
  q[0] = (uint8_t)n;
  for (k = 0; k < n; k++) q[1 + k] = m[k];
  pp.h++;
  pp_flush();
  return 1;
}
static int pp_key(unsigned code, int down) {
  uint8_t m[5] = { 0x31, 1, pl_hi(code), pl_lo(code), (uint8_t)down };
  return pp_put(m, 5, down ? PL_QN / 2 : 0);
}
static void pp_ask(int code) {          /* a page by its number */
  uint8_t m[4] = { 0x49, 1, 1, (uint8_t)code };
  pp.seq_view = 0;
  pp_put(m, 4, PL_QN / 2);
}
static void pp_edit(int op, unsigned held) {
  uint8_t m[11];
  int p = core_current_pattern(), t = core_current_track();
  if (p < 0 || p > 127 || t < 0 || t > 11) return;
  m[0] = 0x2d; m[1] = 1; m[2] = 0x0a; m[3] = (uint8_t)op; m[4] = (uint8_t)p; m[5] = (uint8_t)t;
  m[6] = 1; m[7] = 1;                   /* done, and SEQ mode's own */
  m[8] = pl_lo(held); m[9] = pl_hi(held); m[10] = pl_lo(held >> 14);
  pp_put(m, 11, PL_QN / 2);
}

/* --- the page ----------------------------------------------------------------------------------------------------------- */

static void pp_close(void) {
  xb_page_close(&pl_page);
  pp.opening = pp.seq_view = 0;
}
static void pl_page_want(uint16_t inst, int open) {     /* sc_decl's */
  if (inst == XW_NONE14 || inst != pl.inst) return;
  if (!open) { pp_close(); return; }
  pl_page.inst = inst;
  if (xb_page_on_top(&pl_page)) return;
  xb_page_open(&pl_page);
  pp.opening = 1;
}
static void pp_gone(void) {             /* Play went, or starts over: it shows nothing */
  pp_close();
  pp.lit = 0;
  pp.up_said = pp.fn_said = pp.page = 0;
  pp.trigs = 0;
}

static void st_by_key(void);            /* status.c */
static int dsp_page(uint8_t code);      /* display.c */
static void mb_touch(uint8_t code);     /* msg_box.c */
static void mb_no(uint8_t code);
static int mb_open(void);
static void pp_shortcut(uint8_t arg) {  /* the core eats both keys */
  int t = core_current_track();
  uint8_t m[3] = { 0x30, 1, (uint8_t)(0x10 + (t >= 0 && t < 12 ? t : 0)) };
  if (arg && dsp_page(arg)) { mb_touch(arg); return; }   /* SONG: the touchscreen has it */
  if (!hot.on) { mb_no(arg); return; }
  st_by_key();
  if (arg) { pp_ask(arg); return; }
  if (pp.seq_view && pl_page.in) { pp_close(); return; }
  if (pp_put(m, 3, PL_QN / 2)) pp.seq_view = 1;
}
#define PL_SHORTCUTS { PL_P_UP, PL_P_TRIG, XN_K_CALL, 0, pp_shortcut }, \
                     { PL_P_UP, PL_P_T6, XN_K_CALL, PL_CODE_SONG, pp_shortcut }, \
                     { PL_P_UP, PL_P_FLTR, XN_K_CALL, PL_CODE_ARP, pp_shortcut }    /* sc_decl's */

/* --- POLY CONFIG in the Rytm's TRACK menu -------------------------------------------------------------------------------
 * core_menu_rows puts the row after the menu's four (mod.src.json). YES, as 0026's pm_pick: the menu closes and Play opens the
 * page for the selected track, or a popup says why not and the menu stays. */
extern void core_additem(void *menu, const void *row);
extern void pp_poly_label(void);
#ifdef SC_HOST
void pp_poly_label(void) {}
static void pp_popup(void *menu, const char *text);     /* the test's */
static void pp_popup_on(void *ctrl, const char *text);
#else
/* a row's label: the std::string to build is at %a0, and %d0 returns it (as expander-core's box/ar2/menu.s) */
__asm__(
  "  .text\n"
  "  .align 2\n"
  "  .globl pp_poly_label\n"
  "pp_poly_label:\n"
  "  link %fp,#-4\n"
  "  move.l %d2,-(%sp)\n"
  "  move.l %a0,%d2\n"
  "  pea -1(%fp)\n"
  "  pea 1f\n"
  "  move.l %d2,-(%sp)\n"
  "  jsr 0x401bcff0\n"
  "  lea 12(%sp),%sp\n"
  "  move.l %d2,%d0\n"
  "  move.l %d2,%a0\n"
  "  move.l -8(%fp),%d2\n"
  "  unlk %fp\n"
  "  rts\n"
  "1: .asciz \"POLY CONFIG\"\n"
  "  .align 2\n");
/* stock's message popup, which goes by itself, as expander-core's box/ar2/screen.c makes it: over a std::string, in a
   shared_ptr, pushed on the view controller */
static void pp_popup_on(void *ctrl, const char *text) {
  uint32_t str, sp[2] = { 0, 0 };
  char alloc;
  void *win;
  if (!ctrl) return;
  win = (void *)((uint32_t (*)(uint32_t))0x40082a40u)(0xa0);
  if (!win) return;
  ((void (*)(void *, const char *, void *))0x401bcff0u)(&str, text, &alloc);
  ((void (*)(void *, void *))0x40076754u)(win, &str);
  ((void (*)(void *, void *))0x401832ecu)(sp, win);
  ((int32_t (*)(void *, void *, int32_t))0x40079462u)(ctrl, sp, 0);
  if (sp[1]) ((void (*)(void *))0x40170bd8u)(&sp[1]);
  ((void (*)(void *))0x401bb540u)(&str);
}
static void pp_popup(void *menu, const char *text) { pp_popup_on(((void **)menu)[25], text); }   /* the menu's own (+ 100) */
#endif
static void pp_poly_pick(void **row) {
  void *menu = row[0];
  int t = core_current_track();
  uint8_t m[3] = { 0x30, 1, (uint8_t)(PL_PAGE_POLY + t) };
  if (t < 0 || t > 11) { pp_popup(menu, "SOUND TRACKS ONLY"); return; }
  if (!hot.on || !pp_put(m, 3, PL_QN / 2)) { pp_popup(menu, "NO SIDECAR"); return; }
  st_by_key();
  pp.seq_view = 0;
  (*(void (*const **)(void *))menu)[32](menu);          /* its own close, as SAVE TRACK's row does */
}
static int32_t pp_poly_none(void) { return 0; }
void *pl_track_row(void *menu);
void *pl_track_row(void *menu) {                        /* core_menu_rows': the row is added here */
  static const void *const row[4] = { (const void *)pp_poly_label, (const void *)pp_poly_pick, (const void *)pp_poly_none,
                                      (const void *)pp_poly_none };
  core_additem(menu, row);
  return 0;
}

/* --- keys and turns ------------------------------------------------------------------------------------------------------ */

/* SEQ mode, and nothing that covers it: 0 no, 1 Play's page is closed, 2 it is on top */
static int pp_steps(void) {
  int top = xb_page_on_top(&pl_page);
  if (!hot.on || !pl_was.mode[0] || !pl_was.mode[4]) return 0;
  if (top) return core_stock_overlay() ? 0 : 2;         /* the page has stepped aside: SCALE */
  return xb_screen_state() == 1 && !pp.opening ? 0 : 1; /* another page has the keys */
}
static int32_t pp_release(unsigned code) {
  if (code < 16) { pp.down &= (uint16_t)~(1u << code); pp.trigs &= (uint16_t)~(1u << code); }
  if (code == PL_K_PAGE) pp.page = 0;
  if (code == PL_K_UP) {
    pp.up = 0;
    if (pp.up_said) pp_key(code, 0);
    pp.up_said = 0;
  }
  if (code == KEYID_FUNC) {
    pp.fn = 0;
    if (pp.fn_said) pp_key(code, 0);
    pp.fn_said = 0;
  }
  if (PP_BIT(pp.eat, code)) { PP_CLR(pp.eat, code); return 1; }
  if (!PP_BIT(pp.own, code)) return 0;
  PP_CLR(pp.own, code);
  pp_key(code, 0);
  return 1;
}
static int32_t pp_eat(unsigned code) { PP_SET(pp.eat, code); return 1; }
static int32_t pp_own(unsigned code) {
  if (!pp_key(code, 1)) return pp_eat(code);
  if (code < 16) pp.trigs |= (uint16_t)(1u << code);
  if (code == PL_K_PAGE) pp.page = 1;
  PP_SET(pp.own, code);
  return 1;
}
static int32_t pp_press(unsigned code, int func) {
  int steps = pp_steps();
  if (code < 16) pp.down |= (uint16_t)(1u << code);
  if (code == PL_K_UP) {
    pp.up = 1;
    /* the SEQ page leaves UP to the Rytm: Play hears of it for UP + RIGHT, whose RIGHT comes as the page's */
    if (!pp.down && xb_page_on_top(&pl_page)) pp.up_said = (uint8_t)pp_key(code, 1);
  }
  if (code == KEYID_FUNC) pp.fn = 1;
  func |= pp.fn;
  /* FILL. A stock menu's cursor, a trig held in GRID REC and an open page (FILL's own closes it) keep UP + RIGHT */
  if (code == PL_K_RIGHT && pp.up && hot.on && !func && !pp.down && !xb_screen_state() && !core_stock_overlay()) {
    pp_ask(PL_CODE_FILL);
    return pp_eat(code);
  }
  if (!steps) return 0;
  if (code >= PL_K_REC && code <= PL_K_STOP) {
    int op = code == PL_K_REC ? 0 : code == PL_K_STOP ? 1 : 2;   /* copy, paste, clear */
    if (!(func && (pp.trigs || pp.page)) && !(pp.up && pp.trigs)) return 0;
    pp_edit((pp.trigs ? 13 : 9) + op, pp.trigs);
    return pp_eat(code);
  }
  if (code == PL_K_UP) return pp.trigs ? pp_eat(code) : 0;
  if (code == PL_K_PAGE && func) return 0;                       /* SCALE */
  if (pp.up && !pp.trigs && (code == PL_K_TRIG || code < 14)) return 0;   /* the shortcuts: the core's to take */
  /* The steps' keys are said here with the page open too, not left to its key mask, which comes some time after the page:
     a trig key in between would set a trig of the Rytm's */
  if (code < 16 || code == PL_K_PAGE || code == PL_K_TRIG) return pp_own(code);
  if (steps == 2) return 0;                                      /* the rest is the page's */
  if (code == KEYID_FUNC) { pp.fn_said = (uint8_t)pp_key(code, 1); return 0; }
  if (pp.trigs && ((code > PL_K_TRIG && code <= PL_K_LFO) || code == PL_K_FX || code == KEYID_NO || code == KEYID_YES ||
                   (code >= PL_K_PUSH && code < PL_K_PUSH + 8)))
    return pp_own(code);                                         /* a held step's locks and its preview */
  return 0;
}
int32_t pl_key(void *brain, void *ev);
int32_t pl_key(void *brain, void *ev) {
  const uint32_t *e = (const uint32_t *)ev;
  unsigned code = e[3] & 0xff;
  (void)brain;
  if (code == PL_FILL_KEY) {            /* FILL held: stock keeps the key */
    if (e[4] & KEY_RELEASE) pl.fill = 0;
    else if (e[4] & KEY_PRESS) pl.fill = 1;
    return 0;
  }
  if ((e[4] & KEY_PRESS) && (PP_BIT(pp.eat, code) || PP_BIT(pp.own, code))) return 1;
  if (e[4] & KEY_REPEAT) return 0;      /* to whoever has the press */
  return e[4] & KEY_PRESS ? pp_press(code, (e[4] & KEY_FUNC) != 0) : pp_release(code);
}
/* A..H with a step held and the page closed: its locks. The event: + 12 the encoder, + 16 the turn, + 20 FUNC */
int32_t pl_enc(void *brain, void *ev);
int32_t pl_enc(void *brain, void *ev) {
  const int32_t *e = (const int32_t *)ev;
  int i = e[3], d = e[4], f = ((const uint8_t *)ev)[20] || pp.fn, k;
  (void)brain;
  if (i < 0 || i > 7 || !pp.trigs || pp_steps() != 1) return 0;
  if (pp.t != pp.h) {                   /* a turn that waits takes this one too */
    uint8_t *q = pp.q[(uint8_t)(pp.h - 1) % PL_QN];
    if (q[1] == 0x32 && q[3] == i && q[5] == f && q[4] + d >= 1 && q[4] + d <= 127) { q[4] = (uint8_t)(q[4] + d); d = 0; }
  }
  while (d) {
    uint8_t m[5] = { 0x32, 1, (uint8_t)i, 0, (uint8_t)f };
    k = d > 63 ? 63 : d < -63 ? -63 : d;
    m[3] = (uint8_t)(64 + k);
    if (!pp_put(m, 5, PL_QN / 2)) break;
    d -= k;
  }
  return 1;
}

/* --- the LEDs: Play's while its page shows or the Rytm is in SEQ mode, else stock's -------------------------------------- */

static int pp_leds(void) { return hot.on && ((pl_was.mode[0] && pl_was.mode[4]) || xb_page_on_top(&pl_page)); }
void pl_leds(void);
void pl_leds(void) {
  int k;
  if (!pp_leds()) {                     /* what was said before counts no more the next time */
    pp.lit = 0;
    for (k = 0; k < 4; k++) pp.pled[k] = PL_NONE;
    return;
  }
  for (k = 0; pp.lit && k < 16; k++) core_led(CORE_LED_TRIG(k), pp.led[k]);
  for (k = 0; k < 4; k++) if (pp.pled[k] < 112) core_led(CORE_LED_PAGE(k), pp.pled[k]);
}
static int pp_msg(const uint8_t *b, int n) {
  int k;
  if (b[0] == 0x34 && n >= 3) {
    pp.lit = b[2] == 1 && n >= 19;
    for (k = 0; pp.lit && k < 16; k++) pp.led[k] = b[3 + k];
    return 1;
  }
  if (b[0] == 0x2f && n >= 6) {
    for (k = 0; k < 4; k++) pp.pled[k] = b[2 + k];
    return 1;
  }
  return 0;
}

/* --- the font ------------------------------------------------------------------------------------------------------------
 * Stock's text routine draws each character into a bitmap of the mod's, whose pixels go to Play, and to
 * Library and Modulation for theirs (recorder.c, modulation.c). A byte of the bitmap is 8
 * rows of a column, the bottom 8 first, bit 0 the top row of them. */
static int pp_font(int first, int (*send)(const uint8_t *d, int n)) {   /* the next ones: the first that is left */
  static uint8_t bits[16 * 8];
  static uint32_t bmp[CORE_BITMAP_SIZE / 4];
  uint8_t m[4 + PL_FONT_EACH * (2 + PL_FONT_COLS)];
  int c, k, n = 4, gap = core_text_width(CORE_FONT_MAIN, "AA") - 2 * core_text_width(CORE_FONT_MAIN, "A");
  if (first > PL_FONT_LAST) return first;
  m[0] = 0x63; m[1] = 1; m[2] = (uint8_t)first;
  m[3] = (uint8_t)(gap < 0 ? 0 : gap);
  for (c = first; c <= PL_FONT_LAST && c < first + PL_FONT_EACH; c++) {
    char one[2], two[3];
    int w, a;
    one[0] = two[0] = two[1] = (char)c;
    one[1] = two[2] = 0;
    w = core_text_width(CORE_FONT_MAIN, one);
    a = core_text_width(CORE_FONT_MAIN, two) - w;
    w = w < 0 ? 0 : w > PL_FONT_COLS ? PL_FONT_COLS : w;
    for (k = 0; k < (int)sizeof bits; k++) bits[k] = 0;
    core_bitmap_init(bmp, 16, 64, bits, 0);
    core_text_draw(bmp, CORE_FONT_MAIN, 0, 64 - core_font_height(CORE_FONT_MAIN), CORE_ALIGN_LEFT, one);
    m[n++] = (uint8_t)w;
    m[n++] = (uint8_t)(a < 0 ? 0 : a > 15 ? 15 : a);
    for (k = 0; k < w; k++) m[n++] = bits[8 * k + 7] & 0x7f;
  }
  return send(m, n) ? c : first;
}

/* a note route from the Rytm's own port to Play */
static int pp_route(int route, int chan) {
  uint8_t out[24];
  struct xw_box_note_route r;
  r.seq = (uint8_t)xl_seq(&xb_link, sc_decl.place);
  r.owner = sc_decl.place; r.route = (uint16_t)route; r.src = XW_NOTE_SRC_BOX; r.chan = (uint8_t)chan; r.inst = pl.inst;
  return xl_send(&xb_link, out, xw_enc_box_note_route(out, sizeof out, &r)) != 0;
}
/* each tick once Play has answered; `again`: it wants everything */
static void pp_tick(int again) {
  int real = mi_any();
  if (again) { pp.font = PL_FONT_FIRST; pp.route = 1; pp.real = 0; }
  if (pp.opening && xb_page_on_top(&pl_page)) pp.opening = 0;
  pp_flush();
  if (pp.route && pp_route(0, PL_NONE)) pp.route = 0;
  /* the Rytm's clock, start, continue and stop (24 clocks a beat), which MIDI passes on to USB-A: only while a track is on it */
  if (real && !pp.real) pp.real = (uint8_t)pp_route(PL_REAL_ROUTE, PL_REAL);
  else if (!real && pp.real) {
    uint8_t out[24];
    struct xw_box_note_unroute u = { .owner = sc_decl.place, .route = PL_REAL_ROUTE };
    if (xl_send(&xb_link, out, xw_enc_box_note_unroute(out, sizeof out, &u))) pp.real = 0;
  }
  pp.font = (uint8_t)pp_font(pp.font, pl_send);
}
