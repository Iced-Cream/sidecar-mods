/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/status.c - the pages Library draws on the Rytm (port plan WP6.1), included by sidecar.c after midi.c: their shortcuts and
 * what the SIDECAR and SYSTEM pages show of the Rytm's side.
 *
 * Replaces, for the expander, of upstream 0.5.3's remote UI (sidecar-mods a24720d mods/0026-remote-ui): UP + YES, UP + T10 to
 * T13 (49 01), and what its host knew of the tracks' machines (33). recorder.c opens and closes the page; which of
 * them shows is Library's (services/library/pages.h), so a shortcut says its page's number each time, and the number of the page
 * that shows closes it (SAMPLE's: AUTO).
 *
 *   to Library:  'P' 'O' code                    a page, by upstream's number
 *                'P' 'O' 34 track             CHOP's slice editor, for a push of B..H on its SRC page (0.5.3's 49 01 34)
 *                'P' 'O' 37 track             SAMPLE EDIT with the track's sample, for a push of B on the SRC page of DSP SAMPLE,
 *                                             SAMPLER and WAVETABLE
 *                'P' 'T' m1..m8, fx1, post1, fx2, post2, n5 address, t1..t12      services/library/status_page.h
 *
 * All of this runs in the UI task.
 */
#define ST_P_YES 31                     /* the profile's codes (expander-core box/ar2/profile.toml); T1 is 0 */
#define ST_CODE_REC 7
#define ST_CODE_SCOPE 9                 /* the touchscreen's if there is one, as REC and most of the others */
#define ST_CODE_SIDECAR 10
#define ST_CODE_SAMPLE 11               /* again while it shows: AUTO */
#define ST_CODE_PROJECT 12
#define ST_CODE_POOL 13
#define ST_CODE_CHOP 34
#define ST_CODE_SEDIT 37                /* 0.5.3's push of B on DSP SAMPLE, SAMPLER and WAVETABLE */
#define ST_VOICES (TRK_VOICES)
#define ST_N (2 + ST_VOICES + 2 * SFX_SLOTS + 5 + XR_TRACKS)
#define ST_MIDI 0x01                    /* the machines without a flag of their own */
#define ST_SAMPLER 0x21

/* A page a shortcut puts up is the only one of Sidecar's, so NO leaves it for the Rytm's screen at once, as in 0.5.3. Those
 * under it go as the key is pressed, the one on top when the new one is there. A page from Library's MENU keeps SIDECAR
 * under it. */
static uint8_t st_key;                  /* a shortcut asked for a page that has not come */
static void st_close(struct xb_page *p) {
  if (!p->in) return;
  if (p == &pl_page) pp_close(); else xb_page_close(p);
}
static struct xb_page *const st_pages[] = { &pl_page, &rec_page, &md_page, &trk_page };
static void st_alone(const struct xb_page *keep) {
  unsigned k;
  for (k = 0; k < sizeof st_pages / sizeof st_pages[0]; k++)
    if (st_pages[k] != keep) st_close(st_pages[k]);
}
static void st_by_key(void) {
  unsigned k;
  st_key = 1;
  for (k = 0; k < sizeof st_pages / sizeof st_pages[0]; k++)
    if (!xb_page_on_top(st_pages[k])) st_close(st_pages[k]);
}
static void st_by_menu(void) { st_key = 0; }
static void st_wanted(uint16_t inst, int open) {   /* sc_page_want's, after the page's own */
  const struct xb_page *p = inst == pl.inst ? &pl_page : inst == lib.inst ? &rec_page : inst == md.inst ? &md_page : 0;
  if (!p || inst == XW_NONE14) return;
  if (st_key && open) st_alone(p);
  st_key = 0;
}

static void st_open(uint8_t code) {     /* the core eats both keys */
  uint8_t m[3] = { 'P', 'O', code };
  if (!mb_open() || lib.inst == XW_NONE14) { mb_no(code); return; }
  st_by_key();
  usr_send(m, 3);
}
static void st_page(uint8_t code) {
  if (dsp_page(code)) mb_touch(code); else st_open(code);
}
#define ST_KEY(code) { PL_P_UP, (code) - 1, XN_K_CALL, (code), st_page }
#define ST_SHORTCUTS { PL_P_UP, ST_P_YES, XN_K_CALL, ST_CODE_SIDECAR, st_open }, ST_KEY(ST_CODE_REC), ST_KEY(ST_CODE_SCOPE), ST_KEY(ST_CODE_SIDECAR), \
                     ST_KEY(ST_CODE_SAMPLE), ST_KEY(ST_CODE_PROJECT), ST_KEY(ST_CODE_POOL)      /* sc_decl's */

/* CHOP's editor: a push of B..H on the SRC page of a track that has it; SAMPLE EDIT: of B on a track whose sample or table it
   can take. A keeps stock's push (its list, SRC's rows), and with a
   trig or a scene's or performance's pad held a push is stock's too (it clears the knob's lock there); a pad that only plays its
   track holds nothing back, as on 0.5.3. ev_knob_key, after sl_push: a scene's side comes first */
int st_push(void *view, int32_t id, int32_t knob, int32_t key, uint32_t flags, uint32_t held);
int st_push(void *view, int32_t id, int32_t knob, int32_t key, uint32_t flags, uint32_t held) {
  static uint8_t pushed;                /* these presses were ours: their repeats and releases are too */
  unsigned bit = 1u << (knob & 7);
  uint8_t m[4] = { 'P', 'O', ST_CODE_CHOP, 0 };
  int t = core_current_track(), mach;
  (void)view; (void)key;
  if (!(flags & KEY_PRESS) || (flags & KEY_REPEAT)) {
    int mine = (pushed & bit) != 0;
    if (!(flags & KEY_PRESS)) pushed &= (uint8_t)~bit;
    return mine;
  }
  pushed &= (uint8_t)~bit;
  if (held || knob < 1 || knob > 7 || t < 0 || t >= XR_TRACKS) return 0;
  mach = sm_machine(sm_sound(t));
  if (mach != SM_CHOP) {
    if (knob != 1 || (!sm_slot(mach) && mach != SC_SLOT(SC_WAVETABLE))) return 0;
    m[2] = ST_CODE_SEDIT;
  }
  if (id != SM_SRC_IDS(mach)[knob]) return 0;
  m[3] = (uint8_t)t;
  if (!usr_send(m, 4)) return 0;        /* no Library: stock's, the knob's name */
  pushed |= (uint8_t)bit;
  return 1;
}

/* The Expander menu's row of the mod: SIDECAR, or the page of Library's that shows */
#define ST_PAGE { "SIDECAR", XN_MENU, XN_BOX, 0, 0, &rec_page }

static struct xr_machine sc_machines[SC_NMACH];
static int sc_voice_byte(int track);
static uint8_t st_machine(int t) {
  const struct xr_machine *m = xr_track(t, 0, 0);
  int b = sc_voice_byte(t);
  if (m == &sc_machines[SC_LIVEIN]) return 0x78;         /* on RS and CP its byte is 33's for none */
  if (b == PL_NONE) return PL_NONE;
  if (mi_on(t)) return ST_MIDI;
  return m && m->slot == SC_SLOT(SC_SAMPLER) ? ST_SAMPLER : (uint8_t)(b & 0x78);
}
static void st_say(int again) {
  static uint8_t was[ST_N], due;
  uint8_t m[ST_N];
  void *kit = core_current_kit_item();
  uint32_t ip = 0;
  int t, k, n = 2 + ST_VOICES;
  m[0] = 'P'; m[1] = 'T';
  for (k = 0; k < ST_VOICES; k++) m[2 + k] = PL_NONE;
  for (t = XR_TRACKS - 1; t >= 0; t--)  /* of two tracks on a voice the first with a machine of Sidecar's */
    if ((m[ST_N - XR_TRACKS + t] = st_machine(t)) != PL_NONE) m[2 + trk_voice[t]] = m[ST_N - XR_TRACKS + t];
  for (k = 0; k < SFX_SLOTS; k++) {
    m[n++] = (uint8_t)(kit ? sfx_kit_type(kit, k) & 0x7f : 0);
    m[n++] = kit && SFX_GET(sfx_field[k][F_ROUT], kit) ? 1 : 0;
  }
  xl_net(&xb_link, &ip, 0, 0, 0);
  for (k = 0; k < 5; k++) m[n++] = (uint8_t)(ip >> (7 * k) & 0x7f);
  for (k = 0; k < ST_N && was[k] == m[k]; k++) {}
  due |= (uint8_t)again;
  if ((k == ST_N && !due) || !usr_send(m, ST_N)) return;
  due = 0;
  for (k = 0; k < ST_N; k++) was[k] = m[k];
}
