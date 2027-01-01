/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/juno.c - JUNO's knobs follow its preset (port plan WP2.2). Included by sidecar.c after src_view.c.
 *
 * Replaces sidecar-mods a24720d mods/0021-ext's message 15 (ext.c jn_sysex, ext_ui_tick): as PAT picks another patch, CUT RES ENV
 * ATK DEC REL are set to that patch's own six sliders, as turns of the knobs: the SRC page shows them and the kit keeps them.
 *
 * Only for a patch that a hand chose, which is seen here: PAT of a sound is another and its six are not (a turn on the SRC page, a
 * CC, a row picked on the touchscreen), or JUNO was chosen for it. Another kit, pattern or project, a kit loaded again and a loaded
 * sound come with knobs of their own, which stay; a lock and an LFO never move the sound's word. 0.5.3 also wrote the six at the
 * first report with another kit's PAT, over the knobs that kit was saved with; upstream stopped that in 0.6.2.
 *
 *   'J' 'H' PAT                         to the track's JUNO instances: chosen by hand. Again every 200 ms until the answer
 *   'J' 'K' u14 voice, k0..k5, PAT      from Library, for a voice: its track's six are to be these, if its PAT still is that one.
 *                                       + 0x80 on PAT: no choice here, the patch in PAT's row of the list was replaced
 *
 * All of this runs in the UI task, each tick (50 ms): a track on another machine costs a look at its sound, one on JUNO 16
 * characters and seven words read and compared. Nothing in the audio interrupt.
 */
#define JN_AGAIN 4                                      /* ticks */
#define JN_PAT 10                                       /* the sound's index of P1; CUT to REL follow it */
static struct jn_track {
  const uint8_t *snd;                                   /* 0: nothing known */
  uint8_t name[16], machine, pat, six[6];
  uint8_t due, wait;                                    /* chosen by hand and not answered; ticks until it is said again */
  uint8_t set;                                          /* stock put a machine on it since the last look */
} jn[XR_TRACKS];

static void jn_drop(void) {                             /* midi.c: a kit was loaded over the one that plays, or a project opened */
  int t;
  for (t = 0; t < XR_TRACKS; t++) jn[t].snd = 0;
}
static int jn_word(int t, int k) { int w = core_param_word(t, JN_PAT + k); return w < 0 ? 0 : w >> 8 & 0x7f; }
static int jn_listed(void) { return usl.open || usl.snd != 0; }   /* the machine list: what its cursor passes is no choice yet */
static int jn_same_sound(const struct jn_track *j, const uint8_t *snd) {
  int k, same = snd && j->snd == snd;
  for (k = 0; same && k < 16; k++) same = j->name[k] == snd[MI_NAME + k];
  return same;
}
static int jn_same_six(const struct jn_track *j, int t) {
  int k, same = 1;
  for (k = 0; same && k < 6; k++) same = j->six[k] == jn_word(t, 1 + k);
  return same;
}
static int jn_fresh(int t) {                            /* the six are what stock gives a machine just chosen (sc_machine_juno) */
  int k, is = 1;
  for (k = 1; is && k < 7; k++) is = jn_word(t, k) == 64;
  return is;
}
static int jn_say(int t, int pat) {                     /* 1: every instance has it */
  const struct xl_req *r = &sc_reqs[t];
  const uint8_t d[3] = { 'J', 'H', (uint8_t)pat };
  uint16_t first = smp_inst(t, SC_JUNO);
  int k, i;
  if (first == XW_NONE14) return 0;
  for (k = 0; k < r->nparts && !(r->parts[k].item == sc_machines[SC_JUNO].item && r->g_count[k]); k++) {}
  for (i = 0; i < r->g_count[k]; i++) {
    uint8_t out[16];
    struct xw_box_msg m = { (uint16_t)(first + i), XW_NONE14, d, 3 };
    if (!xl_send(&xb_link, out, xw_enc_box_msg(out, sizeof out, &m))) return 0;
  }
  return 1;
}

/* ev_machine_set, stock's setter */
void jn_machine(uint32_t pre, void *sound, int32_t machine, int32_t track);
void jn_machine(uint32_t pre, void *sound, int32_t machine, int32_t track) {
  (void)sound; (void)machine;
  if (!pre && track >= 0 && track < XR_TRACKS) jn[track].set = 1;
}

/* ev_tick, after usr_tick, which follows the machine list */
void jn_tick(void *ctrl);
void jn_tick(void *ctrl) {
  int t, k;
  (void)ctrl;
  if (!sc_decl.on || jn_listed()) return;
  for (t = 0; t < XR_TRACKS; t++) {
    struct jn_track *j = &jn[t];
    const uint8_t *snd = sm_sound(t);
    int m = sm_machine(snd), set = j->set, same = jn_same_sound(j, snd), pat;
    j->set = 0;
    if (!same) {
      j->snd = snd;
      for (k = 0; snd && k < 16; k++) j->name[k] = snd[MI_NAME + k];
      j->due = 0;
    }
    if (m != SC_SLOT(SC_JUNO)) { j->machine = (uint8_t)m; j->due = 0; continue; }
    pat = jn_word(t, 0);
    if (same && j->machine != (uint8_t)m) { j->due = (uint8_t)set; j->wait = 0; }
    else if (same && set && jn_fresh(t) && !(pat == j->pat && jn_same_six(j, t))) { j->due = 1; j->wait = 0; }   /* JUNO anew */
    else if (same && !jn_same_six(j, t)) j->due = 0;    /* turned since, or another sound's under the same name */
    else if (same && pat != j->pat) { j->due = 1; j->wait = 0; }
    j->machine = (uint8_t)m;
    j->pat = (uint8_t)pat;
    for (k = 0; k < 6; k++) j->six[k] = (uint8_t)jn_word(t, 1 + k);
    if (!j->due) continue;
    if (j->wait) j->wait--;
    else if (jn_say(t, pat)) j->wait = JN_AGAIN - 1;
  }
}

/* 1: it was Library's 'J' 'K' */
static int jn_msg(uint16_t inst, const uint8_t *packed, int len) {
  uint8_t b[80];
  const struct xl_req *r;
  unsigned voice;
  int n, t, k;
  if (inst == XW_NONE14 || inst != lib.inst) return 0;
  n = xw_unpack78(packed, len, b, sizeof b);
  if (n < 11 || b[0] != 'J' || b[1] != 'K') return 0;
  voice = b[2] | (unsigned)b[3] << 7;
  for (t = 0; t < XR_TRACKS; t++) {
    struct jn_track *j = &jn[t];
    unsigned first = smp_inst(t, SC_JUNO);
    r = &sc_reqs[t];
    if (first == XW_NONE14 || voice < first) continue;
    for (k = 0; k < r->nparts && r->parts[k].item != sc_machines[SC_JUNO].item; k++) {}
    if (k == r->nparts || voice >= first + r->g_count[k]) continue;
    /* what it was said for is what the track has: not one chosen, turned or loaded since, which the next tick sees */
    if (jn_listed() || !(j->due || b[10] & 0x80) || sm_machine(sm_sound(t)) != SC_SLOT(SC_JUNO) || !jn_same_sound(j, sm_sound(t)) ||
        jn_word(t, 0) != (b[10] & 0x7f) || !jn_same_six(j, t)) break;
    for (k = 0; k < 6; k++) {
      j->six[k] = b[4 + k] & 0x7f;
      core_param_set(t, JN_PAT + 1 + k, j->six[k] << 8, 0);
    }
    j->due = 0;
    break;
  }
  return 1;
}
