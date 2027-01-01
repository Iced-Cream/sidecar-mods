/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/bank_list.c - the list that knob A opens over the SRC page of a machine whose A picks a row: a sample, a table, an instrument
 * or a preset (port plan WP6.1). Included by sidecar.c after up_map.c.
 *
 * Replaces the bank list of upstream 0.5.3's remote UI (sidecar-mods a24720d mods/0026-remote-ui/rui.c: its ls_ part, u46_tick, and
 * ls_lock; message 4A). Library has the list, its cursor and the card's files behind it, and draws them over the page, where its
 * picture is (src_view.c; services/library/bank_list.h). Here are the keys and the knob while it is open:
 *
 *   A turned            opens it; that turn moves nothing. Then it moves the cursor. WAVETABLE's TBLB: E of its SMPL page
 *   LEFT RIGHT UP DOWN  Library's, with FUNC too
 *   YES, NO             close it; YES sets the row under the cursor, as a lock on the steps whose trigs are held in GRID REC, else
 *                       in the kit as a turn would
 *   FUNC + YES          the card's files for that row. Also on the page itself, where it opens the list with them. Library's
 *                       answer gives it YES and NO too, until it says that they are over. H sets how loud a file is heard there
 *   UP + SRC            the SRC page of the track, with the list open
 *   the rest            closes it and is the Rytm's. Trigs, pads, FUNC, RECORD, PLAY and STOP leave it open
 *
 *   'P' 'B' 0, track, flag, p, hi, lo, why     it opened: on P(p + 1), whose 14-bit value is hi.lo; why 1 with the files at once
 *   'P' 'B' 1, yes                             it closed; 1: with YES
 *   'P' 'B' 2, knob, 64 + turn, func           knob 0 the list's, 7 H
 *   'P' 'B' 3, code, down                      a key: 0 let go, 1 pressed, 2 pressed with FUNC
 *   <- 'P' 'B' track, on                       the files are open, or not any more
 *   <- 'P' 'W' track, p, lo, hi, 1             YES's row (recorder.c): on the steps that were held
 *
 * All of this runs in the UI task: a compare a key and a turn, two a tick (50 ms) while it is closed. Nothing in the audio interrupt.
 */
#define BL_LEFT 0x40                                    /* RIGHT UP DOWN YES NO after it */
#define BL_YES 0x44
#define BL_NO 0x45
#define BL_SRC 0x31
#define BL_PADS 0x90
#define BL_SECOND 20                                    /* ticks */
#define BL_PREVIEW 7                                    /* H */
#define BL_TBLB 12                                      /* P13 */
#define BL_QN 10
#define BL_QM 10

static struct {
  uint8_t on, track, flag, p, knob;                     /* its parameter, and the knob that turns it */
  uint8_t files, wait;                                  /* YES and NO are Library's; ticks until it has to have said so, 0 it has */
  uint8_t down, said;                                   /* keys LEFT to NO, a bit each: pressed here; and Library was told */
  uint8_t shown, age;                                   /* the picture has been there; ticks since it opened, up to a second */
  uint8_t src, src_track, src_flag;                     /* UP + SRC: ticks left for the page to come */
  uint8_t held, held_track, held_pattern;               /* YES had trigs held: ticks that their steps are good for */
  uint32_t steps[2];                                    /* 0..31, 32..63 */
  uint16_t lib;
  uint8_t n, q[BL_QN][BL_QM];                           /* for the link: a length and its bytes */
} bl = { .lib = XW_NONE14 };

#ifndef SC_HOST
static int bl_held(uint32_t *to) {                      /* the trigs held in GRID REC, as sv_step has the first of them */
  uint32_t o = *(const volatile uint32_t *)SV_GRID_OBJ;
  if (sv_step() < 0) return 0;
  to[0] = *(const volatile uint32_t *)(o + 0x15cu);
  to[1] = *(const volatile uint32_t *)(o + 0x158u);
  return 1;
}
#endif

static void bl_flush(void) {
  int k = 0, i, j;
  while (k < bl.n && usr_send(bl.q[k] + 1, bl.q[k][0])) k++;
  for (i = k; k && i < bl.n; i++)
    for (j = 0; j < BL_QM; j++) bl.q[i - k][j] = bl.q[i][j];
  bl.n = (uint8_t)(bl.n - k);
}
static void bl_put(const uint8_t *m, int n) {           /* the last two places are for a key let go, and the list's end */
  int k, spare = m[2] == 1 ? 0 : m[2] == 3 && !m[4] ? 1 : 2;
  if (bl.n >= BL_QN - spare) return;
  bl.q[bl.n][0] = (uint8_t)n;
  for (k = 0; k < n; k++) bl.q[bl.n][1 + k] = m[k];
  bl.n++;
  bl_flush();
}
static void bl_turn(int knob, int d, int func) {
  uint8_t *q = bl.n ? bl.q[bl.n - 1] : 0;               /* a turn that waits takes this one too */
  uint8_t m[6] = { 'P', 'B', 2, (uint8_t)knob, 0, (uint8_t)func };
  if (q && q[3] == 2 && q[4] == knob && q[6] == func) { d += q[5] - 64; bl.n--; }
  m[4] = (uint8_t)(64 + (d > 63 ? 63 : d < -63 ? -63 : d));
  if (d) bl_put(m, 6);
}
static void bl_key_say(unsigned code, int down) {
  uint8_t m[5] = { 'P', 'B', 3, (uint8_t)code, (uint8_t)down };
  bl_put(m, 5);
}
static void bl_close(int yes) {
  uint8_t m[4] = { 'P', 'B', 1, (uint8_t)yes };
  if (!bl.on) return;
  bl.on = bl.files = sv.list = 0;
  bl_put(m, 4);
}

/* the parameter that A picks a row with, -1 none */
static int bl_param(uint8_t flag) {
  return flag == 0x38 || flag == 0x28 || flag == 0x30 || flag == 0x18 || flag == 0x08 || flag == 0x48 ? 0 : flag == 0x20 || flag == 0x21 ? 10 : -1;
}
static int bl_presets(uint8_t flag) { return flag == 0x08 || flag == 0x48; }
static int bl_page(void) {                              /* the SRC page that shows has a list */
  return sv.on && !sl.side && sv.track == core_current_track() && xb_picture_shows(&sv_pic) && bl_param(sv.flag) >= 0;
}
static int bl_smpl(void) {                              /* WAVETABLE's SMPL page, for TBLB */
  int t = core_current_track();
  return sc_decl.on && lib.inst != XW_NONE14 && !sl.side && t >= 0 && t < XR_TRACKS && st_machine(t) == 0x28 && !xb_screen_state() &&
         !core_stock_overlay() && SV_SMPL_PAGE() != 0 && !sv_covered();
}
static void bl_open(int p, int files) {
  int t = core_current_track(), w = p == BL_TBLB ? core_param_word(t, 9 + p) : 0, v = p == BL_TBLB ? (w < 0 ? 0 : w >> 1) : sv.val[p];
  uint8_t flag = st_machine(t);
  uint8_t m[9] = { 'P', 'B', 0, (uint8_t)t, flag, (uint8_t)p, (uint8_t)(v >> 7 & 0x7f), (uint8_t)(v & 0x7f), (uint8_t)files };
  bl.track = (uint8_t)t;
  bl.flag = flag;
  bl.p = (uint8_t)p;
  bl.knob = p == BL_TBLB ? 4 : 0;
  bl.shown = p != BL_TBLB;
  sv.list = p == BL_TBLB;
  bl.age = bl.src = bl.held = 0;
  bl.files = (uint8_t)files;
  bl.wait = files ? BL_SECOND : 0;
  bl.on = 1;
  bl_put(m, 9);
}

int32_t bl_enc(void *brain, void *ev);
int32_t bl_enc(void *brain, void *ev) {                 /* before every other of the mod's: order 2. The event: pl_enc's */
  const int32_t *e = (const int32_t *)ev;
  int i = e[3], func = ((const uint8_t *)ev)[20] || pp.fn;
  (void)brain;
  if (bl.on) {
    if (i == bl.knob || (i == BL_PREVIEW && bl.files && !bl_presets(bl.flag))) { bl_turn(i == bl.knob ? 0 : i, e[4], func); return 1; }
    bl_close(0);
    return 0;
  }
  if ((i != 0 && i != 4) || !e[4] || (pp.trigs && pp_steps() == 1)) return 0;   /* (a step of Play's is held: its lock) */
  if (i == 0 ? !bl_page() : !bl_smpl()) return 0;
  bl_open(i == 0 ? bl_param(sv.flag) : BL_TBLB, 0);
  return 1;
}

static int32_t bl_press(unsigned code, int func) {
  unsigned bit = code >= BL_LEFT && code <= BL_NO ? 1u << (code - BL_LEFT) : 0;
  if (!bl.on) {
    if (code == BL_YES && func && bl_page()) { bl.down |= (uint8_t)bit; bl_open(bl_param(sv.flag), 1); return 1; }
    if (code == BL_SRC && um.down && !func && !sl.side && !xb_screen_state() && !pp.down) {
      int t = core_current_track();
      uint8_t flag = t >= 0 && t < XR_TRACKS ? st_machine(t) : PL_NONE;
      if (bl_param(flag) >= 0) { bl.src = BL_SECOND; bl.src_track = (uint8_t)t; bl.src_flag = flag; }
    }
    return 0;
  }
  if (!bit) {
    if (code < 16 || code == KEYID_FUNC || (code >= PL_K_REC && code <= PL_K_STOP) || (code >= BL_PADS && code < BL_PADS + 12)) return 0;
    bl_close(0);
    return 0;
  }
  um.alone = 0;                                         /* UP is a cursor here: no map of the shortcuts */
  bl.down |= (uint8_t)bit;
  if (!bl.files && code == BL_YES && func) {
    bl.files = 1;
    bl.wait = BL_SECOND;
  } else if (!bl.files && (code == BL_YES || (code == BL_NO && (!func || bl_presets(bl.flag))))) {
    bl.held = code == BL_YES && bl_held(bl.steps) ? BL_SECOND : 0;
    bl.held_track = bl.track;
    bl.held_pattern = (uint8_t)core_current_pattern();
    bl_close(code == BL_YES);
    return 1;
  }
  bl.said |= (uint8_t)bit;
  bl_key_say(code, func ? 2 : 1);
  return 1;
}
int32_t bl_key(void *brain, void *ev);
int32_t bl_key(void *brain, void *ev) {                 /* after um_key, before every other of the mod's: order 2 */
  const uint32_t *e = (const uint32_t *)ev;
  unsigned code = e[3] & 0xff, bit = code >= BL_LEFT && code <= BL_NO ? 1u << (code - BL_LEFT) : 0;
  int func = (e[4] & KEY_FUNC) != 0 || pp.fn;
  (void)brain;
  if (!(e[4] & KEY_PRESS)) {
    if (!(bl.down & bit)) return 0;
    bl.down &= (uint8_t)~bit;
    if (bl.said & bit) bl_key_say(code, 0);
    bl.said &= (uint8_t)~bit;
    return 1;
  }
  if (bl.down & bit) {                                  /* held: again, where it moves a cursor */
    if (bl.on && bl.said & bit && code < BL_YES) bl_key_say(code, func ? 2 : 1);
    return 1;
  }
  return e[4] & KEY_REPEAT ? 0 : bl_press(code, func);
}

/* YES's row on the steps that were held: 1 they have it, or may not; 0 none was */
static int bl_lock(int t, int p, int v) {
  struct core_track_edit e;
  int word = p == 7 ? 9 : p < 7 ? 10 + p : 9 + p, id = p ? SM_REC + word - 17 : SM_SRC_IDS(sm_machine(sm_sound(t)))[0];
  int s, n, has = 0, fine = (v & 0x7f) != 0, room;
  if (!bl.held || t != bl.held_track) return 0;
  bl.held = 0;
  if (core_current_pattern() != bl.held_pattern) return 1;
  n = core_track_length(t);
  room = core_lock_room(t, id, 0);
  if (core_track_edit(t, &e)) return 1;
  for (s = 0; s < 64; s++) has |= !(e.locks[88 * s + 2 * word] & 0x80);
  if (has) fine |= e.locks[0x1600 + word];
  else if (room < fine) { core_track_edit_done(&e, 0); return 1; }   /* (two rows with the bank, as stock counts them) */
  e.locks[0x1600 + word] = (uint8_t)fine;
  for (s = 0; s < 64 && (s < n || n < 1); s++)
    if (bl.steps[s >> 5] >> (s & 31) & 1) {
      e.locks[88 * s + 2 * word] = (uint8_t)(v >> 7 & 0x7f);
      e.locks[88 * s + 2 * word + 1] = (uint8_t)(v << 1);
    }
  core_track_edit_done(&e, 1);
  return 1;
}
static int bl_msg(uint16_t inst, const uint8_t *packed, int len) {
  uint8_t b[8];
  int n;
  if (inst != lib.inst) return 0;
  n = xw_unpack78(packed, len, b, sizeof b);
  if (n != 4 || b[0] != 'P' || b[1] != 'B') return 0;
  if (bl.on && b[2] == bl.track) { bl.files = b[3] != 0; bl.wait = 0; }
  return 1;
}

/* ev_tick, after sv_tick */
void bl_tick(void *ctrl);
void bl_tick(void *ctrl) {
  (void)ctrl;
  if (bl.lib != lib.inst) {                             /* one that starts over has no list */
    bl.lib = lib.inst;
    bl.on = bl.files = bl.n = bl.said = bl.src = bl.held = sv.list = 0;
  }
  if (bl.n) bl_flush();
  if (bl.held) bl.held--;
  if (bl.on) {
    int there = sv.on && sv.track == bl.track && sv.flag == bl.flag && xb_picture_shows(&sv_pic);
    bl.shown |= (uint8_t)there;
    if (bl.age < BL_SECOND) bl.age++;
    if (!there && (bl.shown || bl.age >= BL_SECOND)) bl_close(0);
    if (bl.wait && !--bl.wait) bl.files = 0;
  }
  if (!bl.src) return;
  bl.src--;
  if (bl.on || sl.side || xb_screen_state() || core_current_track() != bl.src_track || st_machine(bl.src_track) != bl.src_flag) bl.src = 0;
  else if (bl_page() && sv.flag == bl.src_flag) bl_open(bl_param(sv.flag), 0);
}
