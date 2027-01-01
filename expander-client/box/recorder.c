/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/recorder.c - the multitrack recorder on the Rytm (port plan WP5.2), included by sidecar.c after play_pages.c.
 *
 * Replaces, for the expander, the Rytm's half of upstream 0.5.3's recorder: sidecar-mods a24720d mods/0026-remote-ui's REC
 * page (UP + T7). Upstream's Pi had every sound it records in its own engine. Here the takes are Library's (request 14,
 * users.c) and their audio is the RECORDER service's, which this file starts and routes:
 *
 *   - into it, all the time: the box's twelve channels, each Sidecar voice, the send FX and the PRE and POST pairs. With
 *     nothing recorded, played or metered it looks at none of it;
 *   - out of it, the take that plays: into MAIN;
 *   - the auto sampler's own machine, a 6-OP FM or JUNO: there only while Library wants it, into one input of RECORDER's
 *     and nowhere else, so nobody hears it;
 *   - Library is told which voices play on PRE or POST, whose files are stereo, and whether AUDIO IN has the FX return;
 *   - the pages of Library's (REC among them; status.c has their shortcuts) are its, as Play's are Play's: this file opens and
 *     closes them, which are one page of the box's stack, shows their LEDs and sends Library the Rytm's font.
 *
 * All of this runs in the UI task.
 */
#define SPARE_RANK 40
#define REC_RANK 6                                      /* Q33: shed after the send FX, before Library */
/* the service's ports (services/recorder/recorder_svc.cpp) */
#define REC_CHANNELS 12                                 /* IN 0..11, the box's channels in its own order */
#define REC_VOICE_L 12                                  /* + 0..7 */
#define REC_FX 20                                       /* FX1 L R, FX2 L R */
#define REC_PAIRS 24                                    /* PRE L R, POST L R: as BOX RETURN's outs 0..3 */
#define REC_VOICE_R 28
#define REC_AUTO 36                                     /* what the auto sampler plays */
/* the routes, from REC_ROUTE */
#define REC_RT_VOICE REC_CHANNELS                       /* two a track */
#define REC_RT_FX (REC_RT_VOICE + 2 * XR_TRACKS)        /* four a slot: PRE L R, POST L R */
#define REC_RT_PAIRS (REC_RT_FX + 4 * SFX_SLOTS)
#define REC_RT_OUT (REC_RT_PAIRS + 4)
#define REC_RT_AUTO (REC_RT_OUT + 2)
_Static_assert(REC_RT_AUTO + 1 == REC_NROUTES, "sidecar.c's count of the recorder's routes");

static struct xl_part rec_part = { SC_ITEMS_RECORDER, 1, 1 };
static uint16_t rec_count, rec_first;
#define REC_REQ_INIT { .st = XL_REQ_ON | XL_REQ_DUE, .rank = REC_RANK, .nparts = 1, .control = XL_NONE, .parts = &rec_part, \
                       .g_count = &rec_count, .g_first = &rec_first, .g_group = XW_NONE14 }

static struct xl_part spare_part = { SC_ITEMS_6_OP_FM, 1, 1 };
static uint16_t spare_count, spare_first, spare_inst = XW_NONE14;
#define SPARE_REQ_INIT { .rank = SPARE_RANK, .nparts = 1, .control = XL_NONE, .parts = &spare_part, \
                         .g_count = &spare_count, .g_first = &spare_first, .g_group = XW_NONE14 }

static struct xb_page rec_page = { .inst = XW_NONE14, .page = XN_SCREEN };
static struct {
  uint16_t inst;                                        /* RECORDER's, XW_NONE14 while there is none */
  uint16_t lib;                                         /* the Library that was told */
  uint8_t due;                                          /* 'R' 'V' is */
  uint8_t voices, fx;                                   /* what it said */
  uint8_t font;                                         /* the next character of the font */
  uint8_t track;                                        /* the selected one, as Library was told ('L' 'K', 12 the FX track) */
  uint8_t lit, led[16];
} rec = { .inst = XW_NONE14, .lib = XW_NONE14, .font = PL_FONT_LAST + 1 };

/* --- the audio ------------------------------------------------------------------------------------------------------------ */

static void rec_route_as(int n, int on, struct xw_end src, struct xw_end dst, uint16_t gain, uint8_t flag) {
  struct xl_route *r = &sc_routes[REC_ROUTE + n];
  if (rec.inst == XW_NONE14) on = 0;
  if (on && r->gain != gain) { r->gain = gain; r->flags = 0; }   /* said again below */
  trk_route_as(REC_ROUTE + n, on, src, dst, flag);
}
static void rec_route(int n, int on, struct xw_end src, struct xw_end dst, uint16_t gain) { rec_route_as(n, on, src, dst, gain, 0); }
static void rec_routes(void) {
  uint16_t ret = xr_return();
  int k, t, s;
  for (k = 0; k < REC_CHANNELS; k++) {
    struct xw_end ch = { 0, (uint16_t)k, 0 }, in = { 1, rec.inst, (uint8_t)k };
    rec_route(k, 1, ch, in, XW_GAIN_UNITY);
  }
  for (t = 0; t < XR_TRACKS; t++) {                     /* a voice as its TRACK OUT gets it, at the voice gain */
    /* A silent user slot is shut at its TRACK OUT, which is after this: the core still plays the machine it kept, unheard.
       Up again as soon as the audio side has another kit, for the first notes. */
    uint16_t g = usr_quiet(t) && usr_quiet_heard(t) ? XW_NONE14 : trk[t].group;
    uint8_t v = ins_voice(t);
    uint16_t x = ins_t[t].open ? ins_through(t, trk[t].group, trk[t].inst) : XW_NONE14, by = x != XW_NONE14 ? x : g;   /* after its INSERT */
    uint8_t flag = x != XW_NONE14 ? XL_RT_INSERT : 0;
    struct xw_end l = { 1, by, 0 }, r = { 1, by, 1 };
    struct xw_end il = { 1, rec.inst, (uint8_t)(REC_VOICE_L + v) }, ir = { 1, rec.inst, (uint8_t)(REC_VOICE_R + v) };
    rec_route_as(REC_RT_VOICE + 2 * t, g != XW_NONE14, l, il, TRK_DRY_GAIN, flag);
    rec_route_as(REC_RT_VOICE + 2 * t + 1, g != XW_NONE14 && trk[t].out != OUT_TRK, r, ir, TRK_DRY_GAIN, flag);
  }
  for (s = 0; s < SFX_SLOTS; s++)
    for (k = 0; k < 4; k++) {
      struct xw_end out = { 1, sfx[s].inst, (uint8_t)k }, in = { 1, rec.inst, (uint8_t)(REC_FX + 2 * s + (k & 1)) };
      rec_route(REC_RT_FX + 4 * s + k, sfx[s].inst != XW_NONE14, out, in, XW_GAIN_UNITY);
    }
  for (k = 0; k < 4; k++) {
    struct xw_end out = { 1, ret, (uint8_t)k }, in = { 1, rec.inst, (uint8_t)(REC_PAIRS + k) };
    rec_route(REC_RT_PAIRS + k, ret != XW_NONE14, out, in, XW_GAIN_UNITY);
  }
  for (k = 0; k < 2; k++) {
    struct xw_end out = { 1, rec.inst, (uint8_t)k }, in = { 0, (uint16_t)(SFX_CH_MAIN + k), 0 };
    rec_route(REC_RT_OUT + k, 1, out, in, XW_GAIN_UNITY);
  }
  {
    struct xw_end out = { 1, spare_inst, 0 }, in = { 1, rec.inst, REC_AUTO };
    rec_route(REC_RT_AUTO, spare_inst != XW_NONE14, out, in, XW_GAIN_UNITY);
  }
}
static void rec_grant(void) {
  const struct xl_req *r = &sc_reqs[REC_REQ];
  rec.inst = (r->st & XL_REQ_GRANTED) && rec_count ? rec_first : XW_NONE14;
  rec_routes();
}

/* 'P' 'V' 1 a 6-OP FM, 2 a JUNO, 0 neither any more */
static void spare_want(int machine) {
  struct xl_req *r = &sc_reqs[SPARE_REQ];
  uint16_t item = (uint16_t)(sc_decl.first + (machine == 2 ? SC_ITEMS_JUNO : SC_ITEMS_6_OP_FM));
  if (machine != 1 && machine != 2) {
    if (r->st & XL_REQ_ON) xl_release(&xb_link, sc_decl.place, SPARE_REQ);
    spare_inst = XW_NONE14;
    rec_routes();
  } else if (!(r->st & XL_REQ_ON) || spare_part.item != item) {
    spare_part.item = item;
    usr_ask(SPARE_REQ);
  }
}
static void spare_grant(void) {
  const struct xl_req *r = &sc_reqs[SPARE_REQ];
  spare_inst = (r->st & XL_REQ_GRANTED) && spare_count ? spare_first : XW_NONE14;
  rec_routes();
}

/* --- to Library ------------------------------------------------------------------------------------------------------------ */

static void rec_again(void) {                           /* it is new, or a replay is over */
  rec.due = 1;
  rec.font = PL_FONT_FIRST;
  rec.track = PL_NONE;
}
static void rec_say(void) {
  uint8_t m[5] = { 'R', 'V', 0, 0, fxin_on };
  int t, v = 0;
  for (t = 0; t < XR_TRACKS; t++)
    if (trk[t].group != XW_NONE14 && trk[t].out != OUT_TRK) v |= 1 << ins_voice(t);
  if (!rec.due && rec.voices == v && rec.fx == m[4]) return;
  m[2] = (uint8_t)(v & 0x7f);
  m[3] = (uint8_t)(v >> 7);
  if (!usr_send(m, 5)) return;
  rec.due = 0;
  rec.voices = (uint8_t)v;
  rec.fx = m[4];
}

/* --- the page ---------------------------------------------------------------------------------------------------------------- */

static void rec_page_want(uint16_t inst, int open) {    /* sc_decl's */
  if (inst == XW_NONE14 || inst != lib.inst) return;
  if (!open) { xb_page_close(&rec_page); return; }
  rec_page.inst = inst;
  if (!xb_page_on_top(&rec_page)) xb_page_open(&rec_page);
}
static int md_asked(uint8_t code);                       /* modulation.c */
static int mi_on(int t);                                /* midi.c */
static void st_by_menu(void);                           /* status.c */
static void dsp_web(int on);                            /* display.c */
/* 34 01 on, 16 colours: the page's LEDs. 'P' 'O' code: a page of Play's or Modulation's, from the MENU; Library's is under it, and shows
   again as it closes. 'P' 'W' track, p, u14: that track's P(p + 1), as if its knob was turned (the RSET of CHOP's editor, a row picked
   or a knob of VOICE turned on the touchscreen): of a machine of Sidecar's that a service plays. 'P' 'Y' on: a web page shows VOICE.
   1: it was one of these, from Library */
static int bl_lock(int t, int p, int v);                /* bank_list.c */
static int rec_msg(uint16_t inst, const uint8_t *packed, int len) {
  uint8_t b[80];
  int n, k;
  if (inst == XW_NONE14 || inst != lib.inst) return 0;
  n = xw_unpack78(packed, len, b, sizeof b);
  if (n >= 3 && b[0] == 'P' && b[1] == 'O') {
    st_by_menu();
    if (!md_asked(b[2]) && hot.on) pp_ask(b[2]);
    return 1;
  }
  if (n >= 6 && b[0] == 'P' && b[1] == 'W') {
    if (b[2] < XR_TRACKS && b[3] < 16 && xr_track(b[2], 0, 0) && !mi_on(b[2]) &&
        !(n >= 7 && b[6] && bl_lock(b[2], b[3], b[4] | b[5] << 7))) xr_set(b[2], b[3], b[4] | b[5] << 7);
    return 1;
  }
  if (n >= 3 && b[0] == 'P' && b[1] == 'V') {
    spare_want(b[2]);
    return 1;
  }
  if (n >= 3 && b[0] == 'P' && b[1] == 'Y') {
    dsp_web(b[2]);
    return 1;
  }
  if (n < 3 || b[0] != 0x34) return 0;
  rec.lit = b[2] == 1 && n >= 19;
  for (k = 0; rec.lit && k < 16; k++) rec.led[k] = b[3 + k];
  return 1;
}
void rec_leds(void);
void rec_leds(void) {                                   /* after pl_leds: SEQ mode has its own under the page */
  int k;
  if (!rec.lit || !xb_page_on_top(&rec_page)) return;
  for (k = 0; k < 16; k++) core_led(CORE_LED_TRIG(k), rec.led[k]);
}

/* --- the link ------------------------------------------------------------------------------------------------------------------ */

static void rec_gone(void) {
  xb_page_close(&rec_page);
  rec.lit = 0;
}
static void rec_closed(int fresh) {
  rec_gone();
  if (fresh) rec.inst = rec.lib = spare_inst = XW_NONE14;
}

static void st_say(int again);                          /* status.c */

/* the touchscreen's pages show this track's machine */
static void rec_select(void) {
  int t = core_current_track();
  uint8_t m[3] = { 'L', 'K', (uint8_t)t };
  if (t >= 0 && t <= 12 && t != rec.track && usr_send(m, 3)) rec.track = (uint8_t)t;
}

/* ev_tick, after trk_tick */
void rec_tick(void *ctrl);
void rec_tick(void *ctrl) {
  (void)ctrl;
  if (!sc_decl.on) return;
  smp_routes();
  smp_src();
  rec_routes();
  ext_routes();
  if (rec.lib != lib.inst) {
    rec_gone();
    spare_want(0);                                      /* (it asked for none yet) */
    rec.lib = rec_page.inst = lib.inst;                 /* (the Expander menu opens the page as it is) */
    rec_again();
  }
  if (lib.inst == XW_NONE14 || xl_state(&xb_link) != XL_OPEN) return;
  st_say(rec.due);
  ext_say(rec.due);
  rec_say();
  rec_select();
  rec.font = (uint8_t)pp_font(rec.font, usr_send);
}
