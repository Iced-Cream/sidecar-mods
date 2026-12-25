/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/display.c - Sidecar's touchscreen app, Display (services/display), on the box: its request, and the word that brings its
 * pages up. Included by sidecar.c after modulation.c.
 *
 * Only an expander with a display of its own has the PANEL service. Until the runtime says that it has it, the service is
 * neither offered nor asked for, so an expander without a touchscreen never gets those 0.9 MB sent.
 *
 *   72 01 page         to Display: that page, in front; 0 HOME
 *
 * What the screen shows of the sequencer, the modulation and the lists comes from Play, Modulation and Library, which it asks
 * itself. The pages with the mod's own data (VOICE, INSERTS, MASTER, PAT, SCOPE, STATUS) get none yet: what Display sends here,
 * the lines (60) of their keys and the views it wants (74), is taken and not acted on.
 */
#define DSP_REQ 15
#define DSP_RANK 41                                     /* before all that sounds, the auto sampler's machine too */
#define DSP_REQ_INIT { .rank = DSP_RANK, .control = SC_ITEMS_DISPLAY, .g_group = XW_NONE14 }

static struct {
  uint16_t inst;
  uint8_t init, on;                                     /* the item waits for a display; it is asked for */
  uint8_t due;                                          /* 72 is */
} dsp = { .inst = XW_NONE14 };

static struct xl_item *dsp_item(void) { return &xb_link.t->items[sc_decl.first + SC_ITEMS_DISPLAY]; }

static void dsp_grant(void) {
  const struct xl_req *r = &sc_reqs[DSP_REQ];
  uint16_t inst = r->st & XL_REQ_GRANTED ? r->g_control : XW_NONE14;
  if (inst == dsp.inst && (r->g_flags & 1)) return;
  dsp.inst = inst;
  dsp.due = inst != XW_NONE14;
}
static void dsp_closed(int fresh) { if (fresh) dsp.inst = XW_NONE14; }
static int dsp_msg(uint16_t inst) { return inst != XW_NONE14 && inst == dsp.inst; }   /* 1: it was Display's */

/* ev_tick, after usr_tick */
void dsp_tick(void *ctrl);
void dsp_tick(void *ctrl) {
  static const uint8_t home[3] = { 0x72, 1, 0 };
  int here;
  (void)ctrl;
  if (!sc_decl.on) return;
  if (!dsp.init) { dsp_item()->state = XL_IT_FAILED; dsp.init = 1; }   /* before the link opens: not offered (users.c) */
  if (xl_state(&xb_link) != XL_OPEN) return;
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
  if (!dsp.due || dsp.inst == XW_NONE14) return;
  {
    uint8_t out[24];
    struct xw_box_msg m = { dsp.inst, XW_NONE14, home, sizeof home };
    if (xl_send(&xb_link, out, xw_enc_box_msg(out, sizeof out, &m))) dsp.due = 0;
  }
}
