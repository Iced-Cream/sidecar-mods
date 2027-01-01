/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/src_view.c - the picture over the Rytm's SRC page, for the machines upstream draws one for (port plan WP6.1; an exception to
 * its decision D4, decided 2027-01-01: Library draws, as upstream's host does). Included by sidecar.c after status.c.
 *
 * Replaces the SRC view of upstream 0.5.3's remote UI (sidecar-mods a24720d mods/0026-remote-ui/rui.c, its sv_ part: 29 01 and 2A 01).
 * Library draws (services/library/src_page.h) and the core puts its frame over stock's page (expander-core's xb_picture). The keys,
 * the knobs, the locks and the kit stay stock's. To Library:
 *
 *   'P' 'X' track, flag, first, n, n x {value, fraction}     the page is up: P1..P16 at first, then the span that changed. flag is
 *                                             st_machine's; + 0x40 on the track: the values of the step that is held in GRID REC
 *   'P' 'X' 0x7F, why                         it is not any more: 1 a page of an expander's is over it, 0 otherwise
 *
 * All of this runs in the UI task, each tick (50 ms): on a track without a picture two compares; on one with, the search of stock's
 * views (at most 32 links) and, with the page up, 16 words read and compared. Nothing in the audio interrupt.
 */
#define SV_N 16
#define SV_GRID_OBJ 0x419f28d8u                         /* stock's grid: whether GRID REC is on, and the trigs held (rui.c's SQ_GRIDOBJ) */
#ifndef SC_HOST
#define SV_SRC_PAGE() core_view_of(0x401e37acu)         /* SynthPageView's vtable */
#define SV_SMPL_PAGE() core_view_of(0x401e3420u)        /* SamplePageView's */
static int sv_covered(void) {                           /* a BANK key is held: the patterns' view, always there, draws */
  const uint8_t *v = core_view_of(0x401cccb4u);
  return v && v[0x7f];
}
static int sv_step(void) {                              /* the step whose trig is held in GRID REC, -1 none */
  uint32_t o = *(const volatile uint32_t *)SV_GRID_OBJ, h;
  const volatile uint8_t *g = (const volatile uint8_t *)o;
  int k, half;
  if (o < 0x40000000u || o >= 0x44000000u || !g[353] || !g[360]) return -1;
  for (half = 0; half < 2; half++)
    if ((h = *(const volatile uint32_t *)(o + (half ? 0x158u : 0x15cu))) != 0) {
      for (k = 0; !(h >> k & 1); k++) {}
      return 32 * half + k;
    }
  return -1;
}
/* what knob k of the page shows, 8.8: the held step's lock, else the page's own value (a held scene's, too). -1 no knob there */
static int32_t sv_knob(void *view, int k, int step) {
  int32_t id = ((sl_get_fn)SL_CALL(view, 156))(view, k), v = -1;
  if (id <= 0) return -1;
  if (step >= 0) {
    void *set = (void *)((sl_set_fn)SL_CALL(view, 160))(view, -1);
    if (set) v = ((int32_t (*)(void *, int32_t, int32_t))SL_CALL(set, 0x3c))(set, id, step);
  }
  return v >= 0 ? v : ((int32_t (*)(void *, int32_t, int32_t))SL_CALL(view, 0x54))(view, id, -1);
}
#endif

static struct {
  uint8_t on, owed, why;                                /* Library has heard of it; it has to hear that it is over, and why */
  uint8_t track, flag;
  uint8_t held;                                         /* 0x40: the values are a step's */
  uint8_t list;                                         /* bank_list.c: the picture is TBLB's list, over the SMPL page */
  uint16_t lib;                                         /* that Library */
  uint16_t val[SV_N];                                   /* as it has them */
} sv = { .lib = XW_NONE14 };

static int mb_up(void);                                 /* msg_box.c: what is up is a box, not this view */
static void mb_tick(void *ctrl);
static void sv_over(void *bmp) { if (!mb_up()) sl_draw(bmp, 0); }     /* a scene's lock is named in the header, as on stock's pages */
static struct xb_picture sv_pic = { .page = { .inst = XW_NONE14, .page = 0x7f }, .covered = sv_covered, .over = sv_over };

static int sv_has(uint8_t flag) {                       /* DAISYSP, MD, the user slots and MIDI have none: stock's page, as on 0.5.3 */
  return flag != PL_NONE && flag != ST_MIDI && flag != 0x10 && flag != 0x40 && !(flag >= 0x50 && flag <= 0x70);
}
/* the page's knob that P(p + 1) is on, 8 none. DSP SAMPLE has SMP on A, and ENG on the SMPL page; SAMPLER only sample words */
static int sv_knob_of(uint8_t flag, int p) {
  static const uint8_t sampler[8] = { 4, 5, 0, 3, 1, 2, 6, 7 };
  if (flag == 0x21) return p < 8 ? 8 : sampler[p - 8];
  if (flag == 0x20) return p == 10 ? 0 : p == 0 ? 8 : p;
  return p;
}
static uint16_t sv_word(void *view, const struct xr_machine *m, int p, int step) {
  int k, i, knob = sv_knob_of(sv.flag, p), n = m->nparam ? m->nparam : 8;
  int32_t w = -1;
  for (i = 0; i < n && m->param[i] != p; i++) {}
  if (i == n) return 0;                                 /* the machine has no such parameter */
  k = knob < 8 && !sv.list ? knob : -1;
  if (k >= 0) w = sv_knob(view, k, step);
  if (w < 0) w = core_param_word(sv.track, 9 + i);
  return (uint16_t)(w < 0 ? 0 : (w >> 8 & 0x7f) << 7 | (w & 0xff) >> 1);
}
static void sv_say(void *view, const struct xr_machine *m, int all) {
  uint8_t b[6 + 2 * SV_N];
  uint16_t cur[SV_N];
  int p, lo = SV_N, hi = -1, step = sv_step(), held = step >= 0 ? 0x40 : 0;
  all |= held != sv.held;
  for (p = 0; p < SV_N; p++) {
    cur[p] = sv_word(view, m, p, step);
    if (cur[p] == sv.val[p] && !all) continue;
    if (p < lo) lo = p;
    hi = p;
  }
  if (hi < 0) return;
  b[0] = 'P'; b[1] = 'X'; b[2] = (uint8_t)(sv.track | held); b[3] = sv.flag;
  b[4] = (uint8_t)lo; b[5] = (uint8_t)(hi - lo + 1);
  for (p = lo; p <= hi; p++) {
    b[6 + 2 * (p - lo)] = (uint8_t)(cur[p] >> 7);
    b[7 + 2 * (p - lo)] = (uint8_t)(cur[p] & 0x7f);
  }
  if (!usr_send(b, 6 + 2 * (hi - lo + 1))) return;      /* the next tick's */
  for (p = lo; p <= hi; p++) sv.val[p] = cur[p];
  sv.held = (uint8_t)held;
  sv.on = 1;
}
static void sv_end(int why) {
  if (!mb_up()) xb_picture_close(&sv_pic);
  if (sv.on) { sv.owed = 1; sv.why = (uint8_t)why; }
  sv.on = 0;
}

/* ev_tick, after sl_tick */
void sv_tick(void *ctrl);
void sv_tick(void *ctrl) {
  int t = core_current_track(), open = sc_decl.on && lib.inst != XW_NONE14 && xl_state(&xb_link) == XL_OPEN, all;
  const struct xr_machine *m = 0;
  uint8_t flag = PL_NONE;
  void *view = 0;
  mb_tick(ctrl);
  if (!open || sv.lib != lib.inst) {                    /* (a Library that starts over knows of none) */
    xb_picture_close(&sv_pic);
    sv.on = sv.owed = 0;
    sv.lib = sv_pic.page.inst = lib.inst;
    if (!open) { sv.lib = XW_NONE14; return; }
  }
  if (t >= 0 && t < XR_TRACKS && (m = xr_track(t, 0, 0)) != 0) flag = st_machine(t);
  if (m && sv_has(flag) && xb_screen_state() != 1) view = sv.list ? SV_SMPL_PAGE() : SV_SRC_PAGE();
  if (!view) sv_end(xb_screen_state() == 1);
  if (sv.owed) {
    uint8_t b[4] = { 'P', 'X', 0x7f, sv.why };
    if (!usr_send(b, 4)) return;
    sv.owed = 0;
  }
  if (!view) return;
  all = !sv.on || t != sv.track || flag != sv.flag || !xb_picture_is_open(&sv_pic);
  sv.track = (uint8_t)t;
  sv.flag = flag;
  sv_say(view, m, all);
  if (sv.on && !xb_picture_is_open(&sv_pic)) xb_picture_open(&sv_pic);
}
