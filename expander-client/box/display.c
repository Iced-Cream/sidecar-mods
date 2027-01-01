/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/display.c - Sidecar's touchscreen app, Display (services/display), on the box: its request, the Rytm's keys that turn its
 * pages, and what VOICE shows of the Rytm. Included by sidecar.c after modulation.c.
 *
 * Only an expander with a display of its own has the PANEL service. Until the runtime says that it has it, the service is
 * neither offered nor asked for, so an expander without a touchscreen never gets those 0.9 MB sent.
 *
 *   72 01 page                             to Display: that page, in front, by upstream's number (sidecar_ui.h); 0 HOME
 *   74 01 page, n5 feeds                   from Display: what it shows and the views it wants (services/common/display_feed.h)
 *   'P' 'K' track, flag, machine, v1..v8   to Library, which fills VOICE (services/library/touch.h): the selected track, only while
 *                                          VOICE shows, or the web page's Voice ('P' 'Y' on, from Library), and as any of it changes
 *
 * The keys are 0.5.3's: UP + T1 to T8 are the touchscreen's sidebar, T9 its SCOPE. SONG, REC, STATUS, PROJECT and POOL come up there
 * instead of on the Rytm's screen while there is a display (UP + YES still opens SIDECAR on the Rytm) (pi/engine/voice_pi.cpp OwnPages). A page that follows the selected track gives way to
 * the one its machine has. What the screen shows of the rest comes from Play, Modulation and Library, which it asks itself; the
 * lines (60) of keys nobody has a use for yet end here.
 */
#define DSP_REQ 15
#define DSP_F_VOICE 4                                   /* display_feed.h's kVoice */
#define DSP_MIDI 0x01                                   /* st_machine's */
enum { DSP_P_HOME = 0, DSP_P_SET = 1, DSP_P_FX = 2, DSP_P_SEQ = 4, DSP_P_PAT = 5, DSP_P_MACHINE = 7, DSP_P_VOICE = 8, DSP_P_SONG = 10,
       DSP_P_REC = 11, DSP_P_SCOPE = 12, DSP_P_STATUS = 13, DSP_P_PROJECT = 14, DSP_P_POOL = 15, DSP_P_CHOP = 17, DSP_P_MORPH = 20 };
#define DSP_RANK 41                                     /* before all that sounds, the auto sampler's machine too */
#define DSP_REQ_INIT { .rank = DSP_RANK, .control = SC_ITEMS_DISPLAY, .g_group = XW_NONE14 }

static struct {
  uint16_t inst;
  uint8_t init, on;                                     /* the item waits for a display; it is asked for */
  uint8_t due;                                          /* 72 is */
  uint8_t show;                                         /* its page */
  uint8_t page, voice;                                  /* what it shows; it wants VOICE's view */
  uint8_t web;                                          /* a web page does */
  uint8_t track, follows;                               /* the track it was last at, and that one's page */
  uint8_t said[13];                                     /* 'P' 'K', as Library has it; [0] 0: not */
  uint16_t lib;                                         /* that Library */
} dsp = { .inst = XW_NONE14 };

static struct xl_item *dsp_item(void) { return &xb_link.t->items[sc_decl.first + SC_ITEMS_DISPLAY]; }

static void dsp_grant(void) {
  const struct xl_req *r = &sc_reqs[DSP_REQ];
  uint16_t inst = r->st & XL_REQ_GRANTED ? r->g_control : XW_NONE14;
  if (inst == dsp.inst && (r->g_flags & 1)) return;
  dsp.inst = inst;
  dsp.due = inst != XW_NONE14;
  dsp.show = dsp.page = dsp.voice = 0;
}
static void dsp_closed(int fresh) { if (fresh) dsp.inst = XW_NONE14; }
static int dsp_msg(uint16_t inst, const uint8_t *packed, int len) {   /* 1: it was Display's */
  uint8_t b[16];
  if (inst == XW_NONE14 || inst != dsp.inst) return 0;
  if (len < (int)sizeof b && xw_unpack78(packed, len, b, sizeof b) >= 4 && b[0] == 0x74 && b[1] == 1) {
    uint8_t voice = b[3] >> DSP_F_VOICE & 1;
    if (voice && !dsp.voice) dsp.said[0] = 0;
    dsp.page = b[2];
    dsp.voice = voice;
  }
  return 1;
}

/* --- the keys -------------------------------------------------------------------------------------------------------------- */

static uint8_t st_machine(int t);                       /* status.c */
static int dsp_voice_page(int t) {                      /* a track's: the machine view, CHOP's slices or VOICE */
  uint8_t m = t >= 0 && t < XR_TRACKS ? st_machine(t) : PL_NONE;
  return m == 0x38 || m == 0x28 ? DSP_P_MACHINE : m == 0x18 ? DSP_P_CHOP : DSP_P_VOICE;
}
static int dsp_page(uint8_t code) {                     /* 1: the page of UP + T(code) is the touchscreen's, and it turns to it */
  static const uint8_t page[] = { 0xff, DSP_P_HOME, DSP_P_SEQ, DSP_P_PAT, DSP_P_VOICE, DSP_P_FX, DSP_P_SONG, DSP_P_REC, DSP_P_SET,
                                  DSP_P_SCOPE, DSP_P_STATUS, 0xff, DSP_P_PROJECT, DSP_P_POOL, DSP_P_MORPH };
  if (dsp.inst == XW_NONE14 || code >= sizeof page || page[code] == 0xff) return 0;
  dsp.show = page[code] == DSP_P_VOICE ? (uint8_t)dsp_voice_page(core_current_track()) : page[code];
  dsp.due = 1;
  return 1;
}
static void dsp_key(uint8_t code) { dsp_page(code); }   /* the core eats both keys; without a display they do nothing, as 0.5.3's */
#define DSP_KEY(code) { PL_P_UP, (code) - 1, XN_K_CALL, (code), dsp_key }
#define DSP_SHORTCUTS DSP_KEY(1), DSP_KEY(2), DSP_KEY(3), DSP_KEY(4), DSP_KEY(5), DSP_KEY(8), DSP_KEY(9)     /* sc_decl's */

/* --- VOICE ----------------------------------------------------------------------------------------------------------------- */

static void dsp_follow(void) {                          /* another track, or another machine on it */
  int t = core_current_track(), page;
  if (t < 0 || t >= XR_TRACKS) return;
  page = dsp_voice_page(t);
  if (t == dsp.track && page == dsp.follows) return;
  dsp.track = (uint8_t)t;
  dsp.follows = (uint8_t)page;
  if (dsp.due || page == dsp.page || (dsp.page != DSP_P_MACHINE && dsp.page != DSP_P_VOICE && dsp.page != DSP_P_CHOP)) return;
  dsp.show = (uint8_t)page;
  dsp.due = 1;
}
static void dsp_voice(void) {
  uint8_t m[sizeof dsp.said];
  int t = core_current_track(), k, w;
  if (lib.inst != dsp.lib) { dsp.lib = lib.inst; dsp.said[0] = dsp.web = 0; }
  if (!(dsp.voice || dsp.web) || t < 0 || t >= XR_TRACKS) return;
  m[0] = 'P'; m[1] = 'K'; m[2] = (uint8_t)t;
  m[3] = st_machine(t);
  m[4] = m[3] == PL_NONE ? (uint8_t)(sm_machine(sm_sound(t)) & 0x7f) : 0;
  for (k = 0; k < 8; k++) {                             /* the services have the values of Sidecar's own */
    w = m[3] == PL_NONE ? core_param_word(t, 9 + k) : m[3] == DSP_MIDI ? core_param_word(t, 9 + mi_word(k)) : 0;
    m[5 + k] = (uint8_t)(w < 0 ? 0 : w >> 8 & 0x7f);
  }
  for (k = 0; k < (int)sizeof m && m[k] == dsp.said[k]; k++) {}
  if (k == (int)sizeof m || !usr_send(m, sizeof m)) return;
  for (k = 0; k < (int)sizeof m; k++) dsp.said[k] = m[k];
}

static void dsp_web(int on) {
  if (on && !dsp.web) dsp.said[0] = 0;
  dsp.lib = lib.inst;                                   /* (that Library's word) */
  dsp.web = on != 0;
}

/* ev_tick, after usr_tick */
void dsp_tick(void *ctrl);
void dsp_tick(void *ctrl) {
  int here;
  (void)ctrl;
  if (!sc_decl.on) return;
  if (!dsp.init) { dsp_item()->state = XL_IT_FAILED; dsp.init = 1; }   /* before the link opens: not offered (users.c) */
  if (xl_state(&xb_link) != XL_OPEN) return;
  dsp_voice();                                          /* (for a web page also without a display) */
  here = xl_service(&xb_link, XW_SERVICE_PANEL) >= 0;
  if (here && !dsp.on) {
    dsp.on = 1;
    dsp_item()->code = 0;
    xl_offer(&xb_link, (uint16_t)(sc_decl.first + SC_ITEMS_DISPLAY));
    usr_ask(DSP_REQ);
  } else if (!here && dsp.on) {                         /* another expander, or one started without its display */
    uint8_t st = dsp_item()->state;
    if (st == XL_IT_OFFERED || st == XL_IT_SENDING || st == XL_IT_LOADING) return;   /* its answer first */
    dsp.on = 0;
    dsp_item()->state = XL_IT_FAILED;
    xl_release(&xb_link, sc_decl.place, DSP_REQ);
    dsp.inst = XW_NONE14;
  }
  if (dsp.inst == XW_NONE14) return;
  dsp_follow();
  if (dsp.due) {
    uint8_t out[24], page[3] = { 0x72, 1, dsp.show };
    struct xw_box_msg m = { dsp.inst, XW_NONE14, page, sizeof page };
    if (xl_send(&xb_link, out, xw_enc_box_msg(out, sizeof out, &m))) dsp.due = 0;
  }
}
