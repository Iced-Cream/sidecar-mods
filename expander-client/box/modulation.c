/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/modulation.c - Sidecar's modulation service, Modulation (services/modulation), on the box: the request for it, the
 * two note routes that bring it controllers, and what it asks to move the Rytm's own parameters (params.c), which is the
 * kit the Rytm plays and each track's own machine (5A 01 20). Included by sidecar.c.
 *
 * MIDI learn hears what 0.5.3's host heard: the Rytm's own controllers on its USB MIDI (a learned route's port 0) and
 * those of every MIDI device in the expander's USB-A ports. Not the computer's: a route of its channels would take their
 * notes from the Rytm. A note route is live state and ends with its instance, so both are made again after a grant and
 * after a replay (docs/WIRE.md "Note routes").
 *
 * Its LFO and MORPH pages (port plan WP3.2b, WP6.1), upstream's by UP + LFO and UP + T14, are one page of the box's stack, as
 * Library's are (recorder.c): this file opens and closes it, shows its LEDs and sends the font, and
 *
 *   'P' 'O' code       the page of that number (services/common/page_codes.h): again, it closes. From a shortcut, or the MENU's row
 *   'L' 'K' track      the selected track, 12 the FX track: the LFO page shows its two
 *   'M' 'Q' pos flags  the QUICK PERF knob, for MORPH's fader: 0..255; 2 it moved since the Rytm booted (before, the position means
 *                      nothing), 4 its macros are muted (FUNC + QPER). 0026's report: from the audio interrupt, on a
 *                      change, at most one each 8 ms. The knob goes on moving its macros as stock has it.
 *
 *   'N' 0 100 lo hi    tracks with a machine of the Rytm's own trig, a bit each, for the LFOs of the send FX on TRIG, which any
 *                      track of the Rytm starts again, and for the sidechains on PUMP that listen to one: from the audio
 *                      interrupt, once a block however many trig. Only while the service wants it ('N' 1 0, 'N' 0 0 from
 *                      it). It hears of the trigs of Sidecar's machines from the runtime.
 *   'I' ..             the effects' (inserts.c)
 *
 * Its answers to console lines (60) come here when the mod sent the line, which it does not yet.
 */
#define MD_REQ 13
#define MD_RANK 3                                       /* Q33: shed after Play */
#define MD_REQ_INIT { .st = XL_REQ_ON | XL_REQ_DUE, .rank = MD_RANK, .control = SC_ITEMS_MODULATION, .g_group = XW_NONE14 }
#define MD_NOTE_ROUTE 1                                 /* and 2: Play's is 0 */
#define MD_CODE_MORPH 14
#define MD_CODE_LFO 33                                  /* INSERT and MASTER: inserts.c */
#define MD_P_FX 16
#define MD_P_LFO 26                                     /* the profile's code of the key (expander-core box/ar2/profile.toml) */
#define MD_QP_GAP 12u                                   /* blocks: 8 ms */
#define MD_QP_LOOK 4u                                   /* blocks between looks: under 3 ms */
/* Stock's own, RAM of OS 1.74 (re/os/1.74.toml: qperf_pos, qperf_stamp, qp_muted) */
#ifndef SC_HOST
#define MD_QP_POS (*(const volatile uint32_t *)0x42f9210cu)     /* 0..255, never cleared; 0 until the panel first sends */
#define MD_QP_STAMP (*(const volatile uint32_t *)0x42f92110u)   /* its last message's time */
#define MD_QP_MUTED (*(const volatile uint32_t *)0x8000ed74u)   /* the kit's, copied each block */
#define MD_TRIG(t) (((const volatile int32_t *)0x8000e508u)[t] == 1)   /* track t trigs this block (expander-core's XR_TRIG) */
#endif
extern struct xb_decl sc_decl;
static struct xl_req sc_reqs[];

static struct {
  uint16_t inst;
  uint8_t due;                                          /* a bit a route not made yet */
  uint8_t anew;                                         /* params.c holds nothing any more: all of it is to come again */
  uint8_t told[13];                                     /* the kit and the machines as last said */
  uint8_t track;                                        /* the selected one, as last said */
  uint8_t font;                                         /* the next character of it */
  uint8_t lit, led[16];
} md = { .inst = XW_NONE14, .track = PL_NONE, .font = PL_FONT_LAST + 1 };
static struct xb_page md_page = { .inst = XW_NONE14, .page = XN_SCREEN };
static struct {                                         /* the audio interrupt's, but `again` */
  uint32_t pos0, stamp0, last, since;                   /* at the first block; what was said, and the blocks since */
  uint8_t init, moved;
  volatile uint8_t again;                               /* to be said, changed or not */
} md_qp;
static uint16_t md_hit;                                 /* the audio interrupt's: tracks to be sent, a bit each */

static int md_send(const uint8_t *d, int n) {
  uint8_t out[80];
  struct xw_box_msg m = { md.inst, XW_NONE14, d, (uint16_t)n };
  return m.inst != XW_NONE14 && xl_send(&xb_link, out, xw_enc_box_msg(out, sizeof out, &m));
}
static void md_gone(void) {                             /* it shows nothing */
  xb_page_close(&md_page);
  md.lit = 0;
}
static void md_again(void) {
  md.due = 3;
  md.anew = 1;
  md.track = PL_NONE;
  md.font = PL_FONT_FIRST;
  md_qp.again = 1;
  ins_again();
}
static void md_grant(void) {
  const struct xl_req *r = &sc_reqs[MD_REQ];
  uint16_t inst = r->st & XL_REQ_GRANTED ? r->g_control : XW_NONE14;
  if (inst == md.inst && (r->g_flags & 1)) return;
  md_gone();
  hot.notes = 0;
  md.inst = md_page.inst = inst;
  prm_lost();
  md_again();
}
static void md_closed(int fresh) {
  md_gone();
  if (fresh) md.inst = md_page.inst = XW_NONE14;
  prm_lost();
}
static int sl_msg(const uint8_t *b, int n);             /* scene_lock.c */
static int md_mine(uint16_t inst) { return inst != XW_NONE14 && inst == md.inst; }
/* 34 01 on, 16 colours: the page's LEDs */
static int md_msg(uint16_t inst, const uint8_t *packed, int len) {
  uint8_t b[80];
  int n, k;
  if (!md_mine(inst)) return 0;
  n = xw_unpack78(packed, len, b, sizeof b);
  if (sl_msg(b, n)) return 1;
  if (ins_msg(b, n)) return 1;
  if (n >= 2 && b[0] == 'N') { hot.notes = b[1] == 1; return 1; }
  if (n < 3 || b[0] != 0x34) return 1;
  md.lit = b[2] == 1 && n >= 19;
  for (k = 0; md.lit && k < 16; k++) md.led[k] = b[3 + k];
  return 1;
}
static int md_msg_now(uint16_t inst, const uint8_t *packed, int len) {   /* the MIDI task */
  static uint8_t b[2 + 3 + 7 * 20 + 1];                 /* the longest, an 09 of 20 (services/modulation/rytm.h) */
  int n;
  if (!md_mine(inst)) return 0;
  n = xw_unpack78(packed, len, b, sizeof b);
  if (n < 3 || b[0] != 0x5a || b[1] != 1 || b[2] == 8) return 0;   /* 08: a line for the screen (scene_lock.c) */
  prm_msg(b + 2, n - 2);
  return 1;
}

void md_kit(int32_t kit, int32_t how);
void md_kit(int32_t kit, int32_t how) {                 /* ev_kit: the knobs are the saved kit's, so nothing stays on them */
  if (how != CORE_KIT_RELOADED || (kit >= 0 && kit != (TRK_AUDIO_KIT() & 127))) return;
  prm_reloaded();
  md.anew = 1;
}
/* 5A 01 20 <new> <kit> <12 machines>: 7F where the Rytm's own machine does not play */
static void md_tell(void) {
  uint8_t d[4 + 13], out[40];
  struct xw_box_msg m = { md.inst, XW_NONE14, d, sizeof d };
  int t, same = !md.anew;
  d[0] = 0x5a; d[1] = 1; d[2] = 0x20; d[3] = md.anew;
  d[4] = (uint8_t)(TRK_AUDIO_KIT() & 127);
  for (t = 0; t < 12; t++) {
    int is = sm_machine(USR_AUDIO_SOUND(t));
    d[5 + t] = is < 0 || sc_mine(is) || xr_track(t, 0, 0) ? PL_NONE : (uint8_t)(is & 127);
  }
  for (t = 0; t < 13; t++) same = same && d[4 + t] == md.told[t];
  if (same || !xl_send(&xb_link, out, xw_enc_box_msg(out, sizeof out, &m))) return;
  for (t = 0; t < 13; t++) md.told[t] = d[4 + t];
  md.anew = 0;
}

/* --- its pages -------------------------------------------------------------------------------------------------------------- */

static void md_ask(uint8_t code) {
  uint8_t m[3] = { 'P', 'O', code };
  md_send(m, 3);
}
static int md_there(void) { return md.inst != XW_NONE14; }
static int dsp_page(uint8_t code);
static void md_shortcut(uint8_t code) {                 /* MORPH: on the touchscreen too, as 0.5.3's */
  if (code == MD_CODE_MORPH) dsp_page(code);
  st_by_key();
  md_ask(code);
}
#define MD_SHORTCUTS { PL_P_UP, MD_P_LFO, XN_K_CALL, MD_CODE_LFO, md_shortcut }, \
                     { PL_P_UP, MD_P_FX, XN_K_CALL, INS_CODE, md_shortcut }, \
                     { PL_P_UP, MD_CODE_MORPH - 1, XN_K_CALL, MD_CODE_MORPH, md_shortcut }   /* sc_decl's */
static int md_asked(uint8_t code) {                     /* rec_msg's: Library's MENU names a page. 1: it is one of these */
  if (code != MD_CODE_LFO && code != MD_CODE_MORPH && code != INS_CODE && code != INS_CODE_MASTER) return 0;
  md_ask(code);
  return 1;
}
static void md_page_want(uint16_t inst, int open) {     /* sc_decl's */
  if (!md_mine(inst)) return;
  if (!open) { xb_page_close(&md_page); return; }
  if (!xb_page_on_top(&md_page)) xb_page_open(&md_page);
}
void md_leds(void);
void md_leds(void) {                                    /* after pl_leds: SEQ mode has its own under the page */
  int k;
  if (!md.lit || !xb_page_on_top(&md_page)) return;
  for (k = 0; k < 16; k++) core_led(CORE_LED_TRIG(k), md.led[k]);
}

/* --- the trigs of the Rytm's own machines ------------------------------------------------------------------------------------- */

static __attribute__((noinline)) void md_trigs(void) {   /* the audio interrupt, each block with hot.notes */
  uint8_t m[5] = { 'N', 0, 100, 0, 0 };
  int t;
  for (t = 0; t < 12; t++) if (MD_TRIG(t) && md.told[1 + t] != PL_NONE) md_hit |= (uint16_t)(1u << t);
  m[3] = (uint8_t)md_hit;
  m[4] = (uint8_t)(md_hit >> 8);
  if (md_hit && md_send(m, 5)) md_hit = 0;              /* refused: with the next block */
}

/* --- the QUICK PERF knob ------------------------------------------------------------------------------------------------------ */

/* The audio interrupt, every MD_QP_LOOK blocks: the newest position when its time comes; the last is never left out */
static __attribute__((noinline)) void md_look(void) {
  uint32_t pos, now;
  uint8_t m[4];
  if (!hot.notes) md_hit = 0;
  pos = MD_QP_POS;
  if (!md_qp.init) { md_qp.init = 1; md_qp.pos0 = pos; md_qp.stamp0 = MD_QP_STAMP; md_qp.moved = pos != 0; }
  if (!md_qp.moved && (pos != md_qp.pos0 || MD_QP_STAMP != md_qp.stamp0)) md_qp.moved = 1;
  if (md_qp.since < MD_QP_GAP) { md_qp.since += MD_QP_LOOK; return; }
  now = (pos & 0xff) << 8 | (MD_QP_MUTED ? 4u : 0u) | (md_qp.moved ? 2u : 0u);
  if ((now == md_qp.last && !md_qp.again) || md.inst == XW_NONE14) return;
  m[0] = 'M'; m[1] = 'Q'; m[2] = (uint8_t)(now >> 8); m[3] = (uint8_t)now;
  md_qp.since = MD_QP_LOOK;                             /* refused: again in 8 ms */
  if (!md_send(m, 4)) return;
  md_qp.last = now;
  md_qp.again = 0;
}

static void md_select(void) {
  int t = core_current_track();
  uint8_t m[3] = { 'L', 'K', (uint8_t)t };
  if (t >= 0 && t <= 12 && t != md.track && md_send(m, 3)) md.track = (uint8_t)t;
}

/* ev_tick */
void md_tick(void *ctrl);
void md_tick(void *ctrl) {
  static const uint8_t src[2] = { XW_NOTE_SRC_BOX, XW_NOTE_SRC_ANY };
  int k;
  (void)ctrl;
  if (!sc_decl.on || md.inst == XW_NONE14 || xl_state(&xb_link) != XL_OPEN) return;
  md_tell();
  md_select();
  ins_tell();
  md.font = (uint8_t)pp_font(md.font, md_send);
  for (k = 0; k < 2; k++) {
    uint8_t out[24];
    struct xw_box_note_route r;
    if (!(md.due >> k & 1)) continue;
    r.seq = (uint8_t)xl_seq(&xb_link, sc_decl.place);
    r.owner = sc_decl.place; r.route = (uint16_t)(MD_NOTE_ROUTE + k); r.src = src[k]; r.chan = 0x7f; r.inst = md.inst;
    if (!xl_send(&xb_link, out, xw_enc_box_note_route(out, sizeof out, &r))) return;
    md.due &= (uint8_t)~(1u << k);
  }
}
