/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/samples.c - DSP SAMPLE and SAMPLER on the Rytm (port plan WP5.1), included by sidecar.c before midi.c.
 *
 * Upstream 0.5.3's machines 45 and 43 (sidecar-mods a24720d, 0021's "DSP SAMPLE" and 0026's SAMPLER). They play a row of the
 * project's SAMPLES pool, which Library loads into expander-core's box sample pool, and have sixteen values: P1..P8 the
 * SRC words, P9..P16 the sound's sample words 17..24 (TUN FIN SMP MOD STA END LOP LEV). expander-core sends both and
 * keeps the voice's own sample silent (xr.h, nparam).
 *
 *            SRC, A..H                              SMPL
 *   45       SMP STR BRI DMP MIX FB TUN LEV         TUN FIN MOD ENG / STA END LOP LEV
 *   43       SMP STRT END PLAY TUNE FINE LOOP LEV   empty
 *
 * The sample words keep stock's SMPL records, so p-locks, LFOs, CCs and storage stay stock's; the faces here name them. SMP is
 * the row's index (value) and bank (the fraction's top three bits): a turn moves the index and keeps the bank.
 * What the words hold as a track changes between a sample, the MIDI machine and these is midi.c's swap.
 */
#define SM_DSPS 45
#define SM_SAMPLER 43
#define SM_REC 39                       /* stock's SMPL page records 39..46: the sound's words 17..24 in order */
#ifndef SM_SRC_IDS                      /* machine m's record ids on the SRC page's A..H (core-ar2 machines.c); the host test gives its own */
#define SM_SRC_IDS(m) ((int32_t *)(0x40288028u + 0x24u * (unsigned)(m) + 4))
#endif
#ifndef SM_FINE                         /* record id's fine flag: a saved p-lock keeps the word's fraction, in a second lock row */
#define SM_FINE(id) (*(volatile int32_t *)(0x401bfbc8u + 0x34u * (unsigned)(id) + 0x14))
#endif

static int sm_slot(int m) { return m == SM_DSPS || m == SM_SAMPLER; }
static int sm_machine(const void *snd) { return snd ? ((const uint8_t *)snd)[SC_LIVE_MACHINE] : -1; }
static const uint8_t *sm_sound(int t) {
  void *pat = core_current_pattern_item();
  return pat && t >= 0 && t < 12 ? core_pattern_sound(pat, t) : 0;
}
static int sm_here(void) { int m = sm_machine(sm_sound(core_current_track())); return sm_slot(m) ? m : 0; }

/* --- the pages ---------------------------------------------------------------------------------------------------------- */

static struct core_page sm_dsps_page = { 4, "SD SAMPLE", { SM_REC, SM_REC + 1, SM_REC + 3, 0, SM_REC + 4, SM_REC + 5, SM_REC + 6, SM_REC + 7 } };
static const struct core_page sm_sampler_page = { 4, "SAMPLER", { 0, 0, 0, 0, 0, 0, 0, 0 } };
static const struct core_page *sm_info(int32_t page) {
  int m = sm_here();
  (void)page;
  return m == SM_DSPS ? &sm_dsps_page : m == SM_SAMPLER ? &sm_sampler_page : 0;
}
const struct core_page_fn sm_page = { 4, sm_info }, sm_page2 = { 5, sm_info };

/* The SRC pages, at the first tick: the core has placed the machines' own records by then, flashed and from the +Drive. SMP
   goes on DSP SAMPLE's A, and ENG, which the core put there, on its SMPL page. WAVETABLE's TBL has a bank in its fraction
   too, so its record gets the fine flag (0.5.3's CU_KEEP); it is that machine's alone. */
static void sm_pages(void) {
  static const uint8_t order[8] = { 2, 4, 5, 3, 0, 1, 6, 7 };   /* SMP STRT END PLAY TUNE FINE LOOP LEV */
  int32_t *dsps = SM_SRC_IDS(SM_DSPS), *sampler = SM_SRC_IDS(SM_SAMPLER);
  int k;
  if (dsps[0] == SM_REC + 2) return;
  if (SM_SRC_IDS(SC_SLOT(SC_WAVETABLE))[0] > 0) SM_FINE(SM_SRC_IDS(SC_SLOT(SC_WAVETABLE))[0]) = 1;
  sm_dsps_page.ids[3] = dsps[0];
  dsps[0] = SM_REC + 2;
  for (k = 0; k < 8; k++) sampler[k] = SM_REC + order[k];
}

/* SMP's record is stock's, for every track's sample: its p-locks keep the bank (and take two of the pattern's 72 lock rows)
   only while the selected track, the one knobs lock on, plays one of these. Each tick. */
static void sm_fine(void) {
  int f = sm_here() != 0;
  if (SM_FINE(SM_REC + 2) != f) SM_FINE(SM_REC + 2) = f;
}

/* --- names, looks and value texts ----------------------------------------------------------------------------------------- */

static const char sm_modes[7][6] = { "ONE", "LOOP", "SLICE", "GRAIN", "STRCH", "PLUCK", "WAVE" };
static const char sm_plays[9][6] = { "FWD", "REV", "FLP", "RLP", "SLICE", "GRAIN", "STRCH", "PLUCK", "WAVE" };
/* what STA, END and LOP are in each of DSP SAMPLE's modes (0021's mod_label) */
static const char sm_labels[7][3][4] = { { "STA", "END", "LOP" }, { "STA", "END", "LOP" }, { "STA", "END", "SLC" },
                                         { "POS", "SIZ", "DNS" }, { "STA", "END", "SPD" }, { "STA", "DEC", "BRI" },
                                         { "POS", "---", "CYC" } };
static const struct core_knob_face sm_dsps_faces[8] = {
  { 0 }, { 0 },
  { .label = "SMP", .name = "Sample" },                 /* its range: sm_face */
  { .label = "MOD", .name = "Mode", .look = 41, .max = 127 << 8 },
  { .label = "STA", .name = "Start", .look = LOOK_DIAL, .max = 120 << 8 },
  { .label = "END", .name = "End", .look = LOOK_DIAL, .max = 120 << 8, .def = 120 << 8 },
  { .label = "LOP", .name = "Loop", .look = LOOK_DIAL, .max = 120 << 8 },
  { 0 } };
static const struct core_knob_face sm_sampler_faces[8] = {
  { .label = "TUNE", .name = "Tune" }, { .label = "FINE", .name = "Fine Tune" },
  { .label = "SMP", .name = "Sample" },
  { .label = "PLAY", .name = "Play Mode", .look = 41, .max = 127 << 8 },
  { .label = "STRT", .name = "Start", .look = LOOK_DIAL, .max = 120 << 8 },
  { .label = "END", .name = "End", .look = LOOK_DIAL, .max = 120 << 8, .def = 120 << 8 },
  { .label = "LOOP", .name = "Loop", .look = LOOK_DIAL, .max = 120 << 8 },
  { .label = "LEV", .name = "Level" } };

/* word i of a sound: for the current track as last set, since the sound's own word follows a set later */
static int sm_word(const uint8_t *snd, int i) {
  int t = core_current_track(), w = -1;
  if (!snd || snd == sm_sound(t)) w = core_param_word(t, i);
  else w = *(const uint16_t *)(snd + SC_LIVE_WORD(i));
  return w < 0 ? 0 : w;
}
/* the range of a knob with a bank in its fraction: index 0 to 127 of the bank word i is in */
static const struct core_knob_face *sm_banked(struct core_knob_face *f, const uint8_t *snd, int i, int def) {
  int bank = sm_word(snd, i) & 0xe0;
  f->min = bank; f->max = 127 << 8 | bank; f->def = def << 8 | bank;
  return f;
}
static int sm_mode(const uint8_t *snd) { return sc_zone(sm_word(snd, 20) & ~0xff, 7); }   /* DSP SAMPLE's mode */
static const struct core_knob_face *sm_face(int32_t id, void *sound) {
  static struct core_knob_face f[3];
  const uint8_t *snd = sound ? sound : sm_sound(core_current_track());
  int k = id - SM_REC, m = sm_machine(snd);
  if (k < 0 || k > 7 || !sm_slot(m)) return 0;
  if (k == 2) {                                         /* OFF to 127 of the bank it is in: a turn stays in it at both ends */
    static struct core_knob_face smp;
    smp.label = sm_dsps_faces[2].label; smp.name = sm_dsps_faces[2].name;
    return sm_banked(&smp, snd, 19, 0);
  }
  if (m == SM_SAMPLER) return &sm_sampler_faces[k];
  if (k >= 4 && k <= 6) {
    struct core_knob_face *o = &f[k - 4];
    if (core_face_dst) return &sm_dsps_faces[k];        /* a destination list keeps the plain names */
    o->label = sm_labels[sm_mode(snd)][k - 4];
    o->name = sm_dsps_faces[k].name;
    o->look = sm_dsps_faces[k].look;
    o->max = sm_dsps_faces[k].max;
    o->def = sm_dsps_faces[k].def;
    return o;
  }
  return sm_dsps_faces[k].label ? &sm_dsps_faces[k] : 0;
}
const struct core_knob_faces sm_faces = { SM_REC, SM_REC + 7, sm_face };

static int sm_text(struct core_text *c) {
  int m = sm_here(), k = c->id - SM_REC, v = c->value;
  if (!m || k < 2 || k > 6) return CORE_TEXT_PASS;
  if (v < 0) v = 0;
  if (k == 2) {                                         /* the row: bank A..H and its index; the rows' names are to come */
    if (v < 1 << 8) return sc_put(c->buf, "OFF");
    c->buf[0] = (char)('A' + (v >> 5 & 7));
    return sc_num(c->buf, 1, v >> 8, 3);
  }
  if (k == 3) return sc_put(c->buf, m == SM_SAMPLER ? sm_plays[sc_zone(v & ~0xff, 9)] : sm_modes[sc_zone(v & ~0xff, 7)]);
  if (k == 6 && v < 1 << 8 && m == SM_SAMPLER) return sc_put(c->buf, "OFF");
  return sc_num(c->buf, 0, v >> 8, 1);
}
const struct core_param sm_params = { SM_REC, SM_REC + 7, 0, 0, sm_text };
