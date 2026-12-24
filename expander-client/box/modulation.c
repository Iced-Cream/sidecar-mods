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
  uint8_t anew;                                         /* params.c holds nothing any more: all of it is to come again */
  uint8_t told[13];                                     /* the kit and the machines as last said */
} md = { .inst = XW_NONE14 };

static void md_again(void) { md.due = 3; md.anew = 1; }
static void md_grant(void) {
  const struct xl_req *r = &sc_reqs[MD_REQ];
  uint16_t inst = r->st & XL_REQ_GRANTED ? r->g_control : XW_NONE14;
  if (inst == md.inst && (r->g_flags & 1)) return;
  md.inst = inst;
  prm_lost();
  md_again();
}
static void md_closed(int fresh) {
  if (fresh) md.inst = XW_NONE14;
  prm_lost();
}
static int md_msg(uint16_t inst) { return inst != XW_NONE14 && inst == md.inst; }
static int md_msg_now(uint16_t inst, const uint8_t *packed, int len) {   /* the MIDI task */
  static uint8_t b[2 + 3 + 7 * 20 + 1];                 /* the longest, an 09 of 20 (services/modulation/rytm.h) */
  int n;
  if (!md_msg(inst)) return 0;
  n = xw_unpack78(packed, len, b, sizeof b);
  if (n < 3 || b[0] != 0x5a || b[1] != 1) return 0;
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

/* ev_tick */
void md_tick(void *ctrl);
void md_tick(void *ctrl) {
  static const uint8_t src[2] = { XW_NOTE_SRC_BOX, XW_NOTE_SRC_ANY };
  int k;
  (void)ctrl;
  if (!sc_decl.on || md.inst == XW_NONE14 || xl_state(&xb_link) != XL_OPEN) return;
  md_tell();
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
