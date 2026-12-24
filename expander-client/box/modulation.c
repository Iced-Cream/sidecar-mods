/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/modulation.c - Sidecar's modulation service, Modulation (services/modulation), on the box: the request for it and
 * the two note routes that bring it controllers. Included by sidecar.c.
 *
 * MIDI learn hears what 0.5.3's host heard: the Rytm's own controllers on its USB MIDI (a learned route's port 0) and
 * those of every MIDI device in the expander's USB-A ports. Not the computer's: a route of its channels would take their
 * notes from the Rytm. A note route is live state and ends with its instance, so both are made again after a grant and
 * after a replay (docs/WIRE.md "Note routes").
 *
 * Its answers to console lines (60) come here when the mod sent the line, which it does not yet. Not here either: the
 * QUICK PERF knob ('M' 'Q') and the notes of the Rytm's own tracks ('N', for the send FX's LFOs).
 */
#define MD_REQ 13
#define MD_RANK 3                                       /* Q33: shed after Play */
#define MD_REQ_INIT { .st = XL_REQ_ON | XL_REQ_DUE, .rank = MD_RANK, .control = SC_ITEMS_MODULATION, .g_group = XW_NONE14 }
#define MD_NOTE_ROUTE 1                                 /* and 2: Play's is 0 */
extern struct xb_decl sc_decl;
static struct xl_req sc_reqs[];

static struct {
  uint16_t inst;
  uint8_t due;                                          /* a bit a route not made yet */
} md = { XW_NONE14, 0 };

static void md_again(void) { md.due = 3; }
static void md_grant(void) {
  const struct xl_req *r = &sc_reqs[MD_REQ];
  uint16_t inst = r->st & XL_REQ_GRANTED ? r->g_control : XW_NONE14;
  if (inst == md.inst && (r->g_flags & 1)) return;
  md.inst = inst;
  md_again();
}
static void md_closed(int fresh) { if (fresh) md.inst = XW_NONE14; }
static int md_msg(uint16_t inst) { return inst != XW_NONE14 && inst == md.inst; }

/* ev_tick */
void md_tick(void *ctrl);
void md_tick(void *ctrl) {
  static const uint8_t src[2] = { XW_NOTE_SRC_BOX, XW_NOTE_SRC_ANY };
  int k;
  (void)ctrl;
  if (!sc_decl.on || !md.due || md.inst == XW_NONE14 || xl_state(&xb_link) != XL_OPEN) return;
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
