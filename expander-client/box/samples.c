/* SPDX-License-Identifier: GPL-3.0-or-later */
/* box/samples.c - the sample machines on the Rytm (port plan WP5.1, WP5.2), included by sidecar.c before midi.c.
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
 *
 * Machines 47 GRANULAR, 48 LIVE IN, 49 CHOP and 52 MULTISAMPLE (0026's cu_grk, cu_lik, cu_cpk, cu_srck) have their P1..P8 on
 * the SRC page as every machine (sidecar.c) and P9..P16 on the SMPL page, by the tables here:
 *
 *            SRC, A..H                              SMPL
 *   47       SRC POS SPRY SIZE DENS PRND REV WIN    ATK REL HOLD ANIM / CHD INV SPR VOI
 *   48       INPT GAIN GATE HOLD MON ATK DEC SUS    REL
 *   49       SRC SLC TUNE MRPH SEED NBR VEL LEV     STUT SLEN TAPE TTIM / ATK DEC DIR LOOP
 *   52       INST VEL LEV RTRG ATK DEC SUS REL      TUNE FINE STRT LOOP / CHD INV SPR VOI
 *
 * So do three that play no sample:
 *
 *   44       PLAITS                                 TMD MMD FM AUX / FIN VEL GLD VOL (P12 P13 P9 P11 P10 P14 P15 P16)
 *   46       WAVETABLE                              ATK DEC SUS ENV / TBLB POSB MIX FTYP
 *   42       MD, the TYPE's own eight controls      ENG TYPE LEV
 *
 * A machine gets such a page by a table in sm_second and a page in sm_info, its P9..P16 in sidecar.c (nparam 16) and a kind of
 * sample words in midi.c's mi_kind.
 *
 * 6-OP FM (40) has the same chord on its SMPL page's E..H, as 0.5.3, and nothing on A..D: 0.5.3 leaves stock's sample knobs
 * there, which are not heard on this machine.
 *
 * Two of them hear the Rytm (smp_routes), and CHOP knows its SRC before it plays (smp_src): at the end.
 */
#define SM_DSPS 45
#define SM_SAMPLER 43
#define SM_GRANULAR 47
#define SM_LIVEIN 48
#define SM_CHOP 49
#define SM_MSAMP 52
#define SM_FM 40
#define SM_PLAITS 44
#define SM_MD 42
#define SM_WAVETABLE 46
#define SM_REC 39                       /* stock's SMPL page records 39..46: the sound's words 17..24 in order */
#ifndef SM_SRC_IDS                      /* machine m's record ids on the SRC page's A..H (core-ar2 machines.c); the host test gives its own */
#define SM_SRC_IDS(m) ((int32_t *)(0x40288028u + 0x24u * (unsigned)(m) + 4))
#endif
#ifndef SM_FINE                         /* record id's fine flag: a saved p-lock keeps the word's fraction, in a second lock row */
#define SM_FINE(id) (*(volatile int32_t *)(0x401bfbc8u + 0x34u * (unsigned)(id) + 0x14))
#endif

static int sm_slot(int m) { return m == SM_DSPS || m == SM_SAMPLER; }          /* P11 is SMP */
static const struct sm_knob *sm_second(int m);
static const struct sm_knob *pk_second(int k);             /* knobs.c: of a user slot's plugin */
static const struct core_page *pk_page(int k);
static const struct core_knob_face *pk_face(int k, int p);
static int pk_text(int k, int p, int32_t v, char *buf);
/* a second page and sample words of its own; a user slot's sound says itself whose its words are */
static int sm_own(const void *snd, int m) {
  return usr_machine_of(snd) >= 0 ? (int)USR_PAGE2(snd) : sm_second(m) != 0;
}
static int sm_machine(const void *snd) { return snd ? ((const uint8_t *)snd)[SC_LIVE_MACHINE] : -1; }
static const uint8_t *sm_sound(int t) {
  void *pat = core_current_pattern_item();
  return pat && t >= 0 && t < 12 ? core_pattern_sound(pat, t) : 0;
}
static int sm_here(void) {
  const uint8_t *snd = sm_sound(core_current_track());
  int m = sm_machine(snd);
  return sm_slot(m) || sm_own(snd, m) ? m : 0;
}

/* --- the four's second page, and what their values read ------------------------------------------------------------------ */

enum { V_LOOK, V_NUM, V_BI, V_ROW, V_TABLE, V_INSTR, V_ONOFF, V_LOOP, V_CHD, V_INV, V_SPR, V_VOI, V_WIN, V_FRZ, V_ANIM, V_INPT, V_MON, V_GATE,
       V_SLC, V_SEMI, V_PCT, V_SEED, V_STUT, V_OWN, V_TAPE, V_DIR, V_CLOOP, V_DEC, V_FTYP, V_ENGINE, V_TYPE };
/* value v (8.8) as 0.5.3 writes it (0026's cu_text); V_LOOK: the look's own */
static int sm_value(int kind, int32_t v, char *buf) {
  static const char onoff[2][4] = { "OFF", "ON" }, loop[3][5] = { "AUTO", "OFF", "ON" };
  static const char chd[16][5] = { "OFF", "MAJ", "MIN", "SUS2", "SUS4", "7", "MAJ7", "MIN7", "DIM", "AUG", "6", "MIN6", "9", "ADD9", "MIN9", "5" };
  static const char win[4][6] = { "HANN", "TRI", "TUKEY", "PERC" };
  static const char anim[8][5] = { "8BAR", "4BAR", "2BAR", "1BAR", "1/2", "1/4", "1/8", "1/16" };
  static const char inpt[4][4] = { "L", "R", "L+R", "STR" }, mon[2][5] = { "ALW", "TRIG" };
  static const char tape[4][5] = { "SLC", "OFF", "STOP", "SPIN" }, dir[3][4] = { "SLC", "FWD", "REV" };
  static const char cloop[4][5] = { "SLC", "OFF", "FWD", "PING" };
  static const char ftyp[8][5] = { "DJ", "LP12", "LP24", "BP12", "BP24", "HP12", "HP24", "LDR" };
  int bank = v >> 5 & 7, n = 0;
  if (v < 0) v = 0;
  v = v >> 8 > 127 ? 127 : v >> 8;
  switch (kind) {
  case V_NUM: return sc_num(buf, 0, v, 1);
  case V_BI: case V_SEMI:
    v = kind == V_BI ? v - 64 : v >= 64 ? ((v - 64) * 48 + 63) / 126 : -(((64 - v) * 48 + 63) / 126);
    if (v) buf[n++] = v < 0 ? '-' : '+';
    return sc_num(buf, n, v < 0 ? -v : v, 1);
  case V_ROW: case V_TABLE: case V_INSTR: {             /* a row's name, or its bank A..H and index while it has none */
    const char *name;
    if (!v) return sc_put(buf, onoff[0]);
    name = rn_name(kind - V_ROW, bank, v, 0);
    if (name) return sc_put(buf, name);
    buf[0] = (char)('A' + bank);
    return sc_num(buf, 1, v, 3);
  }
  case V_ONOFF: return sc_put(buf, onoff[v >= 64]);
  case V_LOOP: return sc_put(buf, loop[(v * 3) >> 7]);
  case V_CHD: return sc_put(buf, chd[v < 16 ? v : 0]);
  case V_INV: sc_put(buf, "INV"); return sc_num(buf, 3, v < 4 ? v : 0, 1);
  case V_SPR: sc_put(buf, "SPR"); return sc_num(buf, 3, v < 3 ? v : 0, 1);
  case V_VOI: return v >= 1 && v <= 6 ? sc_num(buf, 0, v, 1) : sc_put(buf, loop[0]);
  case V_WIN: return sc_put(buf, win[v >> 5]);
  case V_FRZ: return v < 120 ? sc_num(buf, 0, v * 99 / 119, 1) : sc_put(buf, "FRZ");
  case V_ANIM: return sc_put(buf, v ? anim[v >> 4] : onoff[0]);
  case V_INPT: return sc_put(buf, inpt[v >> 5]);
  case V_MON: return sc_put(buf, mon[v >> 6]);
  case V_GATE:                                          /* -80 to -20 dB */
    if (!v) return sc_put(buf, onoff[0]);
    buf[0] = '-';
    sc_num(buf, 1, 80 - ((v - 1) * 60 + 63) / 126, 2);
    buf[3] = 'D'; buf[4] = 'B'; buf[5] = 0;
    return 1;
  case V_SLC: return sc_num(buf, 0, v / 2 + 1, 1);
  case V_PCT:
    sc_num(buf, 0, (v * 100 + 63) / 127, 1);
    while (buf[n]) n++;
    buf[n] = '%'; buf[n + 1] = 0;
    return 1;
  case V_SEED: return v ? sc_num(buf, 0, v, 1) : sc_put(buf, onoff[0]);
  case V_STUT:
    if (v < 8) return sc_put(buf, tape[0]);
    buf[0] = 'X';
    return sc_num(buf, 1, (v >> 3) + 1, 1);
  case V_DEC: if (v == 127) return sc_put(buf, "HOLD");  /* fallthrough */
  case V_OWN: return v ? sc_num(buf, 0, v, 1) : sc_put(buf, tape[0]);   /* 0: the slice's own setting */
  case V_TAPE: return sc_put(buf, tape[v >> 5]);
  case V_DIR: return sc_put(buf, dir[(v * 3) >> 7]);
  case V_CLOOP: return sc_put(buf, cloop[v >> 5]);
  case V_FTYP: return sc_put(buf, ftyp[v >> 4]);
  case V_ENGINE: return sc_put(buf, mdt_engine_names[v * MDT_ENGINES >> 7]);
  }
  return 0;
}

/* a knob of the SMPL page. A list by index (CHD ..) ends at its last entry; look 41 draws the text in the graphic's place */
struct sm_knob { char label[5], name[13]; uint16_t look; uint8_t text, def, max; };
#define SM_LOOK_BI 40
#define SM_LOOK_NAME 41
#define SM_LOOK_LEVEL 101
#define SM_CHORD { "CHD", "Chord", SM_LOOK_NAME, V_CHD, 0, 15 }, { "INV", "Inversion", SM_LOOK_NAME, V_INV, 0, 3 }, \
                 { "SPR", "Spread", SM_LOOK_NAME, V_SPR, 0, 2 }, { "VOI", "Voices", SM_LOOK_NAME, V_VOI, 0, 6 }
#define SM_UNUSED { "-", "-", LOOK_DIAL, V_NUM, 0, 127 }
static const struct sm_knob sm_granular[8] = {
  { "ATK", "Attack", LOOK_DIAL, V_NUM, 10, 127 }, { "REL", "Release", LOOK_DIAL, V_NUM, 60, 127 },
  { "HOLD", "Hold/Freeze", LOOK_DIAL, V_FRZ, 0, 127 }, { "ANIM", "Animate", SM_LOOK_NAME, V_ANIM, 0, 127 }, SM_CHORD };
static const struct sm_knob sm_livein[8] = {
  { "REL", "Release", LOOK_DIAL, V_NUM, 77, 127 }, SM_UNUSED, SM_UNUSED, SM_UNUSED, SM_UNUSED, SM_UNUSED, SM_UNUSED, SM_UNUSED };
static const struct sm_knob sm_chop[8] = {
  { "STUT", "Stutter", SM_LOOK_NAME, V_STUT, 0, 127 }, { "SLEN", "Stutter Len", LOOK_DIAL, V_OWN, 0, 127 },
  { "TAPE", "Tape", SM_LOOK_NAME, V_TAPE, 0, 127 }, { "TTIM", "Tape Time", LOOK_DIAL, V_OWN, 0, 127 },
  { "ATK", "Attack", LOOK_DIAL, V_OWN, 0, 127 }, { "DEC", "Decay", LOOK_DIAL, V_DEC, 0, 127 },
  { "DIR", "Direction", SM_LOOK_NAME, V_DIR, 0, 127 }, { "LOOP", "Loop", SM_LOOK_NAME, V_CLOOP, 0, 127 } };
static const struct sm_knob sm_msamp[8] = {
  { "TUNE", "Tune", SM_LOOK_BI, V_BI, 64, 127 }, { "FINE", "Fine Tune", SM_LOOK_BI, V_BI, 64, 127 },
  { "STRT", "Start", LOOK_DIAL, V_NUM, 0, 127 }, { "LOOP", "Loop", SM_LOOK_NAME, V_LOOP, 0, 127 }, SM_CHORD };
static const struct sm_knob sm_fm[8] = { SM_UNUSED, SM_UNUSED, SM_UNUSED, SM_UNUSED, SM_CHORD };
/* by the words, P9 first (0021's ext_n9..; the page's order is sm_plaits_page's) */
static const struct sm_knob sm_plaits[8] = {
  { "FM", "Pitch Env", SM_LOOK_BI, V_BI, 64, 127 }, { "FIN", "Fine Tune", SM_LOOK_BI, V_BI, 64, 127 },
  { "AUX", "Aux Mix", LOOK_DIAL, V_NUM, 0, 127 }, { "TMD", "Timbre Env", LOOK_DIAL, V_NUM, 0, 127 },
  { "MMD", "Morph Env", LOOK_DIAL, V_NUM, 0, 127 }, { "VEL", "Velocity", LOOK_DIAL, V_NUM, 120, 127 },
  { "GLD", "Glide", LOOK_DIAL, V_NUM, 0, 127 }, { "VOL", "Volume", SM_LOOK_LEVEL, V_NUM, 100, 127 } };
static const struct sm_knob sm_wavetable[8] = {
  { "ATK", "Attack", LOOK_DIAL, V_NUM, 0, 127 }, { "DEC", "Decay", LOOK_DIAL, V_NUM, 64, 127 },
  { "SUS", "Sustain", LOOK_DIAL, V_NUM, 100, 127 }, { "ENV", "Env>Pos", SM_LOOK_BI, V_BI, 64, 127 },
  { "TBLB", "Table B", SM_LOOK_NAME, V_TABLE, 0, 127 }, { "POSB", "Position B", LOOK_DIAL, V_NUM, 0, 127 },
  { "MIX", "Mix A-B", LOOK_DIAL, V_NUM, 0, 127 }, { "FTYP", "Filter Type", SM_LOOK_NAME, V_FTYP, 0, 127 } };
static const struct sm_knob sm_md[8] = {
  { "ENG", "Engine", SM_LOOK_NAME, V_ENGINE, 0, 127 }, { "TYPE", "Type", SM_LOOK_NAME, V_TYPE, 0, 127 },
  { "LEV", "Level", LOOK_DIAL, V_NUM, MDT_LEVEL_DEFAULT, 127 }, SM_UNUSED, SM_UNUSED, SM_UNUSED, SM_UNUSED, SM_UNUSED };
static const struct sm_knob *sm_second(int m) {
  switch (m) {
  case SM_GRANULAR: return sm_granular;
  case SM_LIVEIN: return sm_livein;
  case SM_CHOP: return sm_chop;
  case SM_MSAMP: return sm_msamp;
  case SM_FM: return sm_fm;
  case SM_PLAITS: return sm_plaits;
  case SM_WAVETABLE: return sm_wavetable;
  case SM_MD: return sm_md;
  }
  return m >= USR_SLOT0 && m < USR_SLOT0 + USR_MACHINES ? pk_second(m - USR_SLOT0) : 0;
}

/* --- the pages ---------------------------------------------------------------------------------------------------------- */

static struct core_page sm_dsps_page = { 4, "SD SAMPLE", { SM_REC, SM_REC + 1, SM_REC + 3, 0, SM_REC + 4, SM_REC + 5, SM_REC + 6, SM_REC + 7 } };
static const struct core_page sm_sampler_page = { 4, "SAMPLER", { 0, 0, 0, 0, 0, 0, 0, 0 } };
#define SM_PAGE(nm) { 4, nm, { SM_REC, SM_REC + 1, SM_REC + 2, SM_REC + 3, SM_REC + 4, SM_REC + 5, SM_REC + 6, SM_REC + 7 } }
static const struct core_page sm_granular_page = SM_PAGE("GRANULAR"), sm_chop_page = SM_PAGE("CHOP"), sm_msamp_page = SM_PAGE("MULTISAMP");
static const struct core_page sm_fm_page = { 4, "6-OP FM", { 0, 0, 0, 0, SM_REC + 4, SM_REC + 5, SM_REC + 6, SM_REC + 7 } };
static const struct core_page sm_livein_page = { 4, "LIVE IN", { SM_REC, 0, 0, 0, 0, 0, 0, 0 } };
static const struct core_page sm_plaits_page = { 4, "PLAITS PAGE 2", { SM_REC + 3, SM_REC + 4, SM_REC, SM_REC + 2, SM_REC + 1, SM_REC + 5, SM_REC + 6, SM_REC + 7 } };
static const struct core_page sm_wavetable_page = SM_PAGE("WAVETABLE");
static const struct core_page sm_md_page = { 4, "MD", { SM_REC, SM_REC + 1, SM_REC + 2, 0, 0, 0, 0, 0 } };
static const struct core_page *sm_info(int32_t page) {
  int m = sm_here();
  (void)page;
  if (m >= USR_SLOT0 && m < USR_SLOT0 + USR_MACHINES) return pk_page(m - USR_SLOT0);
  switch (m) {
  case SM_GRANULAR: return &sm_granular_page;
  case SM_LIVEIN: return &sm_livein_page;
  case SM_CHOP: return &sm_chop_page;
  case SM_MSAMP: return &sm_msamp_page;
  case SM_FM: return &sm_fm_page;
  case SM_PLAITS: return &sm_plaits_page;
  case SM_WAVETABLE: return &sm_wavetable_page;
  case SM_MD: return &sm_md_page;
  case SM_DSPS: return &sm_dsps_page;
  case SM_SAMPLER: return &sm_sampler_page;
  }
  return 0;
}
const struct core_page_fn sm_page = { 4, sm_info }, sm_page2 = { 5, sm_info };

/* The SRC pages, at the first tick: the core has placed the machines' own records by then, flashed and from the +Drive. SMP
   goes on DSP SAMPLE's A, and ENG, which the core put there, on its SMPL page. WAVETABLE's TBL has a bank in its fraction
   too, so its record gets the fine flag (0.5.3's CU_KEEP); it is that machine's alone. */
static int32_t sm_md_ids[8];           /* MD's own records on A..H */
static void sm_pages(void) {
  static const uint8_t order[8] = { 2, 4, 5, 3, 0, 1, 6, 7 };   /* SMP STRT END PLAY TUNE FINE LOOP LEV */
  int32_t *dsps = SM_SRC_IDS(SM_DSPS), *sampler = SM_SRC_IDS(SM_SAMPLER);
  int k;
  if (dsps[0] == SM_REC + 2) return;
  if (SM_SRC_IDS(SC_SLOT(SC_WAVETABLE))[0] > 0) SM_FINE(SM_SRC_IDS(SC_SLOT(SC_WAVETABLE))[0]) = 1;
  for (k = 0; k < 8; k++) sm_md_ids[k] = SM_SRC_IDS(SM_MD)[k];
  sm_dsps_page.ids[3] = dsps[0];
  dsps[0] = SM_REC + 2;
  for (k = 0; k < 8; k++) sampler[k] = SM_REC + order[k];
}

/* SMP's record is stock's, for every track's sample: its p-locks keep the bank (and take two of the pattern's 72 lock rows)
   only while the selected track, the one knobs lock on, plays one of these. Each tick. */
static void sm_fine(void) {
  int f = sm_slot(sm_here());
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
/* the range of a knob with a bank in its fraction: index 0 to 127 of the bank word i is in. The default is bank A's: stock reads it
   while the word may still be the machine's before */
static const struct core_knob_face *sm_banked(struct core_knob_face *f, const uint8_t *snd, int i, int def) {
  int bank = sm_word(snd, i) & 0xe0;
  f->min = bank; f->max = 127 << 8 | bank; f->def = def << 8;
  return f;
}
/* MD's drum: its ENGINE (P9) and, in that engine's zones, its TYPE (P10), as the service reads them */
static int sm_md_engine(const uint8_t *snd) { return sc_zone(sm_word(snd, 17) & ~0xff, MDT_ENGINES); }
static int sm_md_set(const uint8_t *snd) {
  int e = sm_md_engine(snd);
  return mdt_base[e] + sc_zone(sm_word(snd, 18) & ~0xff, mdt_count[e]);
}
/* P1..P8 of MD are the drum's: a control it lacks is an empty place on the SRC page, as on 0.5.3. Each tick, for the selected track */
static void sm_md_row(void) {
  const uint8_t *snd = sm_sound(core_current_track());
  int32_t *ids = SM_SRC_IDS(SM_MD);
  int k, set;
  if (sm_machine(snd) != SM_MD) return;
  for (k = 0, set = sm_md_set(snd); k < 8; k++) {
    int32_t id = mdt_label[set][k][1][0] ? sm_md_ids[k] : 0;
    if (ids[k] != id) ids[k] = id;
  }
}
static int sm_mode(const uint8_t *snd) { return sc_zone(sm_word(snd, 20) & ~0xff, 7); }   /* DSP SAMPLE's mode */
static const struct core_knob_face *sm_face(int32_t id, void *sound) {
  static struct core_knob_face f[3];
  const uint8_t *snd = sound ? sound : sm_sound(core_current_track());
  int k = id - SM_REC, m = sm_machine(snd);
  if (k < 0 || k > 7) return 0;
  if (sm_own(snd, m)) {
    static struct core_knob_face own[8];
    const struct sm_knob *n = &sm_second(m)[k];
    if (usr_machine_of(snd) >= 0) return pk_face(usr_machine_of(snd), 8 + k);
    own[k].label = n->label; own[k].name = n->name; own[k].look = n->look;
    if (n->text == V_TABLE) return sm_banked(&own[k], snd, 17 + k, n->def);
    own[k].min = 0; own[k].max = n->max << 8; own[k].def = n->def << 8;
    return &own[k];
  }
  if (!sm_slot(m)) return 0;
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
  if (m && !sm_slot(m) && k >= 0 && k <= 7) {
    int kind = sm_second(m)[k].text, e;
    if (m >= USR_SLOT0 && m < USR_SLOT0 + USR_MACHINES) return pk_text(m - USR_SLOT0, 8 + k, v, c->buf);
    if (kind != V_TYPE) return sm_value(kind, v, c->buf);
    e = sm_md_engine(0);
    return sc_put(c->buf, mdt_type_names[mdt_base[e] + sc_zone(v & ~0xff, mdt_count[e])]);
  }
  if (!m || k < 2 || k > 6) return CORE_TEXT_PASS;
  if (v < 0) v = 0;
  if (k == 2) return sm_value(V_ROW, v, c->buf);
  if (k == 3) return sc_put(c->buf, m == SM_SAMPLER ? sm_plays[sc_zone(v & ~0xff, 9)] : sm_modes[sc_zone(v & ~0xff, 7)]);
  if (k == 6 && v < 1 << 8 && m == SM_SAMPLER) return sc_put(c->buf, "OFF");
  return sc_num(c->buf, 0, v >> 8, 1);
}
const struct core_param sm_params = { SM_REC, SM_REC + 7, 0, 0, sm_text };

/* --- what GRANULAR and LIVE IN hear ---------------------------------------------------------------------------------------- *
 * The box's channels into the track's voice group while it has one of them loaded: AUDIO IN L and R on ports 0 and 1 for both,
 * then MAIN L, R and the eight voices on 2 to 11 for GRANULAR, whose SRC picks one there (which row is which is Library's).
 * A route into a group feeds every member with a port of that number, so a kit change needs no other route. From rec_tick. */
#define SM_INS 12
#define SM_CH_INPUT 10                  /* AUDIO IN L among the box's channels: MAIN L/R, the voices, AUDIO IN L/R */
_Static_assert(SM_NROUTES == SM_INS * XR_TRACKS, "sidecar.c's count of the inputs' routes");
static int sm_loaded(int t, int m) {    /* the track's group has machine m */
  const struct xl_req *r = &sc_reqs[t];
  int k;
  for (k = 0; k < r->nparts; k++) if (r->parts[k].item == sc_machines[m].item) return 1;
  return 0;
}
static void smp_routes(void) {
  int t, k;
  for (t = 0; t < XR_TRACKS; t++) {
    uint16_t g = trk[t].group;
    int all = g != XW_NONE14 && sm_loaded(t, SC_GRANULAR), in = all || (g != XW_NONE14 && sm_loaded(t, SC_LIVEIN));
    for (k = 0; k < SM_INS; k++) {
      struct xw_end ch = { 0, (uint16_t)(k < 2 ? SM_CH_INPUT + k : k - 2), 0 }, to = { 1, g, (uint8_t)k };
      sc_routes[SM_ROUTE + SM_INS * t + k].gain = XW_GAIN_UNITY;
      trk_route(SM_ROUTE + SM_INS * t + k, k < 2 ? in : all, ch, to);
    }
  }
}

/* --- CHOP's SRC before the first trig ---------------------------------------------------------------------------------------- *
 * A voice hears its track's knobs from the audio side, which knows none before the voice first plays. CHOP's has its sample and
 * map in as soon as SRC names one, as on 0.5.3, so that its editor shows them: P1 goes from here, when the sound's word changes or
 * the track gets another instance. A trig carries all its values, so a step's lock stays the trig's. From rec_tick. */
static struct { uint16_t inst, word; } smp_told[XR_TRACKS];
static void smp_src_again(void) {
  int t;
  for (t = 0; t < XR_TRACKS; t++) smp_told[t].inst = XW_NONE14;
}
static uint16_t smp_inst(int t, int m) {                /* track t's instance of machine m, XW_NONE14 while it has none */
  const struct xl_req *r = &sc_reqs[t];
  int k;
  if (!(r->st & XL_REQ_GRANTED) || r->st & (XL_REQ_DUE | XL_REQ_ASKING)) return XW_NONE14;
  for (k = 0; k < r->nparts; k++) if (r->parts[k].item == sc_machines[m].item && r->g_count[k]) return r->g_first[k];
  return XW_NONE14;
}
static void smp_src(void) {
  int t;
  for (t = 0; t < XR_TRACKS; t++) {
    int chop = sm_machine(sm_sound(t)) == SM_CHOP, w = chop ? core_param_word(t, 10) : -1;      /* P1: index 9 is P8 */
    uint16_t v = (uint16_t)(w >> 1 & 0x3fff), inst = w < 0 ? XW_NONE14 : smp_inst(t, SC_CHOP);
    uint8_t out[16];
    struct xw_box_param p = { inst, XW_NONE14, 0, 1, &v };
    if (inst == XW_NONE14) { smp_told[t].inst = XW_NONE14; continue; }
    if (inst == smp_told[t].inst && v == smp_told[t].word) continue;
    if (!xl_send(&xb_link, out, xw_enc_box_param(out, sizeof out, &p))) return;                 /* no room: the next tick */
    smp_told[t].inst = inst;
    smp_told[t].word = v;
  }
}
